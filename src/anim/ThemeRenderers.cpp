/**
 * @file ThemeRenderers.cpp
 * @brief 主题背景生成算法实现
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "anim/ThemeRenderers.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <string.h>

namespace af {

namespace {
constexpr float W = kCanvasW;
constexpr float H = kCanvasH;
constexpr float kAspect = W / H;
constexpr float kCx0 = kAspect / 2;   // 色场坐标系的水平中心
const Rgb kWhite{255, 255, 255};

// 光斑径向剖面（与设计稿 makeSprite 渐变一致）：按 d² 查表
float g_glowA[257];
float g_glowW[257];
// 花瓣形状遮罩：32x32 覆盖 [-1.1, 1.1]²
constexpr int kPetalN = 32;
constexpr float kPetalExt = 1.1f;
uint8_t g_petalMask[kPetalN * kPetalN];

inline void blend(float *p, const Rgb &c, float a) {
    p[0] += (c.r - p[0]) * a;
    p[1] += (c.g - p[1]) * a;
    p[2] += (c.b - p[2]) * a;
}

// 花瓣路径：顶端带缺口，(0,1) 为花瓣底部尖端
void buildPetalMask() {
    float px[80], py[80];
    int n = 0;
    auto bez = [&](float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3) {
        for (int i = 1; i <= 16; ++i) {
            const float t = i / 16.0f, u = 1 - t;
            px[n] = u * u * u * x0 + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * x3;
            py[n] = u * u * u * y0 + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * y3;
            ++n;
        }
    };
    px[n] = 0; py[n] = 1; ++n;
    bez(0, 1, -0.95f, 0.35f, -0.75f, -0.85f, -0.16f, -1);
    px[n] = 0; py[n] = -0.8f; ++n;
    px[n] = 0.16f; py[n] = -1; ++n;
    bez(0.16f, -1, 0.75f, -0.85f, 0.95f, 0.35f, 0, 1);

    for (int j = 0; j < kPetalN; ++j) {
        for (int i = 0; i < kPetalN; ++i) {
            int inside = 0;
            for (int sy = 0; sy < 4; ++sy) {
                for (int sx = 0; sx < 4; ++sx) {
                    const float x = ((i + (sx + 0.5f) / 4) / kPetalN * 2 - 1) * kPetalExt;
                    const float y = ((j + (sy + 0.5f) / 4) / kPetalN * 2 - 1) * kPetalExt;
                    bool in = false;
                    for (int a = 0, b = n - 1; a < n; b = a++) {
                        if ((py[a] > y) != (py[b] > y) && x < (px[b] - px[a]) * (y - py[a]) / (py[b] - py[a]) + px[a]) in = !in;
                    }
                    inside += in;
                }
            }
            g_petalMask[j * kPetalN + i] = static_cast<uint8_t>(inside * 255 / 16);
        }
    }
}

struct Star {
    float x, y, r, ph, sp;
};
Star g_stars[110];

}  // namespace

// ============================== raster ==============================

void raster::init() {
    for (int i = 0; i <= 256; ++i) {
        const float d = sqrtf(i / 256.0f);
        float a;
        if (d < 0.12f) a = lerpf(1.0f, 0.85f, d / 0.12f);
        else if (d < 0.4f) a = lerpf(0.85f, 0.22f, (d - 0.12f) / 0.28f);
        else a = lerpf(0.22f, 0.0f, (d - 0.4f) / 0.6f);
        g_glowA[i] = a;
        g_glowW[i] = d < 0.12f ? 0.5f * (1 - d / 0.12f) : 0;   // 中心偏白
    }
    buildPetalMask();
    for (int i = 0; i < 110; ++i) {
        g_stars[i] = {hash3(i, 1, 7) * W, hash3(i, 2, 7) * H, 0.4f + hash3(i, 3, 7) * 0.9f, hash3(i, 4, 7) * 6.28f,
                      0.4f + hash3(i, 5, 7)};
    }
}

void raster::glow(float *acc, int y, float cx, float cy, float R, const Rgb &c, float alpha) {
    const float dy = y + 0.5f - cy;
    if (alpha <= 0.002f || fabsf(dy) >= R) return;
    const float half = sqrtf(R * R - dy * dy);
    int x0 = static_cast<int>(cx - half), x1 = static_cast<int>(cx + half) + 1;
    if (x0 < 0) x0 = 0;
    if (x1 > kCanvasW - 1) x1 = kCanvasW - 1;
    const float inv = 256.0f / (R * R);
    const float dy2 = dy * dy;
    float *p = acc + x0 * 3;
    for (int x = x0; x <= x1; ++x, p += 3) {
        const float dx = x + 0.5f - cx;
        const int idx = static_cast<int>((dx * dx + dy2) * inv);
        if (idx >= 256) continue;
        const float a = g_glowA[idx] * alpha, w = g_glowW[idx];
        p[0] += (c.r + (255 - c.r) * w) * a;
        p[1] += (c.g + (255 - c.g) * w) * a;
        p[2] += (c.b + (255 - c.b) * w) * a;
    }
}

void raster::disc(float *acc, int y, float cx, float cy, float r, const Rgb &c, float alpha) {
    const float dy = y + 0.5f - cy;
    if (fabsf(dy) >= r + 1) return;
    int x0 = static_cast<int>(cx - r - 1), x1 = static_cast<int>(cx + r + 1);
    if (x0 < 0) x0 = 0;
    if (x1 > kCanvasW - 1) x1 = kCanvasW - 1;
    // 半径小于 1px 时用面积近似覆盖率
    const float area = r < 0.7f ? r * r * 3.14159f : 1.0f;
    const float rr = r < 0.7f ? 0.7f : r;
    for (int x = x0; x <= x1; ++x) {
        const float dx = x + 0.5f - cx;
        const float cov = clamp01(rr + 0.5f - sqrtf(dx * dx + dy * dy));
        if (cov > 0) blend(acc + x * 3, c, cov * alpha * area);
    }
}

void raster::radial(float *acc, int y, float cx, float cy, float R, const Rgb &c, float alpha) {
    const float dy = y + 0.5f - cy;
    if (fabsf(dy) >= R) return;
    const float half = sqrtf(R * R - dy * dy);
    int x0 = static_cast<int>(cx - half), x1 = static_cast<int>(cx + half) + 1;
    if (x0 < 0) x0 = 0;
    if (x1 > kCanvasW - 1) x1 = kCanvasW - 1;
    const float invR = 1.0f / R;
    for (int x = x0; x <= x1; ++x) {
        const float dx = x + 0.5f - cx;
        const float d = sqrtf(dx * dx + dy * dy) * invR;
        if (d < 1) blend(acc + x * 3, c, (1 - d) * alpha);
    }
}

void raster::petal(float *acc, int y, const Petal &p) {
    const float dy = y + 0.5f - p.cy;
    if (fabsf(dy) >= p.R) return;
    int x0 = static_cast<int>(p.cx - p.R), x1 = static_cast<int>(p.cx + p.R) + 1;
    if (x0 < 0) x0 = 0;
    if (x1 > kCanvasW - 1) x1 = kCanvasW - 1;
    const float isx = 1.0f / p.sx, isy = 1.0f / p.sy;
    constexpr float kScale = kPetalN / (2 * kPetalExt);
    for (int x = x0; x <= x1; ++x) {
        const float dx = x + 0.5f - p.cx;
        // 逆变换到花瓣单位坐标
        const float u = (dx * p.cosr + dy * p.sinr) * isx;
        const float v = (-dx * p.sinr + dy * p.cosr) * isy;
        const float mx = (u + kPetalExt) * kScale - 0.5f, my = (v + kPetalExt) * kScale - 0.5f;
        if (mx < 0 || my < 0 || mx >= kPetalN - 1 || my >= kPetalN - 1) continue;
        const int ix = static_cast<int>(mx), iy = static_cast<int>(my);
        const float fx = mx - ix, fy = my - iy;
        const uint8_t *m = g_petalMask + iy * kPetalN + ix;
        const float cov = lerpf(lerpf(m[0], m[1], fx), lerpf(m[kPetalN], m[kPetalN + 1], fx), fy) * (1.0f / 255);
        if (cov <= 0.004f) continue;
        const float g = clamp01((v + 1) * 0.5f);
        blend(acc + x * 3, mix(p.c1, p.c2, g), cov * p.alpha * lerpf(0.95f, 0.9f, g));
    }
}

void raster::stars(float *acc, int y, float t, float amount, const Rgb &tint) {
    const Rgb col = mix(kWhite, tint, 0.3f);
    for (const Star &s : g_stars) {
        if (fabsf(y + 0.5f - s.y) >= s.r + 1) continue;
        const float a = amount * (0.25f + 0.75f * (0.5f + 0.5f * sinf(t * s.sp * 1.3f + s.ph))) * (s.r > 1.1f ? 1.0f : 0.6f);
        disc(acc, y, s.x, s.y, s.r, col, a);
    }
}

// ============================== 主题 ==============================

namespace {

// 靠近时向中心汇聚的包络
inline float convEnv(float conv, float dx, float base, float gain, float width) {
    return conv > 0 ? lerpf(1.0f, base + gain * expf(-(dx * dx) / width), conv) : 1.0f;
}

class FluidRenderer : public ThemeRenderer {
public:
    Rgb field(const FrameCtx &c, float nx, float ny) override {
        const Palette &pl = c.pal;
        const float freq = 1.2f - c.hum / 100 * 0.45f, alphaK = 1 - c.hum / 100 * 0.25f;
        const float dx = nx - kCx0, dy = ny - 0.5f;
        const float zoom = 1 - c.conv * 0.18f;
        float px = (kCx0 + dx * zoom) * freq;
        const float py = (0.5f + dy * zoom) * freq * 1.6f;
        if (c.ripple > 0.01f) {
            const float rr = sqrtf(dx * dx + dy * dy * 4);
            px += c.ripple * 0.05f * sinf(rr * 7 - c.t * 2.4f);
        }
        const float q1 = fbm(px, py, c.t * 0.05f), q2 = fbm(px + 5.2f, py + 1.3f, c.t * 0.05f);
        const float r = fbm(px + 1.9f * q1, py + 1.9f * q2, c.t * 0.035f + 3);
        const float a = smoothstepf(0.36f, 0.78f, r), b = smoothstepf(0.42f, 0.78f, q2), hl = smoothstepf(0.66f, 0.86f, r);
        const float k = convEnv(c.conv, dx, 0.35f, 0.9f, 2.2f) * alphaK * (0.85f + 0.3f * c.energy);
        Rgb out = mix(pl.base, mix(pl.primary, pl.base, 0.45f), a * 0.9f * k);
        out = mix(out, mix(pl.secondary, pl.base, 0.4f), b * a * 0.75f * k);
        return add(out, pl.highlight, hl * 0.22f * k);
    }
};

class AuroraRenderer : public ThemeRenderer {
public:
    Rgb field(const FrameCtx &c, float nx, float ny) override {
        const Palette &pl = c.pal;
        const float spread = 1 + c.hum / 100 * 0.4f;
        const float dx = nx - kCx0;
        const float x = kCx0 + dx * (1 - c.conv * 0.15f);
        float v = 0, colT = 0;
        for (int i = 0; i < 2; ++i) {
            const float center = 0.66f + 0.12f * sinf(x * 0.75f + c.t * 0.1f + i * 2.1f) +
                                 0.14f * (noise3(x * 0.45f, i * 7.0f, c.t * 0.04f) - 0.5f) - i * 0.1f;
            const float d = ny - center;
            const float inten = d < 0 ? expf(-(d * d) / (0.12f * spread)) : expf(-(d * d) / 0.004f);
            const float streak = 0.45f + 0.55f * noise3(x * 6.5f + i * 3, float(i), c.t * 0.07f);
            const float fold = 0.55f + 0.45f * sinf(x * 2.1f + c.t * 0.16f + i * 1.7f + c.ripple * sinf(c.t * 2 + x * 3) * 0.6f);
            const float w = inten * streak * fold * (i ? 0.6f : 1.0f);
            v += w;
            colT += w * smoothstepf(0, -0.45f, d);
        }
        const float ct = v > 0 ? colT / v : 0;
        float k = v * (0.8f + 0.35f * c.energy) * convEnv(c.conv, dx, 0.4f, 0.9f, 2.5f);
        k = k < 0 ? 0 : (k > 1.3f ? 1.3f : k);
        const Rgb col = mix(pl.primary, pl.secondary, ct);
        const Rgb sky = mix(pl.base, Rgb{pl.base.r + 6, pl.base.g + 10, pl.base.b + 16}, ny);
        const Rgb out = mix(sky, mix(col, sky, 0.35f), clamp01(k * 0.85f));
        return add(out, pl.highlight, smoothstepf(0.9f, 1.3f, k) * 0.25f);
    }
    void row(const FrameCtx &c, int y, float *acc) override { raster::stars(acc, y, c.t, 0.35f, c.pal.highlight); }
};

class NebulaRenderer : public ThemeRenderer {
public:
    Rgb field(const FrameCtx &c, float nx, float ny) override {
        const Palette &pl = c.pal;
        const float freq = 1 - c.hum / 100 * 0.3f;
        const float dx = nx - kCx0, dy = ny - 0.5f, zoom = 1 - c.conv * 0.2f;
        const float x = (kCx0 + dx * zoom) * freq, y = (0.5f + dy * zoom) * freq;
        const float v1 = fbm(x * 0.9f + c.t * 0.015f, y * 1.8f, c.t * 0.025f);
        const float v2 = fbm(x * 1.6f + 9, y * 2.6f + 3, c.t * 0.035f + c.ripple * 0.3f * sinf(c.t * 1.5f));
        const float dust = fbm(x * 3.5f + 4, y * 4, 7 + c.t * 0.01f);
        const float n1 = smoothstepf(0.4f, 0.82f, v1), n2 = smoothstepf(0.5f, 0.86f, v2);
        const float lane = 0.45f + 0.55f * smoothstepf(0.32f, 0.62f, dust);
        const float k = lane * convEnv(c.conv, dx, 0.4f, 0.9f, 2.0f) * (0.85f + 0.3f * c.energy);
        const float a = n1 * 0.5f, b = n2 * n1 * 0.45f, h = (n1 * n2) * (n1 * n2) * 0.35f;
        return {pl.base.r + (pl.primary.r * a + pl.secondary.r * b + pl.highlight.r * h) * k,
                pl.base.g + (pl.primary.g * a + pl.secondary.g * b + pl.highlight.g * h) * k,
                pl.base.b + (pl.primary.b * a + pl.secondary.b * b + pl.highlight.b * h) * k};
    }
    void row(const FrameCtx &c, int y, float *acc) override { raster::stars(acc, y, c.t, 0.7f, c.pal.highlight); }
};

class ParticleRenderer : public ThemeRenderer {
public:
    ParticleRenderer() {
        for (int i = 0; i < kN + kExtra; ++i) {
            P &p = m_p[i];
            p.x = hash3(i, 11, 3) * W;
            p.y = hash3(i, 12, 3) * H;
            p.layer = i % 3;
            p.ph = hash3(i, 13, 3) * 6.28f;
            p.size = 0.6f + hash3(i, 14, 3) * 1.2f;
            p.ci = hash3(i, 15, 3);
        }
    }
    Rgb field(const FrameCtx &c, float nx, float ny) override {
        // 底色 + 中心椭圆光晕（水平半径 W*0.45，垂直为其 0.3 倍）
        const float dx = (nx / kAspect - 0.5f) * W / (W * 0.45f);
        const float dy = (ny - 0.5f) * H / (W * 0.45f * 0.3f);
        const float d = sqrtf(dx * dx + dy * dy);
        const float a = (0.10f + c.conv * 0.05f) * (d < 1 ? 1 - d : 0);
        return mix(c.pal.base, c.pal.primary, a < 0 ? 0 : a);
    }
    void update(const FrameCtx &c) override {
        const float dt = c.dt > 0.3f ? 0.3f : c.dt;
        m_count = kN + static_cast<int>(kExtra * c.energy + 0.5f);
        const Rgb cols[3] = {c.pal.primary, c.pal.secondary, c.pal.highlight};
        for (int i = 0; i < m_count; ++i) {
            P &p = m_p[i];
            const float ang = noise3(p.x * 0.005f, p.y * 0.012f, c.t * 0.05f + p.layer) * 12.566f;
            const float spd = (6 + p.layer * 7) * (1 + c.ripple * 0.6f);
            p.x += cosf(ang) * spd * dt;
            p.y += sinf(ang) * spd * dt * 0.5f;
            const float dx = W / 2 - p.x, dy = H / 2 - p.y, dl = sqrtf(dx * dx + dy * dy) + 1;
            const float pull = c.conv * (18 + p.layer * 10) * dt;
            p.x += dx / dl * pull;
            p.y += dy / dl * pull * 0.6f;
            if (p.x < -10) p.x += W + 20;
            if (p.x > W + 10) p.x -= W + 20;
            if (p.y < -10) p.y += H + 20;
            if (p.y > H + 10) p.y -= H + 20;
            const float tw = 0.55f + 0.45f * sinf(c.t * (1.1f + p.layer * 0.4f) + p.ph);
            const float edge = smoothstepf(0, 70, p.x) * smoothstepf(0, 70, W - p.x);
            const float r = p.size * (2.2f + p.layer * 2.4f) * (1 + c.energy * 0.25f);
            p.R = r * 4;
            p.alpha = (0.22f + p.layer * 0.22f) * tw * edge;
            p.col = cols[p.ci < 0.62f ? 0 : (p.ci < 0.86f ? 1 : 2)];
        }
    }
    void row(const FrameCtx &, int y, float *acc) override {
        for (int i = 0; i < m_count; ++i) {
            const P &p = m_p[i];
            raster::glow(acc, y, p.x, p.y, p.R, p.col, p.alpha);
        }
    }

private:
    static constexpr int kN = 150, kExtra = 90;
    struct P {
        float x, y, ph, size, ci, R, alpha;
        int layer;
        Rgb col;
    };
    P m_p[kN + kExtra];
    int m_count = kN;
};

class WaveRenderer : public ThemeRenderer {
public:
    WaveRenderer() {
        m_y = static_cast<float *>(heap_caps_malloc(sizeof(float) * kLayers * kCanvasW, MALLOC_CAP_SPIRAM));
        if (!m_y) m_y = static_cast<float *>(malloc(sizeof(float) * kLayers * kCanvasW));
    }
    ~WaveRenderer() override { free(m_y); }
    bool hasField() const override { return false; }

    void update(const FrameCtx &c) override {
        m_soft = 1 + c.hum / 100 * 0.5f;
        for (int i = 0; i < kLayers; ++i) {
            const float baseY = H * 0.42f + i * 13;
            const float A = (9 + i * 3) * (1 + c.energy * 0.35f);
            const float k1 = 0.006f + i * 0.0013f, k2 = 0.013f - i * 0.0009f;
            m_top[i] = baseY - A;
            m_col[i] = mix(c.pal.primary, c.pal.secondary, i / float(kLayers - 1));
            m_line[i] = mix(m_col[i], c.pal.highlight, 0.25f);
            m_lineA[i] = 0.55f - i * 0.06f;
            float *ys = m_y + i * kCanvasW;
            for (int x = 0; x < kCanvasW; ++x) {
                const float fx = x + 0.5f;
                const float gx = expf(-((fx - W / 2) / 260) * ((fx - W / 2) / 260));
                const float env = c.conv >= 0 ? lerpf(1, 0.5f + gx, c.conv) : lerpf(1, 0.7f, -c.conv);
                ys[x] = baseY +
                        A * env * (sinf(fx * k1 + c.t * (0.22f + i * 0.03f) + i * 1.3f) * 0.62f +
                                   sinf(fx * k2 - c.t * (0.17f + i * 0.02f) + i * 2.1f) * 0.38f) +
                        c.ripple * 3 * sinf(fx * 0.045f - c.t * 3 + i);
            }
        }
    }

    void baseRow(const FrameCtx &c, int y, float *acc) override {
        const Rgb bg = mix(c.pal.base, mix(c.pal.base, c.pal.secondary, 0.08f), (y + 0.5f) / H);
        for (int x = 0; x < kCanvasW; ++x) {
            acc[x * 3] = bg.r;
            acc[x * 3 + 1] = bg.g;
            acc[x * 3 + 2] = bg.b;
        }
    }

    void row(const FrameCtx &, int y, float *acc) override {
        const float fy = y + 0.5f;
        for (int i = 0; i < kLayers; ++i) {
            // 填充：曲线下方，从曲线顶部 0.16 线性渐变到底部 0
            const float fa = 0.16f / m_soft * clamp01(1 - (fy - m_top[i]) / (H - m_top[i]));
            const Rgb fill{m_col[i].r * fa, m_col[i].g * fa, m_col[i].b * fa};
            const float *ys = m_y + i * kCanvasW;
            const Rgb &lc = m_line[i];
            const float la = m_lineA[i];
            float *p = acc;
            for (int x = 0; x < kCanvasW; ++x, p += 3) {
                const float yc = ys[x];
                if (fy >= yc) {
                    p[0] += fill.r;
                    p[1] += fill.g;
                    p[2] += fill.b;
                }
                const float d = fabsf(fy - yc);
                if (d < 2.5f) {
                    // 线宽 1.2px，按斜率修正垂直距离
                    const float slope = (ys[x < kCanvasW - 1 ? x + 1 : x] - ys[x > 0 ? x - 1 : x]) * 0.5f;
                    const float cov = clamp01(0.6f + 0.5f - d / sqrtf(1 + slope * slope));
                    if (cov > 0) {
                        p[0] += lc.r * la * cov;
                        p[1] += lc.g * la * cov;
                        p[2] += lc.b * la * cov;
                    }
                }
            }
        }
    }

private:
    static constexpr int kLayers = 5;
    float *m_y = nullptr;
    float m_top[kLayers];
    Rgb m_col[kLayers], m_line[kLayers];
    float m_lineA[kLayers];
    float m_soft = 1;
};

class BlossomRenderer : public ThemeRenderer {
public:
    BlossomRenderer() {
        for (int i = 0; i < kN + kExtra; ++i) {
            Pt &p = m_p[i];
            p.x = hash3(i, 21, 5) * W;
            p.y = hash3(i, 22, 5) * H;
            p.layer = i % 3;
            p.ph = hash3(i, 23, 5) * 6.28f;
            p.rot = hash3(i, 24, 5) * 6.28f;
            p.spin = (hash3(i, 25, 5) - 0.5f) * 1.6f;
            p.flip = 0.6f + hash3(i, 26, 5) * 1.2f;
            p.size = 0.75f + hash3(i, 27, 5) * 0.5f;
            p.ci = hash3(i, 28, 5);
        }
    }

    Rgb field(const FrameCtx &c, float nx, float ny) override {
        const Palette &pl = c.pal;
        const float soft = 1 - c.hum / 100 * 0.25f;
        const float dx = nx - kCx0, zoom = 1 - c.conv * 0.15f;
        const float x = kCx0 + dx * zoom;
        const float v = fbm(x * 0.7f + c.t * 0.02f, ny * 1.3f, c.t * 0.03f);
        const float b = fbm(x * 1.2f + 7, ny * 1.8f + 2, c.t * 0.04f);
        const float kk = convEnv(c.conv, dx, 0.45f, 0.85f, 2.2f) * soft * (0.85f + 0.25f * c.energy);
        const float g = (ny - 0.62f) / 0.5f;
        const float glow = expf(-g * g) * 0.3f;
        const float a = clamp01(smoothstepf(0.3f, 0.76f, v) + glow) * kk;
        Rgb out = mix(pl.base, m_deep, a);
        out = mix(out, m_deep2, smoothstepf(0.48f, 0.8f, b) * 0.55f * kk);
        return mix(out, pl.primary, smoothstepf(0.62f, 0.9f, v) * 0.32f * kk);
    }

    void update(const FrameCtx &c) override {
        const Palette &pl = c.pal;
        // 由主色推出饱和的深玫瑰色作为暗部过渡，避免浅粉与黑色直接混合发灰
        float h, s, l;
        rgbToHsl(pl.primary, h, s, l);
        m_deep = hslToRgb(h, 0.52f, 0.32f);
        rgbToHsl(pl.secondary, h, s, l);
        m_deep2 = hslToRgb(h, 0.5f, 0.34f);

        // 柔焦光斑
        for (int i = 0; i < 7; ++i) {
            float bx = fmodf(hash3(i, 31, 1) * W + c.t * (4 + i), W + 80) - 40;
            if (bx < -40) bx += W + 80;
            m_bokeh[i].x = bx;
            m_bokeh[i].y = H * (0.2f + 0.6f * hash3(i, 32, 1)) + sinf(c.t * 0.4f + i) * 6;
            m_bokeh[i].r = 18 + hash3(i, 33, 1) * 22;
            m_bokeh[i].a = 0.07f + 0.05f * sinf(c.t * 0.7f + i * 2);
        }

        // 花瓣：三层视差，随风斜向飘落
        const float dt = c.dt > 0.3f ? 0.3f : c.dt;
        m_count = kN + static_cast<int>(kExtra * c.energy + 0.5f);
        const Rgb c1a = pl.highlight, c2a = pl.primary;
        const Rgb c1b = mix(pl.highlight, pl.secondary, 0.4f), c2b = pl.secondary;
        for (int i = 0; i < m_count; ++i) {
            Pt &p = m_p[i];
            const float lf = 0.55f + p.layer * 0.35f;
            const float wind = (10 + 6 * sinf(c.t * 0.3f + p.ph)) * (1 + c.ripple * 1.6f);
            p.x += wind * lf * dt + sinf(c.t * 0.9f + p.ph) * 0.25f;
            p.y += (5 + p.layer * 4) * lf * dt * (1 + c.energy * 0.4f);
            const float dx = W / 2 - p.x, dy = H / 2 - p.y, dl = sqrtf(dx * dx + dy * dy) + 1;
            const float pull = c.conv * (16 + p.layer * 10) * dt;
            p.x += dx / dl * pull;
            p.y += dy / dl * pull * 0.6f;
            p.rot += p.spin * dt * (1 + c.energy);
            if (p.x > W + 14) p.x -= W + 28;
            if (p.x < -14) p.x += W + 28;
            if (p.y > H + 14) {
                p.y -= H + 28;
                p.x = hash3(i, static_cast<int>(c.t), 9) * W;
            }
            if (p.y < -14) p.y += H + 28;

            const float sz = (3.2f + p.layer * 2.6f) * p.size;
            const float fl = cosf(c.t * p.flip + p.ph);
            const float flipK = (fl < 0 ? -1.0f : 1.0f) * fmaxf(0.22f, fabsf(fl));
            raster::Petal &d = m_draw[i];
            d.cx = p.x;
            d.cy = p.y;
            d.cosr = cosf(p.rot);
            d.sinr = sinf(p.rot);
            d.sx = sz * flipK;
            d.sy = sz;
            d.R = sz * 1.15f;
            d.alpha = (0.38f + p.layer * 0.22f) * smoothstepf(0, 60, p.x) * smoothstepf(0, 60, W - p.x);
            d.c1 = p.ci < 0.7f ? c1a : c1b;
            d.c2 = p.ci < 0.7f ? c2a : c2b;
        }
    }

    void row(const FrameCtx &c, int y, float *acc) override {
        for (const Bokeh &b : m_bokeh) raster::glow(acc, y, b.x, b.y, b.r, c.pal.primary, b.a);
        for (int i = 0; i < m_count; ++i) raster::petal(acc, y, m_draw[i]);
    }

private:
    static constexpr int kN = 42, kExtra = 22;
    struct Pt {
        float x, y, ph, rot, spin, flip, size, ci;
        int layer;
    };
    struct Bokeh {
        float x, y, r, a;
    };
    Pt m_p[kN + kExtra];
    raster::Petal m_draw[kN + kExtra];
    Bokeh m_bokeh[7];
    int m_count = kN;
    Rgb m_deep, m_deep2;
};

// 水墨：灰宣纸底上三层远近山峦（远淡近浓、山脚留白），山间流雾，偶有墨滴晕开。墨色按纸色比例取，保证层次
class InkRenderer : public ThemeRenderer {
public:
    InkRenderer() {
        for (Drop &d : m_drops) d.age = d.life = 1;
    }

    Rgb field(const FrameCtx &c, float nx, float ny) override {
        const Palette &pl = c.pal;
        const float x = kCx0 + (nx - kCx0) * (1 - c.conv * 0.12f);
        // 纸色：上暗下亮，近地平线略泛白
        Rgb out = mix(Rgb{pl.base.r * 0.9f, pl.base.g * 0.9f, pl.base.b * 0.9f}, add(pl.base, pl.secondary, 0.06f), ny);
        const float tex = 0.8f + 0.2f * noise3(x * 5.0f, ny * 9.0f, 3.0f);   // 墨色深浅不匀
        const Rgb mist = {pl.secondary.r * 1.25f, pl.secondary.g * 1.25f, pl.secondary.b * 1.25f};
        for (int i = 0; i < 3; ++i) {
            const Rgb ink{pl.base.r * kInkK[i], pl.base.g * kInkK[i], pl.base.b * kInkK[i]};
            const float sx = x * kFreq[i] + c.t * kDrift[i] + i * 11.0f;
            const float peak = 1 - fabsf(2 * noise3(sx, i * 5.3f, 0.5f) - 1);   // 脊状噪声，山峰更尖
            const float h = 0.65f * peak + 0.35f * noise3(sx * 2.7f, i * 5.3f + 2, 1.5f);
            const float ridge = kLine[i] - kAmp[i] * h;
            const float in = smoothstepf(ridge - 0.025f, ridge + 0.02f, ny);
            if (in > 0) {
                const float fade = 1 - 0.85f * smoothstepf(ridge + 0.06f, ridge + 0.34f, ny);   // 山脚留白
                const float edge = in * (1 - smoothstepf(ridge + 0.02f, ridge + 0.08f, ny));     // 山脊积墨
                out = mix(out, ink, clamp01(in * fade * tex + edge * 0.35f));
            }
            if (i == 1) {
                // 流雾压在中景山脚、近景山之后；湿度越高雾越浓
                const float m = fbm(x * 0.7f - c.t * 0.03f, ny * 2.6f, c.t * 0.012f);
                const float band = expf(-((ny - 0.78f) * (ny - 0.78f)) / 0.03f);
                const float k = smoothstepf(0.4f, 0.75f, m) * band * (0.45f + c.hum / 100 * 0.55f);
                out = mix(out, mist, k * 0.45f);
            }
        }
        return out;
    }

    void update(const FrameCtx &c) override {
        const float dt = c.dt > 0.3f ? 0.3f : c.dt;
        // 静止时约 4 秒一滴，有人走动时更频繁
        m_spawn -= dt * (0.25f + c.energy * 0.9f + c.ripple * 1.5f);
        if (m_spawn <= 0) {
            m_spawn += 1;
            Drop &d = m_drops[m_next++ % kDrops];
            const int s = m_seed++;
            d.x = 70 + hash3(s, 41, 2) * (W - 140);
            d.y = 12 + hash3(s, 42, 2) * H * 0.45f;
            d.rmax = 14 + hash3(s, 43, 2) * 20;
            d.age = 0;
            d.life = 7 + hash3(s, 44, 2) * 4;
            d.a = 0.35f + hash3(s, 45, 2) * 0.25f;
            d.seed = static_cast<float>(s % 97);
        }
        for (Drop &d : m_drops) {
            if (d.age >= d.life) continue;
            d.age += dt;
            const float k = clamp01(d.age / d.life);
            d.r = d.rmax * (1 - expf(-d.age * 0.9f));   // 先快后慢地晕开
            d.alpha = d.a * (1 - k) * (1 - k);
        }
    }

    void row(const FrameCtx &c, int y, float *acc) override {
        const float fy = y + 0.5f;
        const Rgb ink{c.pal.base.r * kInkK[2], c.pal.base.g * kInkK[2], c.pal.base.b * kInkK[2]};
        for (const Drop &d : m_drops) {
            if (d.age >= d.life || d.alpha < 0.01f || d.r < 1) continue;
            const float R = d.r * 1.1f, dy = fy - d.y;
            if (fabsf(dy) >= R) continue;
            int x0 = static_cast<int>(d.x - R), x1 = static_cast<int>(d.x + R) + 1;
            if (x0 < 0) x0 = 0;
            if (x1 > kCanvasW - 1) x1 = kCanvasW - 1;
            const float invR = 1.0f / d.r;
            for (int x = x0; x <= x1; ++x) {
                const float dx = x + 0.5f - d.x;
                // 边缘用噪声扰动，模拟墨在纸纤维里不规则地渗开
                const float dd = sqrtf(dx * dx + dy * dy) * invR * (1 + 0.24f * (noise3(x * 0.12f, y * 0.12f, d.seed) - 0.5f));
                if (dd >= 1.05f) continue;
                const float a = d.alpha * smoothstepf(1.05f, 0.85f, dd) * (0.5f + 0.5f * smoothstepf(0.4f, 0.92f, dd));
                blend(acc + x * 3, ink, a);
            }
        }
    }

private:
    static constexpr int kDrops = 5;
    // 远、中、近三层山：频率、漂移速度、山脚基线、起伏幅度、墨色（纸色的比例）
    static constexpr float kFreq[3] = {0.9f, 1.4f, 2.1f};
    static constexpr float kDrift[3] = {0.004f, 0.009f, 0.016f};
    static constexpr float kLine[3] = {0.62f, 0.78f, 0.97f};
    static constexpr float kAmp[3] = {0.4f, 0.38f, 0.34f};
    static constexpr float kInkK[3] = {0.72f, 0.45f, 0.12f};
    struct Drop {
        float x = 0, y = 0, r = 0, rmax = 0, age = 0, life = 0, a = 0, alpha = 0, seed = 0;
    };
    Drop m_drops[kDrops];
    float m_spawn = 0.3f;
    int m_next = 0, m_seed = 1;
};
constexpr float InkRenderer::kFreq[3];
constexpr float InkRenderer::kDrift[3];
constexpr float InkRenderer::kLine[3];
constexpr float InkRenderer::kAmp[3];
constexpr float InkRenderer::kInkK[3];

// 复古示波器：荧光网格 + 两路扫描波形。电子束扫过才刷新该列，未扫到的部分保留上一轮余辉并逐渐衰减；
// 叠加扫描线、上下暗角与缓慢滚动的亮带。CH1 振幅随人体活动增大，CH2 振幅随湿度增大
class CrtRenderer : public ThemeRenderer {
public:
    CrtRenderer() {
        m_buf = static_cast<float *>(heap_caps_malloc(sizeof(float) * kCanvasW * kArrays, MALLOC_CAP_SPIRAM));
        if (!m_buf) m_buf = static_cast<float *>(malloc(sizeof(float) * kCanvasW * kArrays));
        if (!m_buf) return;
        m_y[0] = m_buf;
        m_y[1] = m_buf + kCanvasW;
        m_inv[0] = m_buf + kCanvasW * 2;
        m_inv[1] = m_buf + kCanvasW * 3;
        m_stamp = m_buf + kCanvasW * 4;
        m_b = m_buf + kCanvasW * 5;
        m_gridX = m_buf + kCanvasW * 6;
        for (int x = 0; x < kCanvasW; ++x) {
            m_y[0][x] = H * 0.42f;
            m_y[1][x] = H * 0.72f;
            m_inv[0][x] = m_inv[1][x] = 1;
            m_stamp[x] = -100;
            m_b[x] = 0;
            m_gridX[x] = lineCov(x + 0.5f, kGridX);
        }
    }
    ~CrtRenderer() override { free(m_buf); }
    bool hasField() const override { return false; }

    void update(const FrameCtx &c) override {
        if (!m_buf) return;
        const float span = W + kRetrace;
        const float beam = fmodf(c.t * kSweep, span);
        if (beam < m_beam) {
            sweep(c, m_beam, span);
            sweep(c, 0, beam);
        } else {
            sweep(c, m_beam, beam);
        }
        m_beam = beam;
        for (int ch = 0; ch < 2; ++ch) {
            const float *ys = m_y[ch];
            for (int x = 0; x < kCanvasW; ++x) {
                const float s = (ys[x < kCanvasW - 1 ? x + 1 : x] - ys[x > 0 ? x - 1 : x]) * 0.5f;
                m_inv[ch][x] = 1 / sqrtf(1 + s * s);
            }
        }
        for (int x = 0; x < kCanvasW; ++x) m_b[x] = expf(-(c.t - m_stamp[x]) / kPersist);
    }

    void baseRow(const FrameCtx &c, int y, float *acc) override {
        const Rgb &bg = c.pal.base, &g = c.pal.primary;
        const float fy = y + 0.5f;
        const float rowLine = lineCov(fy, kGridY);
        const float dAxis = fabsf(fy - H / 2);
        const bool onAxisRow = dAxis < 2.5f;   // 水平中轴刻度带
        for (int x = 0; x < kCanvasW; ++x) {
            const float fx = x + 0.5f;
            float v = fmaxf(rowLine, m_buf ? m_gridX[x] : 0) * 0.09f;
            if (dAxis < 1) v = fmaxf(v, 0.15f * (1 - dAxis));
            if (fabsf(fx - W / 2) < 1) v = fmaxf(v, 0.15f * (1 - fabsf(fx - W / 2)));
            if (onAxisRow && lineCov(fx, kGridX / 5) > 0.5f) v = fmaxf(v, 0.13f);
            if (fabsf(fx - W / 2) < 2.5f && lineCov(fy, kGridY / 5) > 0.5f) v = fmaxf(v, 0.13f);
            acc[x * 3] = bg.r + g.r * v;
            acc[x * 3 + 1] = bg.g + g.g * v;
            acc[x * 3 + 2] = bg.b + g.b * v;
        }
    }

    void row(const FrameCtx &c, int y, float *acc) override {
        const float fy = y + 0.5f;
        const Rgb &hl = c.pal.highlight;
        if (m_buf) {
            for (int ch = 0; ch < 2; ++ch) {
                const float *ys = m_y[ch], *inv = m_inv[ch];
                const float gain = ch ? 0.6f : 1.0f;
                const Rgb &col = ch ? c.pal.secondary : c.pal.primary;
                float *p = acc;
                for (int x = 0; x < kCanvasW; ++x, p += 3) {
                    const float b = m_b[x] * gain;
                    if (b < 0.01f) continue;
                    const float dn = fabsf(fy - ys[x]) * inv[x];   // 按斜率修正为法向距离
                    if (dn > 7) continue;
                    const float core = clamp01(1.3f - dn);
                    const float k = (core + 0.28f * expf(-dn * dn * 0.1f)) * b;
                    const float w = core * b * 0.35f;              // 线芯偏白
                    p[0] += col.r * k + hl.r * w;
                    p[1] += col.g * k + hl.g * w;
                    p[2] += col.b * k + hl.b * w;
                }
                // 电子束光点
                if (m_beam < W) {
                    const int bx = static_cast<int>(m_beam);
                    raster::glow(acc, y, m_beam, ys[bx < kCanvasW ? bx : kCanvasW - 1], 16, hl, 0.5f * gain);
                }
            }
        }
        // 扫描线、上下暗角、滚动亮带、轻微闪烁
        const float cy = (fy - H / 2) / (H / 2);
        const float band = fmodf(c.t * 11, H + 60) - 30;
        float k = ((y & 1) ? 0.8f : 1.0f) * (1 - 0.22f * cy * cy);
        k *= (1 + 0.07f * expf(-(fy - band) * (fy - band) / 60)) * (0.985f + 0.015f * sinf(c.t * 31));
        for (int i = 0; i < kCanvasW * 3; ++i) acc[i] *= k;
    }

private:
    static constexpr int kArrays = 7;
    static constexpr float kSweep = 300;     // 扫描速度 px/s
    static constexpr float kRetrace = 90;    // 回扫消隐（屏外）宽度
    static constexpr float kPersist = 1.6f;  // 余辉时间常数 s
    static constexpr float kGridX = W / 24, kGridY = H / 4;

    // 距最近网格线的抗锯齿覆盖率（1px 线宽）
    static float lineCov(float v, float step) {
        const float u = v / step;
        return clamp01(1 - fabsf(u - roundf(u)) * step);
    }
    static float sig1(float x, const FrameCtx &c) {
        const float A = 20 * (1 + c.energy * 0.8f);
        float v = 0.62f * sinf(x * 0.021f + c.t * 0.8f) + 0.38f * sinf(x * 0.057f - c.t * 1.3f);
        v += c.ripple * 0.5f * sinf(x * 0.31f + c.t * 7);   // 有人走动时叠加高频抖动
        return H * 0.42f + A * v;
    }
    static float sig2(float x, const FrameCtx &c) {
        const float A = 6 + c.hum / 100 * 12;
        return H * 0.72f + A * sinf(x * 0.013f + c.t * 0.45f) * (0.8f + 0.2f * sinf(c.t * 0.3f + x * 0.004f));
    }
    void sweep(const FrameCtx &c, float from, float to) {
        int x0 = static_cast<int>(ceilf(from)), x1 = static_cast<int>(ceilf(to));
        if (x1 > kCanvasW) x1 = kCanvasW;
        for (int x = x0 < 0 ? 0 : x0; x < x1; ++x) {
            m_y[0][x] = sig1(x + 0.5f, c);
            m_y[1][x] = sig2(x + 0.5f, c);
            m_stamp[x] = c.t;
        }
    }

    float *m_buf = nullptr;
    float *m_y[2] = {nullptr, nullptr}, *m_inv[2] = {nullptr, nullptr};
    float *m_stamp = nullptr, *m_b = nullptr, *m_gridX = nullptr;
    float m_beam = 0;
};

// 5×7 点阵字形（片假名与数字），每行低 5 位，最高位在左
constexpr uint8_t kGlyphs[][7] = {
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E},  // 0
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},  // 1
    {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},  // 3
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},  // 5
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},  // 9
    {0x1F, 0x01, 0x0A, 0x0C, 0x08, 0x08, 0x10},  // ア
    {0x01, 0x02, 0x04, 0x0C, 0x14, 0x04, 0x04},  // イ
    {0x04, 0x1F, 0x11, 0x01, 0x02, 0x04, 0x08},  // ウ
    {0x00, 0x1F, 0x04, 0x04, 0x04, 0x04, 0x1F},  // エ
    {0x08, 0x1F, 0x09, 0x09, 0x11, 0x12, 0x04},  // カ
    {0x04, 0x1F, 0x04, 0x1F, 0x04, 0x04, 0x04},  // キ
    {0x08, 0x0F, 0x11, 0x01, 0x02, 0x04, 0x18},  // ク
    {0x00, 0x1F, 0x01, 0x01, 0x01, 0x1F, 0x00},  // コ
    {0x0A, 0x1F, 0x0A, 0x0A, 0x02, 0x04, 0x08},  // サ
    {0x18, 0x00, 0x19, 0x01, 0x02, 0x04, 0x18},  // シ
    {0x15, 0x15, 0x01, 0x01, 0x02, 0x04, 0x18},  // ツ
    {0x00, 0x0A, 0x0A, 0x11, 0x11, 0x11, 0x00},  // ハ
    {0x10, 0x10, 0x13, 0x1C, 0x10, 0x10, 0x0F},  // ヒ
    {0x1C, 0x03, 0x00, 0x1C, 0x03, 0x00, 0x1E},  // ミ
};
constexpr int kGlyphN = sizeof(kGlyphs) / sizeof(kGlyphs[0]);

// 数字雨：逐列下落的字符流，头部发白并带光晕，尾部渐隐，字符随机闪变。
// 人体活动越强下落越快、空闲列越少；湿度越高拖尾越长
class MatrixRenderer : public ThemeRenderer {
public:
    MatrixRenderer() {
        for (int i = 0; i < kCols; ++i) respawn(i, true, 0.15f);
    }
    bool hasField() const override { return false; }

    void baseRow(const FrameCtx &c, int, float *acc) override {
        for (int x = 0; x < kCanvasW; ++x) {
            acc[x * 3] = c.pal.base.r;
            acc[x * 3 + 1] = c.pal.base.g;
            acc[x * 3 + 2] = c.pal.base.b;
        }
    }

    void update(const FrameCtx &c) override {
        const float dt = c.dt > 0.3f ? 0.3f : c.dt;
        const float spdK = (1 + c.energy * 0.7f) * (1 + c.ripple * 0.8f);
        m_lenK = 0.8f + c.hum / 100 * 0.5f;
        m_t = c.t;
        for (int i = 0; i < kCols; ++i) {
            Col &k = m_c[i];
            k.head += k.speed * spdK * dt;
            if (k.head - k.len * m_lenK > kRows) respawn(i, false, c.energy);
        }
    }

    void row(const FrameCtx &c, int y, float *acc) override {
        const int r = y / kCellH, py = y % kCellH - 1;   // 字形占格内第 1~7 行
        for (int i = 0; i < kCols; ++i) {
            const Col &k = m_c[i];
            if (k.head < 0) continue;
            const int headRow = static_cast<int>(k.head);
            if (headRow <= kRows) {
                raster::glow(acc, y, i * kCellW + kCellW * 0.5f, headRow * kCellH + kCellH * 0.5f, 13, c.pal.primary, 0.22f * k.bright);
            }
            if (py < 0 || py >= 7) continue;
            const int dist = headRow - r;
            const float len = k.len * m_lenK;
            if (dist < 0 || dist > len) continue;
            const bool head = dist == 0;
            const float f = 1 - dist / (len + 1);
            const float inten = head ? 1.0f : f * f;
            const float rate = head ? 9.0f : 0.6f + hash3(i, r, 62) * 1.4f;
            const int step = static_cast<int>(m_t * rate + hash3(i, r, 61) * 10);
            const uint8_t bits = kGlyphs[static_cast<int>(hash3(i, r, step) * kGlyphN) % kGlyphN][py];
            if (!bits) continue;
            const Rgb col = head ? c.pal.highlight : mix(c.pal.secondary, c.pal.primary, inten);
            const float a = inten * k.bright;
            float *p = acc + (i * kCellW + 1) * 3;
            for (int bx = 0; bx < 5; ++bx, p += 3) {
                if (!(bits & (0x10 >> bx))) continue;
                p[0] += col.r * a;
                p[1] += col.g * a;
                p[2] += col.b * a;
            }
        }
    }

private:
    static constexpr int kCellW = 8, kCellH = 10;
    static constexpr int kCols = kCanvasW / kCellW;                    // 107
    static constexpr int kRows = (kCanvasH + kCellH - 1) / kCellH;     // 15
    struct Col {
        float head, speed, len, bright;
    };
    void respawn(int i, bool initial, float energy) {
        Col &k = m_c[i];
        const int s = m_seed++;
        k.speed = 5 + hash3(s, 51, 4) * 9;   // 格/秒
        k.len = 5 + hash3(s, 52, 4) * 11;
        k.bright = 0.45f + hash3(s, 53, 4) * 0.55f;
        // 头部在屏幕上方随机等待后出现；人越活跃，等待越短
        k.head = initial ? hash3(s, 55, 4) * (kRows + 16) - 8 : -hash3(s, 54, 4) * kRows * (2.2f - energy * 1.4f);
    }
    Col m_c[kCols];
    float m_lenK = 1, m_t = 0;
    int m_seed = 1;
};
static_assert(kCanvasW % 8 == 0, "matrix columns must tile the canvas");

}  // namespace

ThemeRenderer *createThemeRenderer(ThemeId id) {
    switch (id) {
        case ThemeId::Aurora: return new AuroraRenderer();
        case ThemeId::Particle: return new ParticleRenderer();
        case ThemeId::Wave: return new WaveRenderer();
        case ThemeId::Nebula: return new NebulaRenderer();
        case ThemeId::Blossom: return new BlossomRenderer();
        case ThemeId::Ink: return new InkRenderer();
        case ThemeId::Crt: return new CrtRenderer();
        case ThemeId::Matrix: return new MatrixRenderer();
        default: return new FluidRenderer();
    }
}

// ============================== 色彩工具 ==============================

void rgbToHsl(const Rgb &c, float &h, float &s, float &l) {
    const float r = c.r / 255, g = c.g / 255, b = c.b / 255;
    const float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b));
    h = 0;
    s = 0;
    l = (mx + mn) / 2;
    if (mx != mn) {
        const float d = mx - mn;
        s = l > 0.5f ? d / (2 - mx - mn) : d / (mx + mn);
        if (mx == r) h = (g - b) / d + (g < b ? 6 : 0);
        else if (mx == g) h = (b - r) / d + 2;
        else h = (r - g) / d + 4;
        h *= 60;
    }
}

Rgb hslToRgb(float h, float s, float l) {
    h = fmodf(fmodf(h, 360) + 360, 360) / 360;
    if (s == 0) return {l * 255, l * 255, l * 255};
    const float q = l < 0.5f ? l * (1 + s) : l + s - l * s, p = 2 * l - q;
    auto f = [&](float t) {
        t = fmodf(t + 1, 1);
        if (t < 1.0f / 6) return p + (q - p) * 6 * t;
        if (t < 0.5f) return q;
        if (t < 2.0f / 3) return p + (q - p) * (2.0f / 3 - t) * 6;
        return p;
    };
    return {f(h + 1.0f / 3) * 255, f(h) * 255, f(h - 1.0f / 3) * 255};
}

Rgb shiftHue(const Rgb &c, float deg) {
    if (deg == 0) return c;
    float h, s, l;
    rgbToHsl(c, h, s, l);
    const float target = deg > 0 ? 30 : 210;
    const float d = fmodf(target - h + 540, 360) - 180;
    const float step = fminf(fabsf(deg), fabsf(d)) * (d < 0 ? -1 : 1);
    return hslToRgb(h + step, s, l);
}

Palette makePalette(ThemeId theme, float hueShiftDeg) {
    const auto idx = static_cast<size_t>(theme) < static_cast<size_t>(ThemeId::Count) ? static_cast<size_t>(theme) : 0;
    const ThemeColors &t = kThemeColors[idx];
    Palette p;
    p.base = rgbHex(t.base);
    p.primary = shiftHue(rgbHex(t.primary), hueShiftDeg);
    p.secondary = shiftHue(rgbHex(t.secondary), hueShiftDeg);
    p.highlight = shiftHue(rgbHex(t.highlight), hueShiftDeg);
    return p;
}

}  // namespace af
