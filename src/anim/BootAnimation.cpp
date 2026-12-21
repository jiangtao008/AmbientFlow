/**
 * @file BootAnimation.cpp
 * @brief 开机动画实现（时间轴见 BootAnimation.h，总长 kBootMs）
 * @author Ambient Flow
 * @date 2026-12-01
 */
#include "anim/BootAnimation.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <string.h>
#include "anim/ThemeRenderers.h"
#include "assets/boot/boot_logo.h"
namespace af {
using namespace bootlogo;
namespace {
constexpr float W = kCanvasW;
constexpr float kCx = W / 2;
constexpr float kCy = kTitleY + kTitleH / 2.0f;
constexpr int kPad = 12;
constexpr int kBW = kTitleW + kPad * 2, kBH = kTitleH + kPad * 2;

template <typename T>
T *allocPsram(size_t n) {
    void *p = heap_caps_malloc(sizeof(T) * n, MALLOC_CAP_SPIRAM);
    return static_cast<T *>(p ? p : malloc(sizeof(T) * n));
}
inline float easeOutCubic(float t) {
    const float u = 1 - clamp01(t);
    return 1 - u * u * u;
}
inline float easeInOutCubic(float t) {
    t = clamp01(t);
    return t < 0.5f ? 4 * t * t * t : 1 - (-2 * t + 2) * (-2 * t + 2) * (-2 * t + 2) / 2;
}
// 半径 r 的盒式模糊（水平 + 垂直各一遍），连做 3 次近似高斯
void boxBlur(float *buf, float *tmp, int w, int h, int r) {
    const float inv = 1.0f / (2 * r + 1);
    for (int y = 0; y < h; ++y) {
        const float *s = buf + y * w;
        float *d = tmp + y * w;
        for (int x = 0; x < w; ++x) {
            float sum = 0;
            for (int k = -r; k <= r; ++k) {
                const int xx = x + k;
                if (xx >= 0 && xx < w) sum += s[xx];
            }
            d[x] = sum * inv;
        }
    }
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y) {
            float sum = 0;
            for (int k = -r; k <= r; ++k) {
                const int yy = y + k;
                if (yy >= 0 && yy < h) sum += tmp[yy * w + x];
            }
            buf[y * w + x] = sum * inv;
        }
    }
}
}  // namespace

bool BootAnimation::begin() {
    m_p = allocPsram<Particle>(kParticles);
    m_bloom = allocPsram<float>(kBW * kBH);
    m_thr = allocPsram<uint8_t>(kTitleW * kTitleH);
    m_gx = allocPsram<float>(kCanvasW);
    m_grad = allocPsram<Rgb>(kTitleW);
    float *tmp = allocPsram<float>(kBW * kBH);
    if (!m_p || !m_bloom || !m_thr || !m_gx || !m_grad || !tmp) {
        free(tmp);
        release();
        return false;
    }
    // 文字光晕
    memset(m_bloom, 0, sizeof(float) * kBW * kBH);
    for (int y = 0; y < kTitleH; ++y) {
        for (int x = 0; x < kTitleW; ++x) m_bloom[(y + kPad) * kBW + x + kPad] = kTitleMask[y * kTitleW + x] * (1.0f / 255);
    }
    for (int i = 0; i < 3; ++i) boxBlur(m_bloom, tmp, kBW, kBH, 4);
    free(tmp);
    // 显现阈值：平滑噪声，让笔画成片地浮现
    for (int y = 0; y < kTitleH; ++y) {
        for (int x = 0; x < kTitleW; ++x) m_thr[y * kTitleW + x] = static_cast<uint8_t>(noise3(x * 0.09f, y * 0.09f, 5.0f) * 255);
    }
    for (int x = 0; x < kCanvasW; ++x) {
        const float d = (x + 0.5f - kCx) / 300;
        m_gx[x] = expf(-d * d);
    }
    // 光点：起点沿光线分布，离中心越远出发越晚（等光线展开到那里）；终点随机落在笔画内
    for (int n = 0; n < kParticles; ++n) {
        Particle &p = m_p[n];
        int tx = kTitleW / 2, ty = kTitleH / 2;
        for (int k = 0; k < 64; ++k) {
            const int x = static_cast<int>(hash3(n, k, 1) * kTitleW) % kTitleW;
            const int y = static_cast<int>(hash3(n, k, 2) * kTitleH) % kTitleH;
            if (kTitleMask[y * kTitleW + x] > 153) {
                tx = x;
                ty = y;
                break;
            }
        }
        p.tx = kTitleX + tx + 0.5f;
        p.ty = kTitleY + ty + 0.5f;
        p.sx = kCx + (hash3(n, 2, 9) * 2 - 1) * W * 0.47f;
        p.sy = kCy + (hash3(n, 3, 9) - 0.5f) * 3;
        p.launch = 0.12f + 0.25f * fabsf(p.sx - kCx) / (W / 2) + hash3(n, 4, 9) * 0.2f;
        p.dur = 0.6f + hash3(n, 5, 9) * 0.2f;
        p.mx = (p.sx + p.tx) / 2 + (hash3(n, 6, 9) - 0.5f) * 160;
        p.my = (p.sy + p.ty) / 2 + (hash3(n, 7, 9) - 0.5f) * 110;
        p.r = 0.8f + hash3(n, 8, 9) * 0.8f;
        p.alpha = 0;
    }
    return true;
}

