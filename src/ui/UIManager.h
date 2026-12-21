/**
 * @file UIManager.h
 * @brief 页面管理、页面切换与唤醒动效、主题与语言切换、各页面数据刷新（需求 4.3 / 4.5）
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * UITask 是唯一调用 LVGL 的任务。背景艺术帧由 AnimationManager 生成，作为最底层全屏图片显示；
 * 文字与二维码由 LVGL 叠加在上面。
 */
#pragma once
#include <lvgl.h>
#include "AppState.h"
#include "config/ConfigManager.h"
#include "history/HistoryManager.h"
#include "ui/UiWidgets.h"

namespace af {

class UIManager {
public:
    static UIManager &instance();
    static void task(void *arg);

private:
    UIManager() = default;
    void init();
    void build();
    void buildHome(lv_obj_t *p);
    void buildCurve(lv_obj_t *p);
    void buildInfo(lv_obj_t *p);
    void buildProvision(lv_obj_t *p);
    TextItem &reg(TextItem &t);

    void handle(const UiEvent &ev);
    void switchPage(PageId to, bool animate);
    void setTextVisible(bool visible);
    void publishRender();
    void applyLanguage();

    void refresh(uint32_t now);
    void refreshHome(uint32_t now);
    void refreshCurve();
    void refreshInfo();
    void refreshProvision();

    lv_obj_t *pageObj(PageId p);

    lv_obj_t *m_bg = nullptr;
    lv_obj_t *m_fg = nullptr;
    lv_obj_t *m_pages[5] = {nullptr};
    lv_image_dsc_t m_dsc[2];
    int m_dscIdx = 0;

    RenderState m_rs;
    PageId m_page = PageId::Home;
    AppConfig m_cfg;
    uint32_t m_lastRefresh = 0;
    bool m_wakeAfterBoot = false;   // 开机动画期间收到唤醒，结束后再显示文字
    uint32_t m_lastInfo = 0;

    // 所有文字项（语言切换时统一重新套用样式）
    TextItem *m_texts[96];
    int m_textCount = 0;

    // 页面 A
    TextItem hTime, hSec, hAmPm, hDate;
    TextItem hWName, hWTemp, hWRot;
    TextItem hTLabel, hHLabel, hTemp, hHum, hPct, hComfort;
    lv_obj_t *hWIcon = nullptr;
    lv_obj_t *hWifiOff = nullptr;
    // 页面 B
    TextItem cName[2], cVal[2], cHL[2], cAxis[2][5];
    CurveData m_curve;
    // 页面 D
    TextItem iLabel[12], iValue[12];
    // 配置页
    lv_obj_t *pQr[2] = {nullptr, nullptr};
    TextItem pStep1, pSsid, pPassLabel, pPass, pStep2, pUrl, pStatus, pHint;
    char m_qrSsid[33] = "";
    char m_qrPass[9] = "";
};

}  // namespace af
