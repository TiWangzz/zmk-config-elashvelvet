/*
 * 轨迹球 -> 方向键：input processor
 *
 * 把指点设备的 REL_X / REL_Y 位移累积起来，超过阈值就敲一次方向键，
 * 并返回 ZMK_INPUT_PROC_STOP 吞掉原始移动事件（桌面光标不会动）。
 *
 * 持续滚动时按节奏连续触发（速度自适应），停止滚动立即停止。
 * 按键通过 ZMK 事件系统发出（与物理按键 &kp 走同一路径），
 * HID 报告由 ZMK 核心统一管理，避免 release 报告丢失导致按键"粘住"。
 *
 * SPDX-License-Identifier: MIT
 */
#define DT_DRV_COMPAT zmk_input_processor_xy_arrow

#include <zephyr/device.h>
#include <zephyr/dt-bindings/input/input-event-codes.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <drivers/input_processor.h>

#include <zmk/keys.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>

#include "xy_arrow.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

/* 按键最短按住时间：给 BLE/USB 足够时间把 press 和 release 两个报告都送出去。 */
#define XY_ARROW_MIN_HOLD_MS 40

enum xy_arrow_dir {
    XY_ARROW_UP = 0,
    XY_ARROW_DOWN,
    XY_ARROW_LEFT,
    XY_ARROW_RIGHT,
    XY_ARROW_DIR_COUNT,
};

struct xy_arrow_config {
    int32_t release_delay_ms;
    bool swallow;
};

struct xy_arrow_data {
    int32_t acc_x;
    int32_t acc_y;
    int32_t release_delay_ms;
    int64_t last_release_ms;
    bool held[XY_ARROW_DIR_COUNT];
    struct k_work_delayable release_work;
    /* 停止滚动后清空累积量，避免静止抖动攒成误触 */
    struct k_work_delayable idle_work;
};

static const uint32_t arrow_keys[XY_ARROW_DIR_COUNT] = {
    UP_ARROW,
    DOWN_ARROW,
    LEFT_ARROW,
    RIGHT_ARROW,
};

/* 当前是否允许敲下一次方向键：没有键被按住，且冷却期已过 */
static bool can_tap(struct xy_arrow_data *data) {
    for (int i = 0; i < XY_ARROW_DIR_COUNT; i++) {
        if (data->held[i]) {
            return false;
        }
    }
    return (k_uptime_get() - data->last_release_ms) >=
           CONFIG_ZMK_INPUT_PROCESSOR_XY_ARROW_TAP_COOLDOWN_MS;
}

static void press_dir(struct xy_arrow_data *data, enum xy_arrow_dir dir) {
    data->held[dir] = true;
    /* 走 ZMK 标准按键事件路径（与 &kp 相同），HID 报告由核心统一管理 */
    raise_zmk_keycode_state_changed_from_encoded(arrow_keys[dir], true, k_uptime_get());
    k_work_reschedule(&data->release_work, K_MSEC(data->release_delay_ms));
}

static void release_work_cb(struct k_work *work) {
    struct k_work_delayable *dwork = k_work_delayable_from_work(work);
    struct xy_arrow_data *data = CONTAINER_OF(dwork, struct xy_arrow_data, release_work);

    for (int i = 0; i < XY_ARROW_DIR_COUNT; i++) {
        if (data->held[i]) {
            data->held[i] = false;
            raise_zmk_keycode_state_changed_from_encoded(arrow_keys[i], false,
                                                         k_uptime_get());
        }
    }
    data->last_release_ms = k_uptime_get();
}

/* 停止滚动超过 REARM_IDLE_MS：释放残留按键并清空累积量 */
static void idle_work_cb(struct k_work *work) {
    struct k_work_delayable *dwork = k_work_delayable_from_work(work);
    struct xy_arrow_data *data = CONTAINER_OF(dwork, struct xy_arrow_data, idle_work);

    for (int i = 0; i < XY_ARROW_DIR_COUNT; i++) {
        if (data->held[i]) {
            data->held[i] = false;
            raise_zmk_keycode_state_changed_from_encoded(arrow_keys[i], false,
                                                         k_uptime_get());
        }
    }
    data->acc_x = 0;
    data->acc_y = 0;
}

