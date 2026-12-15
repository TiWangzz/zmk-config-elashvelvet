/*
 * 轨迹球 -> 方向键：阈值动态调整行为
 *
 * 用法：&xy_arrow_threshold <阈值>，例如 &xy_arrow_threshold 20
 *       阈值传 0 表示恢复 Kconfig 默认值；修改后防抖写入 NVS。
 *
 * SPDX-License-Identifier: MIT
 */
#define DT_DRV_COMPAT zmk_behavior_xy_arrow_threshold

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>

#include "xy_arrow.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

static int on_threshold_pressed(struct zmk_behavior_binding *binding,
                                struct zmk_behavior_binding_event event) {
    ARG_UNUSED(event);
    xy_arrow_threshold_set((int32_t)binding->param1);
    LOG_INF("xy_arrow threshold -> %d", xy_arrow_threshold_get());
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_threshold_released(struct zmk_behavior_binding *binding,
                                 struct zmk_behavior_binding_event event) {
    ARG_UNUSED(binding);
    ARG_UNUSED(event);
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api xy_arrow_threshold_api = {
    .binding_pressed = on_threshold_pressed,
    .binding_released = on_threshold_released,
};

#define XY_ARROW_THRESHOLD_INST(n)                                                                 \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                 \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &xy_arrow_threshold_api);

DT_INST_FOREACH_STATUS_OKAY(XY_ARROW_THRESHOLD_INST)
