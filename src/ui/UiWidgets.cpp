/**
 * @file UiWidgets.cpp
 * @brief UI 基础部件实现
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "ui/UiWidgets.h"
#include <math.h>
#include <string.h>
#include "ui/Fonts.h"
#include "ui/I18n.h"
#include "ui/Layout.h"

namespace af {

namespace {
constexpr int kBoxW = 320;   // 居中 / 右对齐文字的布局盒宽度
constexpr int kIconSize = 30;

lv_opa_t toOpa(float f) { return static_cast<lv_opa_t>(f <= 0 ? 0 : (f >= 1 ? 255 : f * 255 + 0.5f)); }

}  // namespace

// ============================== TextItem ==============================

const lv_font_t *TextItem::font() const {
    switch (m_role) {
        case TextRole::Hero: return &af_hero_96;
        case TextRole::Display: return &af_display_44;
        case TextRole::Body: return &af_body_20;
        case TextRole::Small: return &af_small_16;
        case TextRole::Axis: return &af_label_13;
        case TextRole::Label:
        default: return I18n::zh() ? &af_label_14 : &af_label_13;
    }
}

int TextItem::letterSpace() const {
    const bool zh = I18n::zh();
    if (zh && m_lsZh >= 0) return m_lsZh;
    if (!zh && m_lsEn >= 0) return m_lsEn;
    // 英文标签字距加宽约 12%，中文不加宽（最多 1px）
    if (m_role == TextRole::Label) return zh ? 1 : 2;
    return 0;
}

void TextItem::create(lv_obj_t *parent, TextRole role, int x, int baseline, float opa, TextAlign align, bool fade) {
    m_role = role;
    m_x = x;
    m_base = baseline;
    m_opa = opa;
    m_align = align;
    m_fade = fade;
    for (int i = 0; i < (fade ? 2 : 1); ++i) {
        lv_obj_t *l = lv_label_create(parent);
        lv_label_set_text(l, "");
        lv_obj_set_style_text_color(l, lv_color_hex(layout::kTextColor), 0);
        lv_obj_set_style_text_opa(l, i == 0 ? toOpa(opa) : 0, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
        lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
        m_lbl[i] = l;
        place(l);
    }
}

void TextItem::place(lv_obj_t *lbl) {
    const lv_font_t *f = font();
    lv_obj_set_style_text_font(lbl, f, 0);
    lv_obj_set_style_text_letter_space(lbl, letterSpace(), 0);
    const int top = m_base - (f->line_height - f->base_line);
    if (m_align == TextAlign::Left) {
        lv_obj_set_width(lbl, LV_SIZE_CONTENT);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(lbl, m_x, top);
    } else {
        lv_obj_set_width(lbl, kBoxW);
        lv_obj_set_style_text_align(lbl, m_align == TextAlign::Center ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(lbl, m_align == TextAlign::Center ? m_x - kBoxW / 2 : m_x - kBoxW, top);
    }
}

void TextItem::opaAnim(void *obj, int32_t v) {
    lv_obj_set_style_text_opa(static_cast<lv_obj_t *>(obj), static_cast<lv_opa_t>(v), 0);
}

void TextItem::setText(const char *text) {
    if (!text) text = "";
    if (strcmp(text, m_text) == 0) return;
    const bool hadText = m_text[0] != '\0';
    strlcpy(m_text, text, sizeof(m_text));
    if (!m_fade || !hadText || !m_visible) {
        lv_label_set_text(m_lbl[m_active], m_text);
        if (m_fade) {
            lv_anim_delete(m_lbl[0], opaAnim);
            lv_anim_delete(m_lbl[1], opaAnim);
            lv_obj_set_style_text_opa(m_lbl[m_active], toOpa(m_opa), 0);
            lv_obj_set_style_text_opa(m_lbl[1 - m_active], 0, 0);
        }
        return;
    }
    // 新旧文字 300ms 交叉淡化
    lv_obj_t *oldL = m_lbl[m_active];
    m_active = 1 - m_active;
    lv_obj_t *newL = m_lbl[m_active];
    lv_label_set_text(newL, m_text);
    const int32_t full = toOpa(m_opa);
    lv_anim_delete(oldL, opaAnim);
    lv_anim_delete(newL, opaAnim);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_exec_cb(&a, opaAnim);
    lv_anim_set_duration(&a, kValueFadeMs);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_var(&a, oldL);
    lv_anim_set_values(&a, lv_obj_get_style_text_opa(oldL, 0), 0);
    lv_anim_start(&a);
    lv_anim_set_var(&a, newL);
    lv_anim_set_values(&a, lv_obj_get_style_text_opa(newL, 0), full);
    lv_anim_start(&a);
}

void TextItem::setColor(uint32_t rgb, float opa) {
    if (rgb == m_color && opa == m_opa) return;   // 未变化时不打断正在进行的淡入淡出
    m_color = rgb;
    m_opa = opa;
    for (int i = 0; i < 2; ++i) {
        if (!m_lbl[i]) continue;
        lv_obj_set_style_text_color(m_lbl[i], lv_color_hex(rgb), 0);
        if (i == m_active) {
            lv_anim_delete(m_lbl[i], opaAnim);
            lv_obj_set_style_text_opa(m_lbl[i], toOpa(opa), 0);
        }
    }
}

void TextItem::setPos(int x, int baseline) {
    if (x == m_x && baseline == m_base) return;
    m_x = x;
    m_base = baseline;
    for (auto *l : m_lbl)
        if (l) place(l);
}

void TextItem::setVisible(bool visible) {
    if (visible == m_visible) return;
    m_visible = visible;
    for (auto *l : m_lbl) {
        if (!l) continue;
        if (visible) lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    }
}

void TextItem::setLetterSpace(int zh, int en) {
    m_lsZh = zh;
    m_lsEn = en;
    restyle();
}

void TextItem::restyle() {
    for (auto *l : m_lbl)
        if (l) place(l);
}

int TextItem::textWidth() const {
    return lv_text_get_width(m_text, strlen(m_text), font(), letterSpace());
}

// ============================== 图标 ==============================

namespace {

struct IconData {
    WeatherCond cond = WeatherCond::Cloudy;
};

void strokeArc(lv_layer_t *layer, float cx, float cy, float r, float a0, float a1, lv_opa_t opa, uint32_t color = layout::kTextColor) {
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.color = lv_color_hex(color);
    d.width = 2;
    d.center.x = static_cast<int32_t>(lroundf(cx));
    d.center.y = static_cast<int32_t>(lroundf(cy));
    d.radius = static_cast<uint16_t>(lroundf(r));
    d.start_angle = static_cast<lv_value_precise_t>(a0);
    d.end_angle = static_cast<lv_value_precise_t>(a1);
    d.opa = opa;
    d.rounded = 1;
    lv_draw_arc(layer, &d);
}

void strokeLine(lv_layer_t *layer, float x0, float y0, float x1, float y1, lv_opa_t opa, uint32_t color = layout::kTextColor) {
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(color);
    d.width = 2;
    d.opa = opa;
    d.round_start = 1;
    d.round_end = 1;
    d.p1.x = static_cast<lv_value_precise_t>(lroundf(x0));
    d.p1.y = static_cast<lv_value_precise_t>(lroundf(y0));
    d.p2.x = static_cast<lv_value_precise_t>(lroundf(x1));
    d.p2.y = static_cast<lv_value_precise_t>(lroundf(y1));
    lv_draw_line(layer, &d);
}

// 三段圆弧组成的云朵轮廓（设计稿 cloudPath）
void cloud(lv_layer_t *layer, float cx, float cy, float s, lv_opa_t opa) {
    struct C {
        float x, y, r;
    };
    const C L{cx - 15 * s, cy + 3 * s, 9 * s}, T{cx - 1 * s, cy - 5 * s, 13 * s}, R{cx + 14 * s, cy + 2 * s, 10 * s};
    auto inter = [](const C &a, const C &b, float &ix, float &iy) {
        const float dx = b.x - a.x, dy = b.y - a.y, d = sqrtf(dx * dx + dy * dy);
        const float l = (a.r * a.r - b.r * b.r + d * d) / (2 * d);
        const float h = sqrtf(fmaxf(0, a.r * a.r - l * l));
        const float mx = a.x + dx * l / d, my = a.y + dy * l / d;
        const float p1x = mx + h * dy / d, p1y = my - h * dx / d, p2x = mx - h * dy / d, p2y = my + h * dx / d;
        if (p1y < p2y) { ix = p1x; iy = p1y; } else { ix = p2x; iy = p2y; }
    };
    auto ang = [](const C &c, float x, float y) {
        float a = atan2f(y - c.y, x - c.x) * 57.29578f;
        return a < 0 ? a + 360 : a;
    };
    float i1x, i1y, i2x, i2y;
    inter(L, T, i1x, i1y);
    inter(T, R, i2x, i2y);
    strokeArc(layer, L.x, L.y, L.r, 90, ang(L, i1x, i1y), opa);
    strokeArc(layer, T.x, T.y, T.r, ang(T, i1x, i1y), ang(T, i2x, i2y), opa);
    strokeArc(layer, R.x, R.y, R.r, ang(R, i2x, i2y), 90, opa);
    strokeLine(layer, R.x, R.y + R.r, L.x, L.y + L.r, opa);
}

void weatherDraw(lv_event_t *e) {
    lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_target(e));
    auto *data = static_cast<IconData *>(lv_obj_get_user_data(obj));
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    const float cx = (a.x1 + a.x2 + 1) / 2.0f, cy = (a.y1 + a.y2 + 1) / 2.0f;
    const float s = 0.4f;   // 设计稿图标坐标缩放到约 18px
    const lv_opa_t opa = 235;
    const float t = lv_tick_get() / 1000.0f;

    switch (data->cond) {
        case WeatherCond::Sunny: {
            strokeArc(layer, cx, cy, 11 * s, 0, 360, opa);
            const float rot = t * 0.05f;
            for (int i = 0; i < 8; ++i) {
                const float an = rot + i * 0.785398f;
                strokeLine(layer, cx + cosf(an) * 17 * s, cy + sinf(an) * 17 * s, cx + cosf(an) * 23 * s, cy + sinf(an) * 23 * s, opa);
            }
            break;
        }
        case WeatherCond::Cloudy:
            cloud(layer, cx, cy + 2 * s, s, opa);
            break;
        case WeatherCond::Overcast:
            cloud(layer, cx + 9 * s, cy - 7 * s, s * 0.75f, 100);
            cloud(layer, cx - 3 * s, cy + 4 * s, s, opa);
            break;
        case WeatherCond::Fog:
            cloud(layer, cx, cy - 6 * s, s, opa);
            strokeLine(layer, cx - 14 * s, cy + 13 * s, cx + 14 * s, cy + 13 * s, opa);
            strokeLine(layer, cx - 9 * s, cy + 19 * s, cx + 9 * s, cy + 19 * s, opa);
            break;
        case WeatherCond::Storm:
            cloud(layer, cx, cy - 6 * s, s, opa);
            strokeLine(layer, cx + 2 * s, cy + 10 * s, cx - 3 * s, cy + 17 * s, opa);
            strokeLine(layer, cx - 3 * s, cy + 17 * s, cx + 3 * s, cy + 17 * s, opa);
            strokeLine(layer, cx + 3 * s, cy + 17 * s, cx - 2 * s, cy + 24 * s, opa);
            break;
        case WeatherCond::Snow:
        case WeatherCond::LightRain:
        case WeatherCond::Rain:
        case WeatherCond::HeavyRain: {
            cloud(layer, cx, cy - 6 * s, s, opa);
            const bool snow = data->cond == WeatherCond::Snow;
            const int drops = data->cond == WeatherCond::LightRain ? 2 : (data->cond == WeatherCond::HeavyRain ? 4 : 3);
            for (int i = 0; i < drops; ++i) {
                const float x = cx + (-(drops - 1) * 5 + i * 10) * s;
                const float ph = fmodf(t * 0.6f + i * 0.33f, 1.0f);
                const lv_opa_t o = static_cast<lv_opa_t>(opa * (1 - ph * (snow ? 0.5f : 0.6f)));
                if (snow) {
                    lv_draw_arc_dsc_t d;
                    lv_draw_arc_dsc_init(&d);
                    d.color = lv_color_hex(layout::kTextColor);
                    d.width = 2;
                    d.center.x = static_cast<int32_t>(lroundf(x));
                    d.center.y = static_cast<int32_t>(lroundf(cy + (15 + ph * 7) * s));
                    d.radius = 1;
                    d.start_angle = 0;
                    d.end_angle = 360;
                    d.opa = o;
                    lv_draw_arc(layer, &d);
                } else {
                    strokeLine(layer, x + 2 * s, cy + (13 + ph * 4) * s, x - 2 * s, cy + (21 + ph * 4) * s, o);
                }
            }
            break;
        }
        default: break;
    }
}

void weatherDelete(lv_event_t *e) {
    delete static_cast<IconData *>(lv_obj_get_user_data(static_cast<lv_obj_t *>(lv_event_get_target(e))));
}

void wifiOffDraw(lv_event_t *e) {
    lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_target(e));
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    const float x = (a.x1 + a.x2 + 1) / 2.0f, y = (a.y1 + a.y2 + 1) / 2.0f;
    const lv_opa_t opa = 217;
    for (int i = 1; i <= 3; ++i) strokeArc(layer, x, y + 6, i * 4.0f, 225, 315, opa, layout::kErrColor);
    strokeLine(layer, x - 7, y - 7, x + 7, y + 7, opa, layout::kErrColor);
}

lv_obj_t *makeCanvasObj(lv_obj_t *parent, int cx, int cy) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, kIconSize, kIconSize);
    lv_obj_set_pos(o, cx - kIconSize / 2, cy - kIconSize / 2);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

}  // namespace

lv_obj_t *createWeatherIcon(lv_obj_t *parent, int cx, int cy) {
    lv_obj_t *o = makeCanvasObj(parent, cx, cy);
    lv_obj_set_user_data(o, new IconData());
    lv_obj_add_event_cb(o, weatherDraw, LV_EVENT_DRAW_MAIN, nullptr);
    lv_obj_add_event_cb(o, weatherDelete, LV_EVENT_DELETE, nullptr);
    return o;
}

void setWeatherIcon(lv_obj_t *icon, WeatherCond cond) {
    auto *data = static_cast<IconData *>(lv_obj_get_user_data(icon));
    if (data->cond == cond) return;
    data->cond = cond;
    lv_obj_invalidate(icon);
}

lv_obj_t *createWifiOffIcon(lv_obj_t *parent, int cx, int cy) {
    lv_obj_t *o = makeCanvasObj(parent, cx, cy);
    lv_obj_add_event_cb(o, wifiOffDraw, LV_EVENT_DRAW_MAIN, nullptr);
    return o;
}

}  // namespace af
