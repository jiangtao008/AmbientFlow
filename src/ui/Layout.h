/**
 * @file Layout.h
 * @brief 页面布局坐标（与 design/ui_preview.html 一致），UI 与背景合成器共用
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * 坐标均为 856x142 逻辑画布坐标；文字位置使用基线 Y。
 */
#pragma once
#include <stdint.h>

namespace af {
namespace layout {

// 中性色
constexpr uint32_t kTextColor = 0xF2F2F5;
constexpr uint32_t kErrColor  = 0xFF6B6B;
constexpr uint32_t kTempColor = 0xFF9F5A;
constexpr uint32_t kHumColor  = 0x5AC8FF;

// 文字透明度（主文字的 60% / 35%）
constexpr float kOpaSecondary = 0.60f;
constexpr float kOpaTertiary  = 0.35f;

// ---------- 页面 A：环境主页 ----------
constexpr int kTimeX = 38, kTimeBase = 90;
constexpr int kDateX = 41, kDateBase = 122;
constexpr int kWifiOffX = 388, kWifiOffY = 26;
constexpr int kColWeather = 460, kColTemp = 596, kColHum = 744;   // 右屏三列起点
constexpr int kLabelBase = 40, kValueBase = 95, kSubBase = 124;
constexpr int kWeatherIconX = kColWeather + 9, kWeatherIconY = 35;
constexpr float kComfortDotX = kColTemp + 3, kComfortDotY = 119.5f;

// ---------- 页面 B：当日曲线 ----------
constexpr int kCurveTop = 46, kCurveBot = 108;
constexpr int kCurveHeadBase = 30, kCurveAxisBase = 131;
constexpr int kTempX0 = 32, kTempX1 = 396;
constexpr int kHumX0 = 460, kHumX1 = 824;
constexpr float kTempMinRange = 3.0f, kHumMinRange = 10.0f;

// ---------- 页面 D：设备信息 ----------
constexpr int kInfoX[4] = {32, 222, 460, 650};
constexpr int kInfoY[3] = {30, 70, 110};   // 标签基线，数值基线 +19

// ---------- 配置页面 ----------
constexpr int kQrCardSize = 110;
constexpr int kQr1X = 32, kQr2X = 460, kQrY = 16;
constexpr int kCfgText1X = 166, kCfgText2X = 594;
constexpr float kCfgDotX = 597, kCfgDotY = 91.5f;

}  // namespace layout
}  // namespace af
