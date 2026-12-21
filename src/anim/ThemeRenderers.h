/**
 * @file ThemeRenderers.h
 * @brief 九个主题的背景生成算法（Fluid / Aurora / Particle / Wave / Nebula / Blossom / Ink / Crt / Matrix，需求 4.4）
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * 渲染分两层：
 * - field()：在 1/4 分辨率网格上计算的连续色场（流体、极光、星云等），由合成器双线性放大；
 * - row()：在全分辨率逐行叠加的细节（粒子、花瓣、星点、波浪线），保证边缘清晰、抗锯齿。
 * 算法与 design/ui_preview.html 中的设计稿一致。
 */
#pragma once
#include "anim/Palette.h"

namespace af {

// 每帧的动画输入（已平滑）
struct FrameCtx {
    float t = 0;          // 动画时间（受速度影响）
    float dt = 0;         // 本帧动画时间增量
    float speed = 1;
    float ripple = 0;     // 波纹强度（人体移动）
    float conv = 0;       // 汇聚（>0 靠近）/ 扩散（<0 远离）
    float energy = 0.15f; // 动态强度
    float hum = 50;       // 湿度 0~100（影响形态与透明度）
    Palette pal;
};

// 逐行光栅化工具（acc 为一行 RGB 浮点累加缓冲，长度 kCanvasW*3）
namespace raster {
void init();
// 柔和径向光斑（加色混合），R 为半径
void glow(float *acc, int y, float cx, float cy, float R, const Rgb &c, float alpha);
// 抗锯齿实心圆（普通混合）
void disc(float *acc, int y, float cx, float cy, float r, const Rgb &c, float alpha);
// 线性衰减径向渐变（普通混合），用于呼吸光点外圈
void radial(float *acc, int y, float cx, float cy, float R, const Rgb &c, float alpha);
// 樱花花瓣（普通混合）
struct Petal {
    float cx, cy, cosr, sinr, sx, sy, R, alpha;
    Rgb c1, c2;
};
void petal(float *acc, int y, const Petal &p);
// 背景星点
void stars(float *acc, int y, float t, float amount, const Rgb &tint);
}  // namespace raster

class ThemeRenderer {
public:
    virtual ~ThemeRenderer() = default;
    virtual void update(const FrameCtx &) {}
    virtual bool hasField() const { return true; }
    // nx ∈ [0, 856/142]，ny ∈ [0, 1]
    virtual Rgb field(const FrameCtx &c, float nx, float ny) { return c.pal.base; }
    // 无色场时生成整行底色
    virtual void baseRow(const FrameCtx &, int, float *) {}
    // 逐行细节叠加
    virtual void row(const FrameCtx &, int, float *) {}
};

ThemeRenderer *createThemeRenderer(ThemeId id);

}  // namespace af
