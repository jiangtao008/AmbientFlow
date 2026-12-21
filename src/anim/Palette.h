/**
 * @file Palette.h
 * @brief 主题色板（需求 4.2.1）、颜色工具（HSL、色温微调）与值噪声 / fbm
 * @author Ambient Flow
 * @date 2026-11-30
 */
#pragma once
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include "AppConstants.h"

namespace af {

struct Rgb {
    float r = 0, g = 0, b = 0;
};

inline Rgb rgbHex(uint32_t c) { return {float((c >> 16) & 0xFF), float((c >> 8) & 0xFF), float(c & 0xFF)}; }
inline Rgb mix(const Rgb &a, const Rgb &b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
inline Rgb add(const Rgb &a, const Rgb &b, float k) { return {a.r + b.r * k, a.g + b.g * k, a.b + b.b * k}; }

inline float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float smoothstepf(float a, float b, float x) {
    const float t = clamp01((x - a) / (b - a));
    return t * t * (3 - 2 * t);
}
inline float easeInOut(float t) {
    t = clamp01(t);
    return t < 0.5f ? 2 * t * t : 1 - (-2 * t + 2) * (-2 * t + 2) / 2;
}

struct Palette {
    Rgb base, primary, secondary, highlight;
};

struct ThemeColors {
    uint32_t base, primary, secondary, highlight;
};

// 需求 4.2.1 主题色板（顺序与 ThemeId 一致）
constexpr ThemeColors kThemeColors[] = {
    {0x05070D, 0x2F6BFF, 0x00C2D1, 0x9FD8FF},  // Fluid
    {0x04080A, 0x19E3A6, 0x7B5CFF, 0xC8FFF0},  // Aurora
    {0x0A0806, 0xE8B86A, 0xFF8A5B, 0xFFF1D6},  // Particle
    {0x080611, 0xFF7A59, 0x8A5CFF, 0xFFD9C9},  // Wave
    {0x06040C, 0xA35CFF, 0xFF4FD8, 0xE9D9FF},  // Nebula
    {0x0C0609, 0xF4A6C6, 0xFFC1B0, 0xFFE6EF},  // Blossom
    {0x6A655C, 0xC8483A, 0x8A847A, 0xE8E0D0},  // Ink：灰宣纸底，主色朱砂（点缀），辅色为雾
    {0x030805, 0x39FF7A, 0x1E9E4A, 0xD6FFE2},  // Crt：P1 荧光绿
    {0x010503, 0x00FF41, 0x008F11, 0xD2FFD9},  // Matrix
};
static_assert(sizeof(kThemeColors) / sizeof(kThemeColors[0]) == static_cast<size_t>(ThemeId::Count), "palette count");

void rgbToHsl(const Rgb &c, float &h, float &s, float &l);
Rgb hslToRgb(float h, float s, float l);
// 温度色温微调：向暖色（30°）或冷色（210°）方向偏移，最多 |deg| 度
Rgb shiftHue(const Rgb &c, float deg);
// 主题色板 + 温度色相偏移（只微调主色、辅色、高光，背景底色不变）
Palette makePalette(ThemeId theme, float hueShiftDeg);

// ---------- 噪声 ----------
inline float hash3(int32_t i, int32_t j, int32_t k) {
    uint32_t h = uint32_t(i) * 374761393u + uint32_t(j) * 668265263u + uint32_t(k) * 1274126177u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return h * (1.0f / 4294967296.0f);
}

inline float noise3(float x, float y, float z) {
    const float fx = floorf(x), fy = floorf(y), fz = floorf(z);
    const int32_t xi = int32_t(fx), yi = int32_t(fy), zi = int32_t(fz);
    float xf = x - fx, yf = y - fy, zf = z - fz;
    xf = xf * xf * (3 - 2 * xf);
    yf = yf * yf * (3 - 2 * yf);
    zf = zf * zf * (3 - 2 * zf);
    const float a = lerpf(hash3(xi, yi, zi), hash3(xi + 1, yi, zi), xf);
    const float b = lerpf(hash3(xi, yi + 1, zi), hash3(xi + 1, yi + 1, zi), xf);
    const float c = lerpf(hash3(xi, yi, zi + 1), hash3(xi + 1, yi, zi + 1), xf);
    const float d = lerpf(hash3(xi, yi + 1, zi + 1), hash3(xi + 1, yi + 1, zi + 1), xf);
    return lerpf(lerpf(a, b, yf), lerpf(c, d, yf), zf);
}

inline float fbm(float x, float y, float z) {
    return noise3(x, y, z) * 0.5f + noise3(x * 2.03f + 17, y * 2.03f + 9, z * 1.7f) * 0.3f +
           noise3(x * 4.1f + 31, y * 4.1f + 5, z * 2.3f) * 0.2f;
}

}  // namespace af
