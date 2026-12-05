/**
 * @file DisplayManager.h
 * @brief 双屏 NV3007 驱动：SPI 总线、856x142 逻辑画布、LVGL flush、背光 PWM 与渐变
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * - 两块屏共用 SPI2、DC、RES，各自独立 CS 与背光。
 * - 旋转由 NV3007 MADCTL 完成，CPU 只做按 X 拆分 + 字节序转换。
 * - LVGL flush 回调把区域拆成左屏（x < 428）和右屏（x >= 428）两次 DMA 传输。
 */
#pragma once
#include <Arduino.h>
#include <lvgl.h>
#include <esp_lcd_panel_io.h>
#include <freertos/semphr.h>
#include <atomic>

namespace af {

class DisplayManager {
public:
    static DisplayManager &instance();

    // 初始化 SPI、两块屏、背光（背光保持关闭）
    bool begin();

    // 创建 LVGL display（需在 lv_init 之后、UI 任务中调用）
    lv_display_t *createLvglDisplay();

    // 背光：level 为 0~1 的相对亮度，最终占空比 = level * 用户亮度
    void fadeBacklight(float level, uint32_t durationMs, uint32_t delayMs = 0);
    void setBrightness(uint8_t percent);
    float backlightLevel() const { return m_level.load(); }
    bool backlightOff() const { return m_level.load() <= 0.001f && m_target <= 0.001f; }

    // 每 10ms 调用一次，推进背光渐变
    void tick();

private:
    DisplayManager() = default;

    struct Panel {
        esp_lcd_panel_io_handle_t io = nullptr;
        int xOffset = 0;
        int yOffset = 0;
        int blChannel = 0;
    };

    void initPanel(Panel &p, uint8_t madctl);
    void clearPanel(Panel &p);
    void sendWindow(Panel &p, int x0, int y0, int x1, int y1);
    void writePwm(float level);

    static void flushCb(lv_display_t *disp, const lv_area_t *area, uint8_t *px);
    static bool onTransDone(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *edata, void *ctx);

    Panel m_panels[2];
    lv_display_t *m_disp = nullptr;
    uint8_t *m_lvBuf = nullptr;

    // DMA 发送缓冲：按顺序轮转，信号量记录空闲数量
    // 每块与 LVGL 缓冲同尺寸（kCanvasW * kLvglBufLines * 2），2 块即可安全流水
    static constexpr int kTxSlots = 2;
    uint16_t *m_tx[kTxSlots] = {nullptr};
    int m_txNext = 0;
    SemaphoreHandle_t m_txFree = nullptr;

    // 背光渐变（ease-in-out）
    std::atomic<float> m_level{0.0f};
    float    m_from = 0;
    float    m_target = 0;
    uint32_t m_fadeStart = 0;
    uint32_t m_fadeDur = 0;
    uint8_t  m_brightness = 80;
    portMUX_TYPE m_mux = portMUX_INITIALIZER_UNLOCKED;
};

}  // namespace af