void BootAnimation::release() {
    free(m_p);
    free(m_bloom);
    free(m_thr);
    free(m_gx);
    free(m_grad);
    m_p = nullptr;
    m_bloom = nullptr;
    m_thr = nullptr;
    m_gx = nullptr;
    m_grad = nullptr;
}

void BootAnimation::update(float t, const Palette &pal) {
    m_pal = pal;
    // 时间轴（秒）：光线 0~0.8，光点 0.12~1.6，文字显现 0.85~1.4，高光 1.3~1.85，副标题 1.4~1.8
    m_half = W / 2 * easeOutCubic(t / 0.4f);
    m_streakA = smoothstepf(0, 0.08f, t) * (1 - smoothstepf(0.35f, 0.8f, t));
    m_fill = smoothstepf(0.85f, 1.4f, t);
    m_sheen = t > 1.3f && t < 1.9f;
    m_sheenX = kTitleX - 60 + (kTitleW + 120) * smoothstepf(1.3f, 1.85f, t);
    m_subA = smoothstepf(1.4f, 1.8f, t) * 0.7f;
    m_breath = 0.85f + 0.15f * sinf(t * 5);
    for (int i = 0; i < kTitleW; ++i) m_grad[i] = mix(mix(pal.primary, pal.secondary, float(i) / kTitleW), pal.highlight, 0.35f);
    m_bloomCol = mix(mix(pal.primary, pal.secondary, 0.5f), pal.highlight, 0.35f);
    for (int n = 0; n < kParticles; ++n) {
        Particle &p = m_p[n];
        const float u = (t - p.launch) / p.dur;
        if (u <= 0) {
            p.alpha = 0;
            continue;
        }
        const float e = easeInOutCubic(u), ie = 1 - e;
        p.x = ie * ie * p.sx + 2 * ie * e * p.mx + e * e * p.tx;
        p.y = ie * ie * p.sy + 2 * ie * e * p.my + e * e * p.ty;
        // 飞行中变大，到达后随文字显现淡出
        p.alpha = u < 1 ? 0.9f : 0.9f * (1 - smoothstepf(0, 0.35f, t - p.launch - p.dur));
        p.R = p.r * 3.5f * (1 + 1.2f * sinf(3.14159f * clamp01(u)));
        p.col = mix(pal.primary, pal.secondary, hash3(n, 10, 9));
    }
}

