/**
 * @file AnimationManager.cpp
 * @brief 背景动画引擎与逐行合成器实现
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "anim/AnimationManager.h"
#include <esp_heap_caps.h>
#include <string.h>
#include "art/ArtStore.h"
#include "config/ConfigManager.h"
#include "display/DisplayManager.h"
#include "ui/Layout.h"

namespace af {

namespace {
constexpr int LW = kCanvasW / 4;   // 214
constexpr int LH = 36;
constexpr size_t kFrameBytes = size_t(kCanvasW) * kCanvasH * 2;
constexpr float kAspect = float(kCanvasW) / kCanvasH;
const Rgb kWhite{255, 255, 255};

// 4x4 Bayer 有序抖动，范围 [-0.5, 0.5)
const float kBayer[16] = {
    (0 + 0.5f) / 16 - 0.5f,  (8 + 0.5f) / 16 - 0.5f,  (2 + 0.5f) / 16 - 0.5f,  (10 + 0.5f) / 16 - 0.5f,
    (12 + 0.5f) / 16 - 0.5f, (4 + 0.5f) / 16 - 0.5f,  (14 + 0.5f) / 16 - 0.5f, (6 + 0.5f) / 16 - 0.5f,
    (3 + 0.5f) / 16 - 0.5f,  (11 + 0.5f) / 16 - 0.5f, (1 + 0.5f) / 16 - 0.5f,  (9 + 0.5f) / 16 - 0.5f,
    (15 + 0.5f) / 16 - 0.5f, (7 + 0.5f) / 16 - 0.5f,  (13 + 0.5f) / 16 - 0.5f, (5 + 0.5f) / 16 - 0.5f,
};

// 浮点 RGB 加有序抖动后量化为 RGB565（d 为 Bayer 阈值）
inline uint16_t toRgb565(float r, float g, float b, float d) {
    r = constrain(r + d * 8.2f, 0.0f, 255.0f);
    g = constrain(g + d * 4.1f, 0.0f, 255.0f);
    b = constrain(b + d * 8.2f, 0.0f, 255.0f);
    const uint16_t r5 = static_cast<uint16_t>(r * (31.0f / 255) + 0.5f);
    const uint16_t g6 = static_cast<uint16_t>(g * (63.0f / 255) + 0.5f);
    const uint16_t b5 = static_cast<uint16_t>(b * (31.0f / 255) + 0.5f);
    return static_cast<uint16_t>((r5 << 11) | (g6 << 5) | b5);
}
// 一行 RGB 累加缓冲（内部 RAM）
float g_acc[kCanvasW * 3];
float g_lowRow[LW * 3];

struct Targets {
    float speed, ripple, conv, energy;
};
// 各人体状态对应的动画目标参数（与设计稿一致，速度上限为静止的 3 倍以内）
constexpr Targets kStill{1.0f, 0.0f, 0.0f, 0.15f};
constexpr Targets kMoving{2.6f, 1.0f, 0.0f, 1.0f};
constexpr Targets kApproach{1.8f, 0.4f, 1.0f, 0.7f};
constexpr Targets kLeave{0.8f, 0.2f, -1.0f, 0.4f};
constexpr Targets kNone{0.6f, 0.0f, -0.5f, 0.0f};

int maskIndex(PageId p) {
    const auto i = static_cast<int>(p);
    return i < 4 ? i : 4;
}

inline void blend(float *p, const Rgb &c, float a) {
    p[0] += (c.r - p[0]) * a;
    p[1] += (c.g - p[1]) * a;
    p[2] += (c.b - p[2]) * a;
}
}  // namespace

AnimationManager &AnimationManager::instance() {
    static AnimationManager s;
    return s;
}

bool AnimationManager::begin() {
    for (auto &f : m_frames) {
        f = static_cast<uint16_t *>(heap_caps_malloc(kFrameBytes, MALLOC_CAP_SPIRAM));
        if (!f) return false;
        memset(f, 0, kFrameBytes);
    }
    m_fadeFrom = static_cast<uint16_t *>(heap_caps_malloc(kFrameBytes, MALLOC_CAP_SPIRAM));
    m_low = static_cast<Rgb *>(heap_caps_malloc(sizeof(Rgb) * LW * LH, MALLOC_CAP_SPIRAM));
    if (!m_fadeFrom || !m_low) return false;
    for (auto &m : m_masks) {
        m = static_cast<uint8_t *>(heap_caps_malloc(kCanvasW * kCanvasH, MALLOC_CAP_SPIRAM));
        if (!m) return false;
    }
    m_swapped = xSemaphoreCreateBinary();

    for (int x = 0; x < kCanvasW; ++x) {
        float lx = (x + 0.5f) * LW / kCanvasW - 0.5f;
        if (lx < 0) lx = 0;
        if (lx > LW - 1.001f) lx = LW - 1.001f;
        m_lx0[x] = static_cast<int16_t>(lx);
        m_lfx[x] = lx - m_lx0[x];
    }
    raster::init();
    buildMasks();
    for (int i = 0; i < static_cast<int>(ThemeId::Count); ++i) m_renderers[i] = createThemeRenderer(static_cast<ThemeId>(i));
    m_booting = m_boot.begin();
    if (!m_booting) {
        m_bootDone = true;
        log_w("[anim] boot animation skipped, alloc failed");
    }
    m_curves[0].color = rgbHex(layout::kTempColor);
    m_curves[1].color = rgbHex(layout::kHumColor);
    m_ready = true;
    log_i("[anim] buffers ready, psram free %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    return true;
}

void AnimationManager::buildMasks() {
    // 文字区域后方的柔和暗化（scrim）+ 左右暗角，与设计稿各页面一致
    struct Scrim {
        float x, y, rx, ry, a;
    };
    const Scrim home[] = {{210, 76, 230, 72, 0.42f}, {640, 76, 240, 72, 0.36f}};
    const Scrim curve[] = {{214, 80, 230, 70, 0.32f}, {642, 80, 230, 70, 0.32f}};
    const Scrim cfg[] = {{214, 71, 240, 72, 0.45f}, {642, 71, 240, 72, 0.45f}};
    struct PageScrims {
        const Scrim *s;
        int n;
    };
    const PageScrims pages[5] = {{home, 2}, {curve, 2}, {nullptr, 0}, {nullptr, 0}, {cfg, 2}};

    for (int p = 0; p < 5; ++p) {
        uint8_t *m = m_masks[p];
        for (int y = 0; y < kCanvasH; ++y) {
            for (int x = 0; x < kCanvasW; ++x) {
                const float fx = x + 0.5f, fy = y + 0.5f;
                float k = 1;
                if (fx < 90) k *= 1 - 0.55f * (1 - fx / 90);
                if (fx > kCanvasW - 90) k *= 1 - 0.55f * (1 - (kCanvasW - fx) / 90);
                for (int i = 0; i < pages[p].n; ++i) {
                    const Scrim &s = pages[p].s[i];
                    const float dx = (fx - s.x) / s.rx, dy = (fy - s.y) / s.ry;
                    const float d = sqrtf(dx * dx + dy * dy);
                    if (d < 1) k *= 1 - s.a * (1 - d);
                }
                m[y * kCanvasW + x] = static_cast<uint8_t>(k * 255 + 0.5f);
            }
        }
    }
}

bool AnimationManager::takeFrame(const uint16_t *&frame) {
    const int p = m_pending;
    if (p < 0) return false;
    m_front = p;
    m_pending = -1;
    frame = m_frames[p];
    xSemaphoreGive(m_swapped);
    return true;
}

void AnimationManager::updateParams(float dt) {
    const RadarSnapshot r = AppState::radar();
    const Presence pr = m_sys.presence;
    Targets t;
    if (pr == Presence::Leaving || pr == Presence::Sleep) {
        t = kNone;
    } else if (pr == Presence::Wakeup || r.trend > 0) {
        t = kApproach;   // 迎接 / 靠近：向中心汇聚
    } else if (r.trend < 0) {
        t = kLeave;      // 远离：向外扩散并减速
    } else if (pr == Presence::Active) {
        // 运动能量决定动画速度
        const float e = constrain(r.moveEnergy / 60.0f, 0.4f, 1.0f);
        t = {lerpf(kStill.speed, kMoving.speed, e), lerpf(kStill.ripple, kMoving.ripple, e), 0,
             lerpf(kStill.energy, kMoving.energy, e)};
    } else {
        t = kStill;
        t.energy += r.stillEnergy / 100.0f * 0.1f;   // 静止能量决定基础动态强度
    }
    // 距离决定扩散程度：越近越聚拢
    if (r.present && r.distance > 0 && t.conv == 0) t.conv = constrain((1.2f - r.distance) * 0.25f, -0.25f, 0.25f);

    // 一阶低通平滑，避免雷达数据波动造成画面突变
    const float k = 1 - expf(-dt / 0.8f);
    m_speed += (t.speed - m_speed) * k;
    m_ripple += (t.ripple - m_ripple) * k;
    m_conv += (t.conv - m_conv) * k;
    m_energy += (t.energy - m_energy) * k;
}

void AnimationManager::prepareCurves(const RenderState &rs, uint32_t now) {
    auto &hist = HistoryManager::instance();
    if (hist.version() != m_curveVer) {
        hist.snapshot(m_curveData);
        m_curveVer = m_curveData.version;
    }
    const float reveal = rs.page == PageId::Curve ? easeInOut((float(now - rs.pageT0) - 150) / 1400) : 1.0f;

    for (int idx = 0; idx < 2; ++idx) {
        CurveGeom &g = m_curves[idx];
        const float *vals = idx == 0 ? m_curveData.temp : m_curveData.hum;
        g.x0 = idx == 0 ? layout::kTempX0 : layout::kHumX0;
        g.x1 = idx == 0 ? layout::kTempX1 : layout::kHumX1;
        const float minRange = idx == 0 ? layout::kTempMinRange : layout::kHumMinRange;
        for (float &v : g.y) v = NAN;
        g.lastX = -1;
        g.showDot = false;

        float mn = 1e9f, mx = -1e9f;
        int last = -1;
        for (int i = 0; i < kBucketCount; ++i) {
            if (isnan(vals[i])) continue;
            mn = fminf(mn, vals[i]);
            mx = fmaxf(mx, vals[i]);
            last = i;
        }
        if (last < 0) continue;
        if (mx - mn < minRange) {
            const float c = (mx + mn) / 2;
            mn = c - minRange / 2;
            mx = c + minRange / 2;
        }
        const float pad = (mx - mn) * 0.15f;
        mn -= pad;
        mx += pad;
        const float top = layout::kCurveTop, bot = layout::kCurveBot;
        auto X = [&](int i) { return g.x0 + (i * float(kBucketMinutes) / 1440) * (g.x1 - g.x0); };
        auto Y = [&](float v) { return bot - (v - mn) / (mx - mn) * (bot - top); };

        // 相邻有效点之间用 Catmull-Rom 平滑；间隔超过 3 个桶视为断开
        int prev = -1, prev2 = -1;
        for (int i = 0; i < kBucketCount; ++i) {
            if (isnan(vals[i])) continue;
            if (prev >= 0 && i - prev <= 3) {
                int next = -1;
                for (int j = i + 1; j < kBucketCount && j - i <= 3; ++j)
                    if (!isnan(vals[j])) { next = j; break; }
                const float p1 = Y(vals[prev]), p2 = Y(vals[i]);
                const float p0 = (prev2 >= 0 && prev - prev2 <= 3) ? Y(vals[prev2]) : p1;
                const float p3 = next >= 0 ? Y(vals[next]) : p2;
                const float xa = X(prev), xb = X(i);
                for (int col = static_cast<int>(ceilf(xa)); col <= static_cast<int>(xb); ++col) {
                    const float s = (col - xa) / (xb - xa);
                    const float s2 = s * s, s3 = s2 * s;
                    const float yv = 0.5f * (2 * p1 + (-p0 + p2) * s + (2 * p0 - 5 * p1 + 4 * p2 - p3) * s2 +
                                             (-p0 + 3 * p1 - 3 * p2 + p3) * s3);
                    const int k = col - g.x0;
                    if (k >= 0 && k < kCurveCols) g.y[k] = constrain(yv, top - 4, bot + 4);
                }
            } else {
                const int k = static_cast<int>(X(i) + 0.5f) - g.x0;   // 孤立点
                if (k >= 0 && k < kCurveCols) g.y[k] = Y(vals[i]);
            }
            prev2 = prev;
            prev = i;
        }
        g.lastX = X(last);
        g.lastY = Y(vals[last]);
        g.clipX = g.x0 - 4 + (g.lastX - g.x0) * reveal + 8;
        g.showDot = reveal >= 1 && !m_sensor.error;
    }
}

void AnimationManager::dotRow(float *acc, int y, float x, float yc, const Rgb &color, float t, float r, float alpha) {
    // 缓慢呼吸的柔和光点：外圈径向渐变 + 偏白的核心
    const float b = 0.6f + 0.4f * sinf(t * 2.2f);
    raster::radial(acc, y, x, yc, r * 4, color, 0.55f * b * alpha);
    raster::disc(acc, y, x, yc, r * 0.8f, mix(color, kWhite, 0.35f), alpha);
}

void AnimationManager::drawCurveRow(int idx, float alpha, float offsetX, int y, float *acc) {
    const CurveGeom &g = m_curves[idx];
    if (g.lastX < 0 || alpha <= 0.01f) return;
    const float fy = y + 0.5f;
    const float top = layout::kCurveTop, fillBot = layout::kCurveBot + 6;
    // 曲线下方填充：由曲线色 30% 渐变到完全透明
    const float fillA = 0.30f * clamp01(1 - (fy - top) / (fillBot - top)) * alpha;
    const int off = static_cast<int>(lroundf(offsetX));
    const int cMax = std::min(g.x1, static_cast<int>(g.clipX));
    for (int col = g.x0; col <= cMax; ++col) {
        const int k = col - g.x0;
        const float yc = g.y[k];
        if (isnan(yc)) continue;
        const int sx = col + off;
        if (sx < 0 || sx >= kCanvasW) continue;
        float *p = acc + sx * 3;
        const float yl = (k > 0 && !isnan(g.y[k - 1])) ? g.y[k - 1] : yc;
        const float yr = (k + 1 < kCurveCols && !isnan(g.y[k + 1])) ? g.y[k + 1] : yc;
        const float slope = (yr - yl) * 0.5f;
        const float d = fabsf(fy - yc) / sqrtf(1 + slope * slope);
        if (fy >= yc && fy <= fillBot) blend(p, g.color, fillA);
        if (d < 3.5f) blend(p, g.color, 0.14f * clamp01(3.5f - d) * alpha);   // 6px 柔光描边
        if (d < 1.5f) blend(p, g.color, 0.95f * clamp01(1.5f - d) * alpha);   // 2px 主线
    }
    if (g.showDot) dotRow(acc, y, g.lastX + off, g.lastY, g.color, m_ctx.t * 1.4f, 2.8f, alpha);
}

void AnimationManager::drawPageOverlay(PageId page, float alpha, float offsetX, int y, float *acc) {
    if (alpha <= 0.01f) return;
    switch (page) {
        case PageId::Home:
            // 环境状态前的呼吸光点：正常用主题主色，传感器异常用异常色
            if (m_sensor.error)
                dotRow(acc, y, layout::kComfortDotX + offsetX, layout::kComfortDotY, rgbHex(layout::kErrColor), m_ctx.t, 2.5f, alpha);
            else if (m_sensor.hasValue)
                dotRow(acc, y, layout::kComfortDotX + offsetX, layout::kComfortDotY, m_ctx.pal.primary, m_ctx.t, 2.5f, alpha);
            break;
        case PageId::Curve:
            drawCurveRow(0, alpha, offsetX, y, acc);
            drawCurveRow(1, alpha, offsetX, y, acc);
            break;
        case PageId::Provision: {
            const ProvState s = m_sys.provState;
            const Rgb c = s == ProvState::Failed ? rgbHex(layout::kErrColor)
                          : s == ProvState::Success ? m_ctx.pal.highlight
                                                    : m_ctx.pal.primary;
            const bool busy = s == ProvState::PhoneConnected || s == ProvState::Saving || s == ProvState::Connecting;
            dotRow(acc, y, layout::kCfgDotX + offsetX, layout::kCfgDotY, c, m_ctx.t * (busy ? 2.5f : 1.0f), 2.5f, alpha);
            break;
        }
        default: break;
    }
}

void AnimationManager::renderFrame(uint32_t now, float dtReal) {
    const RenderState rs = AppState::render();
    m_sensor = AppState::sensor();
    m_sys = AppState::system();
    const AppConfig cfg = ConfigManager::instance().get();
    if (m_booting) {
        if (m_bootT0 == 0) m_bootT0 = now ? now : 1;
        if (now - m_bootT0 < kBootMs) {
            renderBoot((now - m_bootT0) / 1000.0f, cfg.theme);
            return;
        }
        // 开机动画结束：以最后一帧为起点交叉淡化到当前主题，并通知 UI 显示文字
        m_booting = false;
        m_boot.release();
        memcpy(m_fadeFrom, m_frames[m_front], kFrameBytes);
        m_themeFading = true;
        m_themeFadeT0 = now;
        m_theme = rs.theme;
        m_firstFrame = false;
        m_bootDone = true;
    }

    // 主题切换：冻结当前显示帧，1000ms 交叉淡化
    if (rs.theme != m_theme) {
        if (!m_firstFrame) {
            memcpy(m_fadeFrom, m_frames[m_front], kFrameBytes);
            m_themeFading = true;
            m_themeFadeT0 = now;
        }
        m_theme = rs.theme;
    }
    m_firstFrame = false;
    const float tp = m_themeFading ? easeInOut(float(now - m_themeFadeT0) / kThemeFadeMs) : 1.0f;
    if (tp >= 1) m_themeFading = false;

    // 温度色温微调（±15°），湿度影响形态与透明度
    const float temp = m_sensor.hasValue ? m_sensor.temp : 24;
    m_hueShift = roundf(constrain((temp - 24) / 6, -1.0f, 1.0f) * 15);

    updateParams(dtReal);
    const bool info = rs.page == PageId::Info;
    const float pageSlow = info ? 0.5f : 1.0f;   // 设备信息页弱化动画
    const float speedK = cfg.animSpeed == AnimSpeed::Slow ? 0.6f : cfg.animSpeed == AnimSpeed::Fast ? 1.5f : 1.0f;
    const float dimTarget = info ? 0.4f : rs.page == PageId::Provision ? 0.5f : 0.0f;
    m_dim += (dimTarget - m_dim) * (1 - expf(-dtReal / 0.3f));

    m_ctx.dt = dtReal * m_speed * speedK * pageSlow;
    m_ctx.t += m_ctx.dt;
    m_ctx.speed = m_speed;
    m_ctx.ripple = m_ripple;
    m_ctx.conv = m_conv;
    m_ctx.energy = m_energy;
    m_ctx.hum = m_sensor.hasValue ? constrain(m_sensor.hum, 0.0f, 99.0f) : 50;
    m_ctx.pal = makePalette(m_theme, m_hueShift);

    ThemeRenderer *r = m_renderers[static_cast<int>(m_theme)];
    r->update(m_ctx);
    const bool field = r->hasField();
    if (field) {
        Rgb *o = m_low;
        for (int j = 0; j < LH; ++j) {
            const float ny = (j + 0.5f) / LH;
            for (int i = 0; i < LW; ++i) *o++ = r->field(m_ctx, (i + 0.5f) / LW * kAspect, ny);
        }
    }

    // 页面过渡：600ms 交叉淡化 + 16px 位移
    const bool trans = rs.prevPage != rs.page && now - rs.pageT0 < kPageFadeMs;
    const float pp = trans ? easeInOut(float(now - rs.pageT0) / kPageFadeMs) : 1.0f;
    const uint8_t *mCur = m_masks[maskIndex(rs.page)];
    const uint8_t *mPrev = m_masks[maskIndex(rs.prevPage)];
    // 文字层（曲线、光点）随唤醒 / 熄屏渐显渐隐，时序与 UI 一致
    const float ta = rs.textVisible ? easeInOut((float(now - rs.textT0) - kTextWakeDelay) / kWakeFadeMs)
                                    : 1 - easeInOut(float(now - rs.textT0) / 450.0f);
    if (rs.page == PageId::Curve || (trans && rs.prevPage == PageId::Curve)) prepareCurves(rs, now);

    const float dimK = (1 - m_dim) / 255.0f;
    // 艺术展示页自定义图片：权重随页面过渡变化，停留在页面 C 时为 1
    float artW = 0;
    if (rs.page == PageId::Art) artW = trans ? pp : 1.0f;
    else if (trans && rs.prevPage == PageId::Art) artW = 1 - pp;
    ArtStore &art = ArtStore::instance();
    const bool artLocked = artW > 0 && art.supported() && art.lock();
    const uint16_t *artPx[ArtStore::kSides] = {nullptr, nullptr};
    if (artLocked)
        for (int s = 0; s < ArtStore::kSides; ++s) artPx[s] = art.pixels(s);
    uint16_t *dst = m_frames[1 - m_front];
    for (int y = 0; y < kCanvasH; ++y) {
        float *acc = g_acc;
        // 1. 底色：低分辨率色场双线性放大
        if (field) {
            float ly = (y + 0.5f) * LH / kCanvasH - 0.5f;
            if (ly < 0) ly = 0;
            int y0 = static_cast<int>(ly);
            if (y0 > LH - 2) y0 = LH - 2;
            const float fy = constrain(ly - y0, 0.0f, 1.0f);
            const Rgb *a = m_low + y0 * LW, *b = a + LW;
            for (int i = 0; i < LW; ++i) {
                g_lowRow[i * 3] = a[i].r + (b[i].r - a[i].r) * fy;
                g_lowRow[i * 3 + 1] = a[i].g + (b[i].g - a[i].g) * fy;
                g_lowRow[i * 3 + 2] = a[i].b + (b[i].b - a[i].b) * fy;
            }
            for (int x = 0; x < kCanvasW; ++x) {
                const float *c0 = g_lowRow + m_lx0[x] * 3;
                const float f = m_lfx[x];
                acc[x * 3] = c0[0] + (c0[3] - c0[0]) * f;
                acc[x * 3 + 1] = c0[1] + (c0[4] - c0[1]) * f;
                acc[x * 3 + 2] = c0[2] + (c0[5] - c0[2]) * f;
            }
        } else {
            r->baseRow(m_ctx, y, acc);
        }
        // 2. 主题细节（粒子、花瓣、星点、波浪线）
        r->row(m_ctx, y, acc);

        // 3. 暗化遮罩（文字区域 scrim + 暗角）与页面整体压暗
        const uint8_t *rc = mCur + y * kCanvasW, *rp = mPrev + y * kCanvasW;
        for (int x = 0; x < kCanvasW; ++x) {
            const float m = trans ? rp[x] + (rc[x] - rp[x]) * pp : rc[x];
            const float k = m * dimK;
            acc[x * 3] *= k;
            acc[x * 3 + 1] *= k;
            acc[x * 3 + 2] *= k;
        }

        // 4. 页面图形层：曲线、呼吸光点
        if (trans) {
            drawPageOverlay(rs.prevPage, (1 - pp) * ta, -kPageShiftPx * pp, y, acc);
            drawPageOverlay(rs.page, pp * ta, kPageShiftPx * (1 - pp), y, acc);
        } else {
            drawPageOverlay(rs.page, ta, 0, y, acc);
        }

        // 5. 主题交叉淡化 + 有序抖动量化到 RGB565
        uint16_t *out = dst + y * kCanvasW;
        const uint16_t *old = m_fadeFrom + y * kCanvasW;
        const float *bay = kBayer + ((y & 3) << 2);
        const uint16_t *imgRow[ArtStore::kSides] = {artPx[0] ? artPx[0] + y * kPanelW : nullptr,
                                                    artPx[1] ? artPx[1] + y * kPanelW : nullptr};
        for (int x = 0; x < kCanvasW; ++x) {
            float cr = acc[x * 3], cg = acc[x * 3 + 1], cb = acc[x * 3 + 2];
            float d = bay[x & 3];
            const int side = x < kPanelW ? 0 : 1;
            if (imgRow[side]) {
                // 图片一侧：完全静态，停留在页面 C 且无主题淡化时直接输出原始像素
                const uint16_t p = imgRow[side][x - side * kPanelW];
                if (artW >= 1 && tp >= 1) {
                    out[x] = p;
                    continue;
                }
                const float ir = (p >> 11) * (255.0f / 31), ig = ((p >> 5) & 0x3F) * (255.0f / 63), ib = (p & 0x1F) * (255.0f / 31);
                cr += (ir - cr) * artW;
                cg += (ig - cg) * artW;
                cb += (ib - cb) * artW;
                if (artW >= 1) d = 0;   // 主题淡化期间不抖动，图片像素保持不变
            }
            if (tp < 1) {
                const uint16_t o = old[x];
                cr = ((o >> 11) * (255.0f / 31)) + (cr - (o >> 11) * (255.0f / 31)) * tp;
                cg = (((o >> 5) & 0x3F) * (255.0f / 63)) + (cg - ((o >> 5) & 0x3F) * (255.0f / 63)) * tp;
                cb = ((o & 0x1F) * (255.0f / 31)) + (cb - (o & 0x1F) * (255.0f / 31)) * tp;
            }
            out[x] = toRgb565(cr, cg, cb, d);
        }
    }
    if (artLocked) art.unlock();
}

void AnimationManager::renderBoot(float t, ThemeId theme) {
    m_boot.update(t, makePalette(theme, 0));
    uint16_t *dst = m_frames[1 - m_front];
    for (int y = 0; y < kCanvasH; ++y) {
        memset(g_acc, 0, sizeof(g_acc));
        m_boot.row(y, g_acc);
        uint16_t *out = dst + y * kCanvasW;
        const float *bay = kBayer + ((y & 3) << 2);
        for (int x = 0; x < kCanvasW; ++x) out[x] = toRgb565(g_acc[x * 3], g_acc[x * 3 + 1], g_acc[x * 3 + 2], bay[x & 3]);
    }
}
void AnimationManager::task(void *) {
    auto &self = instance();
    uint32_t last = millis();
    uint32_t fpsT0 = last;
    int frames = 0;
    for (;;) {
        const uint32_t start = millis();
        const float dt = constrain((start - last) / 1000.0f, 0.0f, 0.25f);
        last = start;

        // 无人熄屏后停止渲染
        const SystemSnapshot sys = AppState::system();
        if (sys.presence == Presence::Sleep && DisplayManager::instance().backlightOff()) {
            self.m_fps = 0;
            vTaskDelay(pdMS_TO_TICKS(100));
            last = millis();
            continue;
        }

        self.renderFrame(start, dt);
        self.m_pending = 1 - self.m_front;
        // 等待 UI 切换到新帧后才能写另一块缓冲
        while (self.m_pending >= 0) xSemaphoreTake(self.m_swapped, pdMS_TO_TICKS(100));

        ++frames;
        if (start - fpsT0 >= 2000) {
            self.m_fps = frames * 1000.0f / (start - fpsT0);
            fpsT0 = start;
            frames = 0;
        }
        // 配置页与设备信息页降帧
        const RenderState rs = AppState::render();
        const int fps = self.m_booting ? kBootFps : (rs.page == PageId::Provision || rs.page == PageId::Info) ? 8 : kTargetFps;
        const uint32_t elapsed = millis() - start;
        const uint32_t period = 1000 / fps;
        vTaskDelay(pdMS_TO_TICKS(elapsed < period ? period - elapsed : 1));
    }
}

}  // namespace af
