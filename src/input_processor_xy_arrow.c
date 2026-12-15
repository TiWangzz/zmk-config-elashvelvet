/*
 * 轨迹球 -> 方向键：input processor
 *
 * 把指点设备的 REL_X / REL_Y 位移累积起来，超过阈值就敲一次方向键，
 * 并返回 ZMK_INPUT_PROC_STOP 吞掉原始移动事件（桌面光标不会动）。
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

#include <zmk/endpoints.h>
#include <zmk/hid.h>
#include <zmk/keys.h>

#include "xy_arrow.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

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
    int64_t last_event_ms;
    int64_t last_release_ms;
    /* 是否允许再触发下一次：一次拨动只敲一格，手停下来才重新武装 */
    bool armed;
    bool held[XY_ARROW_DIR_COUNT];
    struct k_work_delayable release_work;
};

static const uint32_t arrow_keys[XY_ARROW_DIR_COUNT] = {
    UP_ARROW,
    DOWN_ARROW,
    LEFT_ARROW,
    RIGHT_ARROW,
};

static void press_dir(struct xy_arrow_data *data, enum xy_arrow_dir dir) {
    if (data->held[dir]) {
        /* 已经按下，等它自己释放，不再续期——否则会像"一直按住" */
        return;
    }
    if ((k_uptime_get() - data->last_release_ms) <
        CONFIG_ZMK_INPUT_PROCESSOR_XY_ARROW_TAP_COOLDOWN_MS) {
        /* 冷却期内忽略，避免连发过快 */
        return;
    }
    data->held[dir] = true;
    zmk_hid_keyboard_press(arrow_keys[dir]);
    zmk_endpoint_send_report(HID_USAGE_KEY);
    k_work_reschedule(&data->release_work, K_MSEC(data->release_delay_ms));
}


static void release_work_cb(struct k_work *work) {
    struct k_work_delayable *dwork = k_work_delayable_from_work(work);
    struct xy_arrow_data *data = CONTAINER_OF(dwork, struct xy_arrow_data, release_work);
    bool changed = false;

    for (int i = 0; i < XY_ARROW_DIR_COUNT; i++) {
        if (data->held[i]) {
            data->held[i] = false;
            zmk_hid_keyboard_release(arrow_keys[i]);
            changed = true;
        }
    }
    /* 停止移动后清空累积量，避免细碎抖动被攒成一次误触 */
    data->last_release_ms = k_uptime_get();
    data->acc_x = 0;
    data->acc_y = 0;

    if (changed) {
        zmk_endpoint_send_report(HID_USAGE_KEY);
    }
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

    /* 手停下来（超过 rearm-idle-ms 没有位移）才清空累积量并重新武装。
     * 这样“拨一下”只产生一格方向键，不会像按住方向键那样连续飞；
     * 同时也避免残留量在下次进入本层时误触发。 */
    int64_t now = k_uptime_get();
    if (now - data->last_event_ms > CONFIG_ZMK_INPUT_PROCESSOR_XY_ARROW_REARM_IDLE_MS) {
        data->acc_x = 0;
        data->acc_y = 0;
        data->armed = true;
    }
    data->last_event_ms = now;

    switch (event->code) {
    case INPUT_REL_X:
        data->acc_x += event->value;
        break;
    case INPUT_REL_Y:
        data->acc_y += event->value;
        break;
    default:
        /* 滚轮等其他相对事件照常放行 */
        return ZMK_INPUT_PROC_CONTINUE;
    }

    /* 未武装（这一次拨动的键已经敲过）时只累计、不触发 */
    if (data->armed) {
        if (data->acc_x >= threshold) {
            data->acc_x -= threshold;
            data->armed = false;
            press_dir(data, XY_ARROW_RIGHT);
        } else if (data->acc_x <= -threshold) {
            data->acc_x += threshold;
            data->armed = false;
            press_dir(data, XY_ARROW_LEFT);
        } else if (data->acc_y >= threshold) {
            data->acc_y -= threshold;
            data->armed = false;
            press_dir(data, XY_ARROW_DOWN);
        } else if (data->acc_y <= -threshold) {
            data->acc_y += threshold;
            data->armed = false;
            press_dir(data, XY_ARROW_UP);
        }
    }

    return config->swallow ? ZMK_INPUT_PROC_STOP : ZMK_INPUT_PROC_CONTINUE;
}

static const struct zmk_input_processor_driver_api xy_arrow_api = {
    .handle_event = xy_arrow_handle_event,
};

static int xy_arrow_init(const struct device *dev) {
    const struct xy_arrow_config *config = dev->config;
    struct xy_arrow_data *data = dev->data;

    data->release_delay_ms = config->release_delay_ms;
    data->last_release_ms = 0;
    data->armed = true;
    k_work_init_delayable(&data->release_work, release_work_cb);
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