void BootAnimation::row(int y, float *acc) const {
    const float fy = y + 0.5f;
    const Rgb &hl = m_pal.highlight;
    // 1. 背景柔光
    if (m_fill > 0) {
        const float d = (fy - kCy) / 55;
        const float k = 0.07f * m_fill * expf(-d * d);
        const Rgb &c = m_pal.primary;
        for (int x = 0; x < kCanvasW; ++x) {
            const float a = k * m_gx[x];
            acc[x * 3] += c.r * a;
            acc[x * 3 + 1] += c.g * a;
            acc[x * 3 + 2] += c.b * a;
        }
    }
    // 2. 中心光线：细亮线芯 + 宽柔光，两端渐隐
    if (m_streakA > 0.001f && m_half > 1) {
        const float dy = fy - kCy;
        const float v = (expf(-dy * dy / 2) + 0.25f * expf(-dy * dy / 120)) * m_streakA;
        if (v > 0.002f) {
            int x0 = static_cast<int>(kCx - m_half), x1 = static_cast<int>(kCx + m_half) + 1;
            if (x0 < 0) x0 = 0;
            if (x1 > kCanvasW - 1) x1 = kCanvasW - 1;
            for (int x = x0; x <= x1; ++x) {
                const float hx = fabsf(x + 0.5f - kCx) / m_half;
                if (hx >= 1) continue;
                const float a = v * (1 - smoothstepf(0.6f, 1.0f, hx));
                acc[x * 3] += hl.r * a;
                acc[x * 3 + 1] += hl.g * a;
                acc[x * 3 + 2] += hl.b * a;
            }
        }
    }
    // 3. 文字光晕与文字
    if (m_fill > 0) {
        const int by = y - (kTitleY - kPad);
        if (by >= 0 && by < kBH) {
            const float *b = m_bloom + by * kBW;
            const float k = 0.55f * m_fill * m_breath;
            for (int i = 0; i < kBW; ++i) {
                const int x = kTitleX - kPad + i;
                if (x < 0 || x >= kCanvasW || b[i] < 0.004f) continue;
                acc[x * 3] += m_bloomCol.r * b[i] * k;
                acc[x * 3 + 1] += m_bloomCol.g * b[i] * k;
                acc[x * 3 + 2] += m_bloomCol.b * b[i] * k;
            }
        }
        const int ty = y - kTitleY;
        if (ty >= 0 && ty < kTitleH) {
            const uint8_t *m = kTitleMask + ty * kTitleW, *th = m_thr + ty * kTitleW;
            const float lvl = m_fill * 1.3f - 0.15f;
            const float skew = (fy - kCy) * 0.45f;   // 高光带向右倾斜
            for (int i = 0; i < kTitleW; ++i) {
                if (!m[i]) continue;
                const float a = m[i] * (1.0f / 255), thr = th[i] * (1.0f / 255);
                const float rev = smoothstepf(thr - 0.12f, thr + 0.12f, lvl);
                float sh = 0;
                if (m_sheen) {
                    const float d = (kTitleX + i + 0.5f + skew - m_sheenX) / 14;
                    sh = d * d < 9 ? expf(-d * d) * 0.8f : 0;
                }
                float *p = acc + (kTitleX + i) * 3;
                p[0] += (m_grad[i].r * rev + hl.r * sh) * a;
                p[1] += (m_grad[i].g * rev + hl.g * sh) * a;
                p[2] += (m_grad[i].b * rev + hl.b * sh) * a;
            }
        }
    }
    // 4. 副标题
    const int sy = y - kSubY;
    if (m_subA > 0.001f && sy >= 0 && sy < kSubH) {
        const uint8_t *m = kSubMask + sy * kSubW;
        for (int i = 0; i < kSubW; ++i) {
            if (!m[i]) continue;
            const float a = m[i] * (m_subA / 255);
            float *p = acc + (kSubX + i) * 3;
            p[0] += hl.r * a;
            p[1] += hl.g * a;
            p[2] += hl.b * a;
        }
    }
    // 5. 光点
    for (int n = 0; n < kParticles; ++n) {
        const Particle &p = m_p[n];
        if (p.alpha > 0.01f) raster::glow(acc, y, p.x, p.y, p.R, p.col, p.alpha);
    }
}
}  // namespace af
