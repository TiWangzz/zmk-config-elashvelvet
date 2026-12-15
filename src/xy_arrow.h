/*
 * 轨迹球 -> 方向键：阈值存取接口
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdint.h>

/* 取当前生效的阈值（单位：累计位移量） */
int32_t xy_arrow_threshold_get(void);

/* 设置阈值；value <= 0 表示恢复成 Kconfig 默认值。写入带防抖，异步落盘 */
void xy_arrow_threshold_set(int32_t value);
