/**
 * @file AnimationManager.h
 * @brief 背景动画引擎：主题渲染、人体状态到动画参数的映射与平滑、逐行合成（暗化遮罩、曲线、光点、
 *        主题交叉淡化、4x4 Bayer 抖动），输出 856x142 RGB565 帧（需求 3.6 / 4.2.6）
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * 帧缓冲位于 PSRAM，双缓冲：AnimationTask 写后台帧，完成后等待 UI 任务切换显示，再写另一块。
 */
#pragma once
#include <Arduino.h>
#include <atomic>
#include <freertos/semphr.h>
#include "AppState.h"
#include "anim/BootAnimation.h"
#include "anim/ThemeRenderers.h"
#include "history/HistoryManager.h"

namespace af {

class AnimationManager {
public:
    static AnimationManager &instance();
    bool begin();
    static void task(void *arg);

    // UI 任务调用：有新帧时返回 true 并给出帧数据，同时释放旧帧给渲染任务
    bool takeFrame(const uint16_t *&frame);
    const uint16_t *currentFrame() const { return m_frames[m_front]; }
    bool ready() const { return m_ready; }
    float fps() const { return m_fps; }
    // 开机动画已结束（或未启用）；UI 在此之后才显示文字层
    bool bootDone() const { return !m_ready || m_bootDone.load(); }

private:
    AnimationManager() = default;
    void buildMasks();
    void renderFrame(uint32_t now, float dtReal);
    void renderBoot(float t, ThemeId theme);
    void updateParams(float dt);
    void prepareCurves(const RenderState &rs, uint32_t now);
    void drawPageOverlay(PageId page, float alpha, float offsetX, int y, float *acc);
    void drawCurveRow(int idx, float alpha, float offsetX, int y, float *acc);
    void dotRow(float *acc, int y, float x, float yc, const Rgb &color, float t, float r, float alpha);

    uint16_t *m_frames[2] = {nullptr, nullptr};
    uint16_t *m_fadeFrom = nullptr;          // 主题切换时冻结的旧帧
    volatile int m_front = 0;                // UI 正在显示的帧
    volatile int m_pending = -1;             // 已完成、等待 UI 切换的帧
    SemaphoreHandle_t m_swapped = nullptr;

    uint8_t *m_masks[5] = {nullptr};         // 暗化遮罩（含暗角）：A / B / C / D / 配置页
    Rgb *m_low = nullptr;                    // 1/4 分辨率色场
    int16_t m_lx0[kCanvasW];                 // 水平插值索引与权重
    float m_lfx[kCanvasW];

    ThemeRenderer *m_renderers[static_cast<int>(ThemeId::Count)] = {nullptr};
    FrameCtx m_ctx;
    ThemeId m_theme = ThemeId::Fluid;
    float m_hueShift = 0;
    float m_dim = 0;
    float m_fps = 0;
    uint32_t m_themeFadeT0 = 0;
    bool m_themeFading = false;
    bool m_firstFrame = true;
    bool m_ready = false;
    // 开机动画
    BootAnimation m_boot;
    bool m_booting = false;
    uint32_t m_bootT0 = 0;
    std::atomic<bool> m_bootDone{false};

    // 平滑后的动画参数
    float m_speed = 1, m_ripple = 0, m_conv = 0, m_energy = 0.15f;

    // 当日曲线（页面 B）
    static constexpr int kCurveCols = 400;   // 单条曲线最大列数（x1 - x0 + 1）
    struct CurveGeom {
        float y[kCurveCols]; // 每列曲线 Y（下标为 x - x0），NAN 为无数据
        int x0 = 0, x1 = 0;
        float clipX = 0;     // 绘制动画的右侧裁剪
        float lastX = -1, lastY = 0;
        bool showDot = false;
        Rgb color;
    };
    CurveData m_curveData;
    uint32_t m_curveVer = UINT32_MAX;
    CurveGeom m_curves[2];
    bool m_curvesValid = false;

    // 每帧缓存的状态
    SensorSnapshot m_sensor;
    SystemSnapshot m_sys;
};

}  // namespace af
