/*
 * 轨迹球 -> 方向键：阈值持久化（NVS + 防抖）
 *
 * SPDX-License-Identifier: MIT
 */
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#include "xy_arrow.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#define XY_ARROW_SETTINGS_ROOT "xy_arrow"
#define XY_ARROW_SETTINGS_KEY "thr"

static int32_t threshold_value = CONFIG_ZMK_INPUT_PROCESSOR_XY_ARROW_THRESHOLD;

static void save_work_cb(struct k_work *work) {
    int rc = settings_save_one(XY_ARROW_SETTINGS_ROOT "/" XY_ARROW_SETTINGS_KEY, &threshold_value,
                               sizeof(threshold_value));
    if (rc < 0) {
        LOG_ERR("failed to persist xy_arrow threshold: %d", rc);
    }
}

static K_WORK_DELAYABLE_DEFINE(save_work, save_work_cb);

static int32_t clamp_threshold(int32_t value) {
    return CLAMP(value, CONFIG_ZMK_INPUT_PROCESSOR_XY_ARROW_THRESHOLD_MIN,
                 CONFIG_ZMK_INPUT_PROCESSOR_XY_ARROW_THRESHOLD_MAX);
}

int32_t xy_arrow_threshold_get(void) { return threshold_value; }

void xy_arrow_threshold_set(int32_t value) {
    if (value <= 0) {
        value = CONFIG_ZMK_INPUT_PROCESSOR_XY_ARROW_THRESHOLD;
    }
    threshold_value = clamp_threshold(value);
    /* 连续调整只在最后一次之后落盘，减少 NVS 擦写 */
    k_work_reschedule(&save_work, K_MSEC(CONFIG_ZMK_INPUT_PROCESSOR_XY_ARROW_SAVE_DELAY_MS));
}

static int threshold_load_cb(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    int32_t stored;

    ARG_UNUSED(len);

    if (!settings_name_steq(name, XY_ARROW_SETTINGS_KEY, NULL)) {
        return -ENOENT;
    }
    if (read_cb(cb_arg, &stored, sizeof(stored)) != (ssize_t)sizeof(stored)) {
        return -EINVAL;
    }
    threshold_value = clamp_threshold(stored);
    LOG_INF("xy_arrow threshold loaded: %d", threshold_value);
    return 0;
}

static struct settings_handler threshold_settings = {
    .name = XY_ARROW_SETTINGS_ROOT,
    .h_set = threshold_load_cb,
};

static int xy_arrow_settings_init(void) {
    settings_subsys_init();
    settings_register(&threshold_settings);
    settings_load_subtree(XY_ARROW_SETTINGS_ROOT);
    return 0;
}

SYS_INIT(xy_arrow_settings_init, APPLICATION, 0);
