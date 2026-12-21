/**
 * @file UIManager.cpp
 * @brief 页面构建、切换动效与数据刷新
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "ui/UIManager.h"
#include <math.h>
#include <time.h>
#include <esp_heap_caps.h>
#include "anim/AnimationManager.h"
#include "anim/Palette.h"
#include "display/DisplayManager.h"
#include "net/TimeManager.h"
#include "system/SystemManager.h"
#include "ui/Fonts.h"
#include "ui/I18n.h"
#include "ui/Layout.h"

namespace af {

using namespace layout;

namespace {
constexpr uint32_t kRefreshMs = 200;
constexpr uint32_t kWeatherRotateMs = 4000;
constexpr uint32_t kSleepTextFadeMs = 450;

uint32_t tickCb() { return millis(); }

// 页面切换动画：进度 0~1000
void pageOutAnim(void *obj, int32_t v) {
    lv_obj_set_style_opa(static_cast<lv_obj_t *>(obj), static_cast<lv_opa_t>(255 - v * 255 / 1000), 0);
    lv_obj_set_style_translate_x(static_cast<lv_obj_t *>(obj), -kPageShiftPx * v / 1000, 0);
}
void pageInAnim(void *obj, int32_t v) {
    lv_obj_set_style_opa(static_cast<lv_obj_t *>(obj), static_cast<lv_opa_t>(v * 255 / 1000), 0);
    lv_obj_set_style_translate_x(static_cast<lv_obj_t *>(obj), kPageShiftPx - kPageShiftPx * v / 1000, 0);
}
void hidePage(lv_obj_t *obj) {
    lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_translate_x(obj, 0, 0);
}
void pageOutDone(lv_anim_t *a) { hidePage(static_cast<lv_obj_t *>(a->var)); }
void fgOpaAnim(void *obj, int32_t v) { lv_obj_set_style_opa(static_cast<lv_obj_t *>(obj), static_cast<lv_opa_t>(v), 0); }

lv_obj_t *makeLayer(lv_obj_t *parent) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, kCanvasW, kCanvasH);
    lv_obj_set_pos(o, 0, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

void fmtHm(char *out, size_t n, time_t t) {
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(out, n, "%02d:%02d", tm.tm_hour, tm.tm_min);
}
}  // namespace

UIManager &UIManager::instance() {
    static UIManager s;
    return s;
}

TextItem &UIManager::reg(TextItem &t) {
    if (m_textCount < static_cast<int>(sizeof(m_texts) / sizeof(m_texts[0]))) m_texts[m_textCount++] = &t;
    return t;
}

lv_obj_t *UIManager::pageObj(PageId p) {
    const auto i = static_cast<int>(p);
    return m_pages[i < 4 ? i : 4];
}

// ============================== 构建 ==============================

void UIManager::init() {
    lv_init();
    lv_tick_set_cb(tickCb);
    DisplayManager::instance().createLvglDisplay();
    m_cfg = ConfigManager::instance().get();
    I18n::setLang(m_cfg.lang);
    build();
    log_i("[dbg] ui built, heap=%u large=%u hwm=%u",
          (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
          (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
          (unsigned)uxTaskGetStackHighWaterMark(nullptr));

    m_rs.page = m_rs.prevPage = m_page = m_cfg.defaultPage;
    m_rs.theme = m_rs.prevTheme = m_cfg.theme;
    m_rs.textVisible = false;
    m_rs.textT0 = millis();
    lv_obj_remove_flag(pageObj(m_page), LV_OBJ_FLAG_HIDDEN);
    publishRender();
    applyLanguage();   // 填充静态文案并首次刷新
}

void UIManager::build() {
    lv_obj_t *scr = lv_screen_active();
    lv_obj_remove_style_all(scr);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    // 背景艺术帧
    for (auto &d : m_dsc) {
        memset(&d, 0, sizeof(d));
        d.header.magic = LV_IMAGE_HEADER_MAGIC;
        d.header.cf = LV_COLOR_FORMAT_RGB565;
        d.header.w = kCanvasW;
        d.header.h = kCanvasH;
        d.header.stride = kCanvasW * 2;
        d.data_size = kCanvasW * kCanvasH * 2;
        d.data = reinterpret_cast<const uint8_t *>(AnimationManager::instance().currentFrame());
    }
    m_bg = lv_image_create(scr);
    lv_obj_set_pos(m_bg, 0, 0);
    if (AnimationManager::instance().ready()) lv_image_set_src(m_bg, &m_dsc[0]);   // 无 PSRAM 时只显示纯黑背景

    // 文字层（唤醒 / 熄屏整体渐显渐隐）
    m_fg = makeLayer(scr);
    lv_obj_set_style_opa(m_fg, LV_OPA_TRANSP, 0);
    for (auto &p : m_pages) {
        p = makeLayer(m_fg);
        lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    }
    buildHome(m_pages[0]);
    buildCurve(m_pages[1]);
    // m_pages[2]：艺术展示页不显示任何文字
    buildInfo(m_pages[3]);
    buildProvision(m_pages[4]);
}

void UIManager::buildHome(lv_obj_t *p) {
    reg(hTime).create(p, TextRole::Hero, kTimeX, kTimeBase, 1.0f, TextAlign::Left, true);
    reg(hSec).create(p, TextRole::Body, kTimeX + 300, kTimeBase, kOpaSecondary, TextAlign::Left, true);
    reg(hAmPm).create(p, TextRole::Label, kTimeX + 300, 60, kOpaSecondary);
    reg(hDate).create(p, TextRole::Body, kDateX, kDateBase, kOpaSecondary, TextAlign::Left, true);
    hDate.setLetterSpace(0, 1);
    hWifiOff = createWifiOffIcon(p, kWifiOffX, kWifiOffY);
    lv_obj_add_flag(hWifiOff, LV_OBJ_FLAG_HIDDEN);

    // 右屏三列：室外天气 / 室内温度 / 室内湿度
    hWIcon = createWeatherIcon(p, kWeatherIconX, kWeatherIconY);
    reg(hWName).create(p, TextRole::Label, kColWeather + 24, kLabelBase, kOpaSecondary, TextAlign::Left, true);
    reg(hWTemp).create(p, TextRole::Display, kColWeather - 2, kValueBase, 1.0f, TextAlign::Left, true);
    reg(hWRot).create(p, TextRole::Label, kColWeather, kSubBase, kOpaSecondary, TextAlign::Left, true);
    hWRot.setLetterSpace(1, 1);

    reg(hTLabel).create(p, TextRole::Label, kColTemp, kLabelBase, kOpaSecondary);
    reg(hHLabel).create(p, TextRole::Label, kColHum, kLabelBase, kOpaSecondary);
    reg(hTemp).create(p, TextRole::Display, kColTemp - 2, kValueBase, 1.0f, TextAlign::Left, true);
    reg(hHum).create(p, TextRole::Display, kColHum - 2, kValueBase, 1.0f, TextAlign::Left, true);
    reg(hPct).create(p, TextRole::Body, kColHum + 60, 72, kOpaSecondary);
    reg(hComfort).create(p, TextRole::Label, kColTemp + 14, kSubBase, kOpaSecondary, TextAlign::Left, true);
}

void UIManager::buildCurve(lv_obj_t *p) {
    static const char *kAxis[5] = {"00", "06", "12", "18", "24"};
    for (int i = 0; i < 2; ++i) {
        const int x0 = i == 0 ? kTempX0 : kHumX0, x1 = i == 0 ? kTempX1 : kHumX1;
        reg(cName[i]).create(p, TextRole::Label, x0, kCurveHeadBase, kOpaSecondary);
        reg(cVal[i]).create(p, TextRole::Body, x0 + 60, kCurveHeadBase, 1.0f, TextAlign::Left, true);
        reg(cHL[i]).create(p, TextRole::Label, x1, kCurveHeadBase, kOpaSecondary, TextAlign::Right, true);
        cHL[i].setLetterSpace(1, 1);
        for (int k = 0; k < 5; ++k) {
            const TextAlign al = k == 0 ? TextAlign::Left : (k == 4 ? TextAlign::Right : TextAlign::Center);
            reg(cAxis[i][k]).create(p, TextRole::Axis, x0 + (x1 - x0) * k / 4, kCurveAxisBase, kOpaTertiary, al);
            cAxis[i][k].setText(kAxis[k]);
        }
    }
}

void UIManager::buildInfo(lv_obj_t *p) {
    for (int i = 0; i < 12; ++i) {
        const int x = kInfoX[i / 3], y = kInfoY[i % 3];
        reg(iLabel[i]).create(p, TextRole::Label, x, y, 0.45f);
        reg(iValue[i]).create(p, TextRole::Small, x, y + 19, 1.0f, TextAlign::Left, true);
    }
}

void UIManager::buildProvision(lv_obj_t *p) {
    const int xs[2] = {kQr1X, kQr2X};
    for (int i = 0; i < 2; ++i) {
        // 二维码放在白色圆角卡片上（黑色码点），保证识别率
        lv_obj_t *card = lv_obj_create(p);
        lv_obj_remove_style_all(card);
        lv_obj_set_size(card, kQrCardSize, kQrCardSize);
        lv_obj_set_pos(card, xs[i], kQrY);
        lv_obj_set_style_bg_color(card, lv_color_hex(kTextColor), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(card, 10, 0);
        lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        pQr[i] = lv_qrcode_create(card);
        lv_qrcode_set_size(pQr[i], kQrCardSize - 16);
        lv_qrcode_set_dark_color(pQr[i], lv_color_hex(0x0A0A0C));
        lv_qrcode_set_light_color(pQr[i], lv_color_hex(kTextColor));
        lv_obj_center(pQr[i]);
    }
    static const char kUrl[] = "http://192.168.4.1";
    lv_qrcode_update(pQr[1], kUrl, strlen(kUrl));

    reg(pStep1).create(p, TextRole::Label, kCfgText1X, 36, 0.85f);
    reg(pSsid).create(p, TextRole::Body, kCfgText1X, 66, 1.0f);
    reg(pPassLabel).create(p, TextRole::Label, kCfgText1X, 96, kOpaSecondary);
    reg(pPass).create(p, TextRole::Body, kCfgText1X, 122, 1.0f);
    pPass.setLetterSpace(2, 2);
    reg(pStep2).create(p, TextRole::Label, kCfgText2X, 36, 0.85f);
    reg(pUrl).create(p, TextRole::Body, kCfgText2X, 66, 1.0f);
    pUrl.setText(kUrl);
    reg(pStatus).create(p, TextRole::Label, kCfgText2X + 14, 96, 0.75f, TextAlign::Left, true);
    reg(pHint).create(p, TextRole::Label, kCfgText2X, 122, kOpaTertiary);
}

// ============================== 状态与事件 ==============================

void UIManager::publishRender() { AppState::setRender(m_rs); }

void UIManager::setTextVisible(bool visible) {
    m_rs.textVisible = visible;
    m_rs.textT0 = millis();
    publishRender();
    lv_anim_delete(m_fg, fgOpaAnim);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, m_fg);
    lv_anim_set_exec_cb(&a, fgOpaAnim);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_values(&a, lv_obj_get_style_opa(m_fg, 0), visible ? LV_OPA_COVER : LV_OPA_TRANSP);
    if (visible) {
        // 唤醒：文字较背光延迟约 200ms 出现
        lv_anim_set_delay(&a, kTextWakeDelay);
        lv_anim_set_duration(&a, kWakeFadeMs);
    } else {
        // 熄屏：文字先淡出
        lv_anim_set_duration(&a, kSleepTextFadeMs);
    }
    lv_anim_start(&a);
}

void UIManager::switchPage(PageId to, bool animate) {
    if (to == m_page) return;
    lv_obj_t *from = pageObj(m_page), *dst = pageObj(to);
    for (auto *p : m_pages) {
        lv_anim_delete(p, pageOutAnim);
        lv_anim_delete(p, pageInAnim);
        if (p != from && p != dst) hidePage(p);
    }
    lv_obj_remove_flag(dst, LV_OBJ_FLAG_HIDDEN);
    if (animate) {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_duration(&a, kPageFadeMs);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_set_values(&a, 0, 1000);
        lv_anim_set_var(&a, from);
        lv_anim_set_exec_cb(&a, pageOutAnim);
        lv_anim_set_completed_cb(&a, pageOutDone);
        lv_anim_start(&a);
        lv_anim_set_completed_cb(&a, nullptr);
        lv_anim_set_var(&a, dst);
        lv_anim_set_exec_cb(&a, pageInAnim);
        pageInAnim(dst, 0);
        lv_anim_start(&a);
    } else {
        hidePage(from);
        lv_obj_set_style_opa(dst, LV_OPA_COVER, 0);
        lv_obj_set_style_translate_x(dst, 0, 0);
    }
    m_rs.prevPage = animate ? m_page : to;
    m_rs.page = to;
    m_rs.pageT0 = millis();
    publishRender();
    m_page = to;
    m_lastInfo = 0;
    refresh(millis());
}

void UIManager::applyLanguage() {
    for (int i = 0; i < m_textCount; ++i) m_texts[i]->restyle();
    // 静态标签
    hTLabel.setText(tr(Str::Temp));
    hHLabel.setText(tr(Str::Hum));
    cName[0].setText(tr(Str::Temp));
    cName[1].setText(tr(Str::Hum));
    static const Str kInfoLabels[12] = {Str::InfoDevice, Str::InfoFirmware, Str::InfoBuild, Str::InfoMac,
                                        Str::InfoIp,     Str::InfoWifi,     Str::InfoNtp,   Str::InfoWeather,
                                        Str::InfoUptime, Str::InfoSensor,   Str::InfoRadar, Str::InfoMemory};
    for (int i = 0; i < 12; ++i) iLabel[i].setText(tr(kInfoLabels[i]));
    pStep1.setText(tr(Str::Step1));
    pStep2.setText(tr(Str::Step2));
    pPassLabel.setText(tr(Str::Password));
    m_lastInfo = 0;
    refresh(millis());
    refreshProvision();
}

void UIManager::handle(const UiEvent &ev) {
    const bool prov = AppState::system().provisioning;
    switch (ev.type) {
        case UiEventType::NextPage:
            if (prov) break;
            switchPage(static_cast<PageId>((static_cast<int>(m_page) + 1) % static_cast<int>(PageId::Count)), true);
            break;
        case UiEventType::NextTheme: {
            if (prov) break;
            const auto next = static_cast<ThemeId>((static_cast<int>(m_rs.theme) + 1) % static_cast<int>(ThemeId::Count));
            ConfigManager::instance().setThemeDeferred(next);   // 同步更新主题配置，延迟写入 NVS
            m_cfg.theme = next;
            m_rs.prevTheme = m_rs.theme;
            m_rs.theme = next;
            m_rs.themeT0 = millis();
            publishRender();
            break;
        }
        case UiEventType::ConfigChanged: {
            const AppConfig old = m_cfg;
            m_cfg = ConfigManager::instance().get();
            if (m_cfg.theme != m_rs.theme) {
                m_rs.prevTheme = m_rs.theme;
                m_rs.theme = m_cfg.theme;
                m_rs.themeT0 = millis();
                publishRender();
            }
            if (m_cfg.lang != old.lang) {
                I18n::setLang(m_cfg.lang);   // 切换语言立即生效
                applyLanguage();
            } else {
                m_lastInfo = 0;
                refresh(millis());
            }
            break;
        }
        case UiEventType::ProvisionEnter:
            m_qrSsid[0] = '\0';
            m_qrPass[0] = '\0';
            refreshProvision();
            switchPage(PageId::Provision, true);
            break;
        case UiEventType::ProvisionExit:
            switchPage(m_cfg.defaultPage, true);
            break;
        case UiEventType::ProvisionStatus:
            refreshProvision();
            break;
        case UiEventType::Wake:
            // 唤醒后显示 Web 配置的默认页面（KEY1 切换的页面不保留）
            if (!prov) switchPage(m_cfg.defaultPage, false);
            m_wakeAfterBoot = !AnimationManager::instance().bootDone();
            if (!m_wakeAfterBoot) setTextVisible(true);
            break;
        case UiEventType::Sleep:
            m_wakeAfterBoot = false;
            setTextVisible(false);
            break;
    }
}

// ============================== 刷新 ==============================

void UIManager::refresh(uint32_t now) {
    m_lastRefresh = now;
    switch (m_page) {
        case PageId::Home: refreshHome(now); break;
        case PageId::Curve: refreshCurve(); break;
        case PageId::Info:
            if (now - m_lastInfo >= 1000 || m_lastInfo == 0) {   // 信息每秒刷新
                m_lastInfo = now;
                refreshInfo();
            }
            break;
        default: break;
    }
}

void UIManager::refreshHome(uint32_t now) {
    char buf[64];
    struct tm tm;
    const bool synced = TimeManager::now(tm);

    // ---- 时间 ----
    if (synced) {
        int hh = tm.tm_hour;
        if (!m_cfg.hour24) hh = hh % 12 ? hh % 12 : 12;
        snprintf(buf, sizeof(buf), "%02d:%02d", hh, tm.tm_min);
    } else {
        strlcpy(buf, "--:--", sizeof(buf));   // 首次上电尚未完成 NTP 同步
    }
    hTime.setText(buf);
    const int secX = kTimeX + hTime.textWidth() + 10;
    hSec.setPos(secX, kTimeBase);
    hAmPm.setPos(secX, 60);
    if (synced) snprintf(buf, sizeof(buf), "%02d", tm.tm_sec);
    else strlcpy(buf, "--", sizeof(buf));
    hSec.setText(buf);
    hAmPm.setVisible(synced && !m_cfg.hour24);
    if (synced && !m_cfg.hour24) hAmPm.setText(tr(tm.tm_hour >= 12 ? Str::Pm : Str::Am));
    if (synced) I18n::formatDate(buf, sizeof(buf), tm);
    else buf[0] = '\0';
    hDate.setText(buf);

    // ---- 断网图标（仅断网时显示）----
    const NetSnapshot net = AppState::net();
    const bool offline = m_cfg.hasWifi() && !net.connected;
    if (offline) lv_obj_remove_flag(hWifiOff, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(hWifiOff, LV_OBJ_FLAG_HIDDEN);

    // ---- 室外天气 ----
    const WeatherSnapshot w = AppState::weather();
    if (w.valid) {
        lv_obj_remove_flag(hWIcon, LV_OBJ_FLAG_HIDDEN);
        setWeatherIcon(hWIcon, w.cond);
        hWName.setText(I18n::weather(w.cond));
        snprintf(buf, sizeof(buf), "%ld°", lroundf(w.temp));
        hWTemp.setText(buf);
        // 最高/最低、室外湿度、风力级别轮播，每项 4 秒
        switch ((now / kWeatherRotateMs) % 3) {
            case 0: snprintf(buf, sizeof(buf), "%s %ld°  %s %ld°", tr(Str::High), lroundf(w.hi), tr(Str::Low), lroundf(w.lo)); break;
            case 1:
                if (w.humidity >= 0) snprintf(buf, sizeof(buf), "%s %d%%", tr(Str::OutHum), w.humidity);
                else snprintf(buf, sizeof(buf), "%s --%%", tr(Str::OutHum));
                break;
            default:
                if (w.windPower[0]) snprintf(buf, sizeof(buf), "%s %s%s", tr(Str::Wind), w.windPower, tr(Str::Level));
                else snprintf(buf, sizeof(buf), "%s --", tr(Str::Wind));
                break;
        }
        hWRot.setText(buf);
        hWRot.setVisible(true);   // 图标动画随背景帧整屏刷新自动重绘
    } else {
        lv_obj_add_flag(hWIcon, LV_OBJ_FLAG_HIDDEN);
        hWName.setText("");
        hWTemp.setText("--°");
        hWRot.setVisible(false);
    }

    // ---- 室内温湿度 ----
    const SensorSnapshot s = AppState::sensor();
    const bool ok = s.hasValue && !s.error;
    const float hum = constrain(roundf(s.hum), 0.0f, float(kHumDisplayMax));
    if (ok) snprintf(buf, sizeof(buf), "%.1f°", s.temp);
    else strlcpy(buf, "--.-°", sizeof(buf));
    hTemp.setText(buf);
    if (ok) snprintf(buf, sizeof(buf), "%d", static_cast<int>(hum));
    else strlcpy(buf, "--", sizeof(buf));
    hHum.setText(buf);
    hPct.setText("%");
    hPct.setPos(kColHum - 2 + hHum.textWidth() + 3, 72);

    if (s.error) {
        hComfort.setColor(kErrColor, 0.9f);
        hComfort.setText(tr(Str::SensorErr));
    } else if (s.hasValue) {
        Str st = Str::Comfortable;
        if (hum >= 70) st = Str::Humid;
        else if (hum <= 30) st = Str::Dry;
        else if (s.temp >= 28) st = Str::Warm;
        else if (s.temp <= 18) st = Str::Cool;
        hComfort.setColor(kTextColor, kOpaSecondary);
        hComfort.setText(tr(st));
    } else {
        hComfort.setText("");
    }
}

void UIManager::refreshCurve() {
    char buf[64];
    HistoryManager::instance().snapshot(m_curve);
    const SensorSnapshot s = AppState::sensor();
    const bool ok = s.hasValue && !s.error;
    for (int i = 0; i < 2; ++i) {
        const bool temp = i == 0;
        cVal[i].setPos((temp ? kTempX0 : kHumX0) + cName[i].textWidth() + 12, kCurveHeadBase);
        if (!ok) strlcpy(buf, "--", sizeof(buf));
        else if (temp) snprintf(buf, sizeof(buf), "%.1f°", s.temp);
        else snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(constrain(roundf(s.hum), 0.0f, float(kHumDisplayMax))));
        cVal[i].setText(buf);
        if (m_curve.hasData) {
            if (temp)
                snprintf(buf, sizeof(buf), "%s %.1f°    %s %.1f°", tr(Str::High), m_curve.tMax, tr(Str::Low), m_curve.tMin);
            else
                snprintf(buf, sizeof(buf), "%s %d%%    %s %d%%", tr(Str::High),
                         static_cast<int>(fminf(roundf(m_curve.hMax), kHumDisplayMax)), tr(Str::Low),
                         static_cast<int>(fminf(roundf(m_curve.hMin), kHumDisplayMax)));
            cHL[i].setText(buf);
        } else {
            cHL[i].setText("");
        }
    }
}

void UIManager::refreshInfo() {
    char buf[64];
    const DeviceInfo info = SystemManager::deviceInfo();
    auto setVal = [&](int i, const char *text, bool err = false) {
        iValue[i].setColor(err ? kErrColor : kTextColor, err ? 0.95f : 1.0f);
        iValue[i].setText(text);
    };
    setVal(0, info.name);
    setVal(1, AF_FIRMWARE_VERSION);
    setVal(2, SystemManager::buildTime());
    setVal(3, info.mac);
    setVal(4, info.ip[0] ? info.ip : "--");
    if (info.wifiConnected) {
        snprintf(buf, sizeof(buf), "%s  %d dBm", info.ssid, info.rssi);
        setVal(5, buf);
    } else {
        setVal(5, tr(Str::Disconnected), true);
    }

    const TimeSnapshot ts = AppState::time();
    if (ts.synced) {
        char hm[8];
        fmtHm(hm, sizeof(hm), ts.lastSync);
        snprintf(buf, sizeof(buf), "%s %s", tr(Str::Synced), hm);
        setVal(6, buf);
    } else {
        setVal(6, tr(Str::NotSynced));
    }

    const WeatherSnapshot w = AppState::weather();
    char hm[8] = "--:--";
    if (w.updatedAt) fmtHm(hm, sizeof(hm), w.updatedAt);
    if (!w.configured) setVal(7, tr(Str::NotConfigured));
    else if (w.valid && w.lastOk) {
        snprintf(buf, sizeof(buf), "%s %s", tr(Str::Updated), hm);
        setVal(7, buf);
    } else if (w.valid) {
        snprintf(buf, sizeof(buf), "%s  ·  %s", tr(Str::UpdateFailed), hm);
        setVal(7, buf, true);
    } else if (!w.lastOk) {
        setVal(7, tr(Str::UpdateFailed), true);
    } else {
        setVal(7, "--");
    }

    const uint32_t up = info.uptimeSec;
    snprintf(buf, sizeof(buf), tr(Str::UptimeFmt), static_cast<int>(up / 86400), static_cast<int>(up % 86400 / 3600),
             static_cast<int>(up % 3600 / 60));
    setVal(8, buf);
    setVal(9, info.sensorOk ? tr(Str::Ok) : tr(Str::Error), !info.sensorOk);

    const RadarSnapshot r = AppState::radar();
    if (!r.ok) {
        setVal(10, tr(Str::Error), true);
    } else {
        const char *st = I18n::presence(AppState::system().presence);
        if (r.present) snprintf(buf, sizeof(buf), "%s  ·  %.1f m", st, r.distance);
        else snprintf(buf, sizeof(buf), "%s  ·  --", st);
        setVal(10, buf);
    }
    snprintf(buf, sizeof(buf), "%u KB  ·  %.1f MB", static_cast<unsigned>(info.freeHeap / 1024), info.freePsram / 1048576.0f);
    setVal(11, buf);
}

void UIManager::refreshProvision() {
    const SystemSnapshot sys = AppState::system();
    char buf[64];
    // 手机相机扫码即可加入热点
    if (strcmp(m_qrSsid, sys.apSsid) != 0 || strcmp(m_qrPass, sys.apPass) != 0) {
        strlcpy(m_qrSsid, sys.apSsid, sizeof(m_qrSsid));
        strlcpy(m_qrPass, sys.apPass, sizeof(m_qrPass));
        snprintf(buf, sizeof(buf), "WIFI:T:WPA;S:%s;P:%s;;", sys.apSsid, sys.apPass);
        lv_qrcode_update(pQr[0], buf, strlen(buf));
    }
    pSsid.setText(sys.apSsid);
    if (strlen(sys.apPass) == 8) snprintf(buf, sizeof(buf), "%.4s %.4s", sys.apPass, sys.apPass + 4);
    else strlcpy(buf, sys.apPass, sizeof(buf));
    pPass.setText(buf);

    const bool failed = sys.provState == ProvState::Failed;
    if (failed) pStatus.setColor(kErrColor, 0.95f);
    else pStatus.setColor(kTextColor, 0.75f);
    pStatus.setText(I18n::provState(sys.provState));
    // 失败时在提示行显示原因，否则在非首次配置场景显示退出方式
    if (failed) {
        pHint.setColor(kErrColor, 0.95f);
        pHint.setText(I18n::failReason(sys.provReason));
    } else {
        pHint.setColor(kTextColor, kOpaTertiary);
        pHint.setText(sys.firstSetup ? "" : tr(Str::ExitHint));
    }
    // 步骤标题使用主题高光色
    const uint32_t hl = kThemeColors[static_cast<int>(m_rs.theme)].highlight;
    pStep1.setColor(hl, 0.85f);
    pStep2.setColor(hl, 0.85f);
}

// ============================== 任务 ==============================

void UIManager::task(void *) {
    auto &self = instance();
    self.init();
    for (;;) {
        UiEvent ev;
        while (AppState::takeUi(ev)) self.handle(ev);
        if (self.m_wakeAfterBoot && AnimationManager::instance().bootDone()) {
            self.m_wakeAfterBoot = false;
            self.setTextVisible(true);
        }

        const uint16_t *frame = nullptr;
        if (AnimationManager::instance().takeFrame(frame)) {
            self.m_dscIdx ^= 1;
            self.m_dsc[self.m_dscIdx].data = reinterpret_cast<const uint8_t *>(frame);
            lv_image_set_src(self.m_bg, &self.m_dsc[self.m_dscIdx]);
        }

        const uint32_t now = millis();
        const bool dark = AppState::system().presence == Presence::Sleep && DisplayManager::instance().backlightOff();
        if (!dark && now - self.m_lastRefresh >= kRefreshMs) self.refresh(now);

        lv_timer_handler();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

}  // namespace af
