/**
 * @file UiWidgets.h
 * @brief UI 基础部件：按基线定位、支持 300ms 交叉淡化的文字项；线性天气图标与断网图标
 * @author Ambient Flow
 * @date 2026-11-30
 */
#pragma once
#include <lvgl.h>
#include "AppConstants.h"

namespace af {

// 文字层级（需求 4.2.2 字号阶梯）
enum class TextRole : uint8_t {
    Hero,     // 96 Bold：主页时间
    Display,  // 44 Bold：主数值
    Body,     // 20 Regular：日期、秒、次要数值
    Small,    // 16 Regular：设备信息数值
    Label,    // 中文 14 Medium / 英文 13 Medium 加宽字距：标签、单位
    Axis,     // 13 Medium：坐标轴数字
};

enum class TextAlign : uint8_t { Left, Center, Right };

class TextItem {
public:
    // x 为对齐参考点（Left 为左边，Center 为中心，Right 为右边），baseline 为基线 Y
    void create(lv_obj_t *parent, TextRole role, int x, int baseline, float opa = 1.0f,
                TextAlign align = TextAlign::Left, bool fade = false);
    void setText(const char *text);
    void setColor(uint32_t rgb, float opa);
    void setPos(int x, int baseline);
    void setVisible(bool visible);
    void setLetterSpace(int zh, int en);  // 覆盖默认字距
    void restyle();                       // 语言变化后重新套用字体与位置
    int textWidth() const;                // 当前文字宽度（px）
    const char *text() const { return m_text; }

private:
    const lv_font_t *font() const;
    int letterSpace() const;
    void place(lv_obj_t *lbl);
    static void opaAnim(void *obj, int32_t v);

    lv_obj_t *m_lbl[2] = {nullptr, nullptr};
    int m_active = 0;
    TextRole m_role = TextRole::Body;
    TextAlign m_align = TextAlign::Left;
    int m_x = 0, m_base = 0;
    float m_opa = 1;
    uint32_t m_color = 0xF2F2F5;
    bool m_fade = false;
    bool m_visible = true;
    int m_lsZh = -1, m_lsEn = -1;
    char m_text[64] = "";
};

// 线性天气图标（参考设计稿：1.5~2px 线宽、圆角端点、主文字色）
lv_obj_t *createWeatherIcon(lv_obj_t *parent, int cx, int cy);
void setWeatherIcon(lv_obj_t *icon, WeatherCond cond);

// 断网图标（仅断网时显示）
lv_obj_t *createWifiOffIcon(lv_obj_t *parent, int cx, int cy);

}  // namespace af
