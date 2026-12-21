/**
 * @file BootAnimation.h
 * @brief 开机动画“小涛出品”：中心光线向两侧展开 → 光点从光线中飞出、沿弧线汇聚成字 → 文字显现并带柔光 →
 *        高光扫过、副标题浮现。结束后由 AnimationManager 交叉淡化到当前主题。
 * @author Ambient Flow
 * @date 2026-12-01
 *
 * 与主题渲染相同，按行输出到 RGB 浮点累加缓冲；颜色取当前主题色板，衔接主题时不跳色。
 * 预计算数据（光晕、显现阈值、光点）放在 PSRAM，动画结束后 release() 释放。
 */
#pragma once
#include "anim/Palette.h"
namespace af {
class BootAnimation {
public:
    // 预计算；内存不足时返回 false，调用方跳过开机动画
    bool begin();
    void release();
    // t：开机动画已进行的秒数
    void update(float t, const Palette &pal);
    void row(int y, float *acc) const;

private:
    struct Particle {
        float sx, sy, mx, my, tx, ty;   // 起点（光线上）、弧线控制点、终点（字形内）
        float launch, dur, r;
        Rgb col;
        float x, y, R, alpha;           // 当前帧
    };
    static constexpr int kParticles = 480;
    Particle *m_p = nullptr;
    float *m_bloom = nullptr;    // 文字模糊后的光晕（四周各外扩 kPad）
    uint8_t *m_thr = nullptr;    // 文字逐像素显现阈值（平滑噪声）
    float *m_gx = nullptr;       // 背景光晕水平剖面
    Rgb *m_grad = nullptr;       // 文字每列颜色（主色 → 辅色渐变，偏向高光）
    Palette m_pal;
    Rgb m_bloomCol;
    float m_fill = 0, m_half = 0, m_streakA = 0, m_sheenX = 0, m_subA = 0, m_breath = 1;
    bool m_sheen = false;
};
}  // namespace af