static int xy_arrow_handle_event(const struct device *dev, struct input_event *event,
                                 uint32_t param1, uint32_t param2,
                                 struct zmk_input_processor_state *state) {
    const struct xy_arrow_config *config = dev->config;
    struct xy_arrow_data *data = dev->data;
    int32_t threshold = xy_arrow_threshold_get();

    ARG_UNUSED(param1);
    ARG_UNUSED(param2);
    ARG_UNUSED(state);

    if (event->type != INPUT_EV_REL) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    switch (event->code) {
    case INPUT_REL_X:
        data->acc_x += event->value;
        /* 吞掉位移：ZMK 的 layer override 会丢弃 STOP 返回值，
         * 必须清零 value 才能确保鼠标指针不动 */
        event->value = 0;
        break;
    case INPUT_REL_Y:
        data->acc_y += event->value;
        event->value = 0;
        break;
    default:
        /* 滚轮等其他相对事件照常放行 */
        return ZMK_INPUT_PROC_CONTINUE;
    }

    /* 每次位移事件都重置空闲计时器：持续滚动时它永不触发，
     * 停止滚动 REARM_IDLE_MS 后清空累积量（防静止抖动累积）。 */
    k_work_reschedule(&data->idle_work,
                      K_MSEC(CONFIG_ZMK_INPUT_PROCESSOR_XY_ARROW_REARM_IDLE_MS));

    /* 有键按着或冷却未结束：继续累积，等下一次事件再判断 */
    if (!can_tap(data)) {
        return config->swallow ? ZMK_INPUT_PROC_STOP : ZMK_INPUT_PROC_CONTINUE;
    }

    /* 超过阈值就敲一次方向键，并清空累积量（else if 防止斜向双键）。
     * 持续滚动时按"按住 40ms + 冷却 30ms"的节奏连续触发；
     * 滚得越快，累积到阈值越频繁，触发节奏越贴近上限，速度自适应。 */
    if (data->acc_x >= threshold) {
        data->acc_x = 0;
        data->acc_y = 0;
        press_dir(data, XY_ARROW_RIGHT);
    } else if (data->acc_x <= -threshold) {
        data->acc_x = 0;
        data->acc_y = 0;
        press_dir(data, XY_ARROW_LEFT);
    } else if (data->acc_y >= threshold) {
        data->acc_x = 0;
        data->acc_y = 0;
        press_dir(data, XY_ARROW_DOWN);
    } else if (data->acc_y <= -threshold) {
        data->acc_x = 0;
        data->acc_y = 0;
        press_dir(data, XY_ARROW_UP);
    }

    return config->swallow ? ZMK_INPUT_PROC_STOP : ZMK_INPUT_PROC_CONTINUE;
}

static const struct zmk_input_processor_driver_api xy_arrow_api = {
    .handle_event = xy_arrow_handle_event,
};

static int xy_arrow_init(const struct device *dev) {
    const struct xy_arrow_config *config = dev->config;
    struct xy_arrow_data *data = dev->data;

    /* 按住时间取 DTS 配置与最小值中的较大者 */
    data->release_delay_ms = MAX(config->release_delay_ms, XY_ARROW_MIN_HOLD_MS);
    /* 确保首次触发不会被冷却期误吞 */
    data->last_release_ms = -(int64_t)CONFIG_ZMK_INPUT_PROCESSOR_XY_ARROW_TAP_COOLDOWN_MS;
    k_work_init_delayable(&data->release_work, release_work_cb);
    k_work_init_delayable(&data->idle_work, idle_work_cb);
    return 0;
}

#define XY_ARROW_INST(n)                                                                           \
    static const struct xy_arrow_config xy_arrow_config_##n = {                                    \
        .release_delay_ms = DT_INST_PROP_OR(n, release_delay_ms, 15),                              \
        .swallow = DT_INST_PROP_OR(n, swallow_input, 1),                                            \
    };                                                                                             \
    static struct xy_arrow_data xy_arrow_data_##n;                                                 \
    DEVICE_DT_INST_DEFINE(n, xy_arrow_init, NULL, &xy_arrow_data_##n, &xy_arrow_config_##n,         \
                          POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &xy_arrow_api);

DT_INST_FOREACH_STATUS_OKAY(XY_ARROW_INST)
