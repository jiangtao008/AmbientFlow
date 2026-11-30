/**
 * @file Fonts.h
 * @brief 字库声明（由 tools/gen_fonts.py 生成，见需求 4.2.2）
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * | 字库          | 字体              | 用途                         |
 * |---------------|-------------------|------------------------------|
 * | af_hero_96    | Inter Bold 96     | 主页时间                     |
 * | af_display_44 | Inter Bold 44     | 室外温度、室内温湿度         |
 * | af_body_20    | Inter Regular 20  | 日期、秒、次要数值（含中文） |
 * | af_small_16   | Inter Regular 16  | 设备信息页数值（含中文）     |
 * | af_label_13   | Inter Medium 13   | 英文标签、坐标轴             |
 * | af_label_14   | Inter Medium 14   | 中文标签（含中文）           |
 */
#pragma once
#include <lvgl.h>

extern "C" {
LV_FONT_DECLARE(af_hero_96)
LV_FONT_DECLARE(af_display_44)
LV_FONT_DECLARE(af_body_20)
LV_FONT_DECLARE(af_small_16)
LV_FONT_DECLARE(af_label_13)
LV_FONT_DECLARE(af_label_14)
LV_FONT_DECLARE(af_cjk_20)
LV_FONT_DECLARE(af_cjk_16)
LV_FONT_DECLARE(af_cjk_14)
}
