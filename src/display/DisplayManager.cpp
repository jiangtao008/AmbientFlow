/**
 * @file DisplayManager.cpp
 * @brief 双屏 NV3007 驱动实现
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "display/DisplayManager.h"
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include "AppConstants.h"
#include "display/nv3007_init.h"
#include "pins.h"

namespace af {

namespace {
constexpr spi_host_device_t kHost = SPI2_HOST;
// 发送缓冲必须能装下“单个面板在一次 flush 里的最大数据量”。LVGL 局部刷新时，
// 越窄的失效区域会切成越高的条带（max_row = buf_size / stride(w)），
// 单面板最多是整块 LVGL 缓冲（kCanvasW * kLvglBufLines 像素），而不是全宽时的 kPanelW * kLvglBufLines。
constexpr int kTxSlotPixels = kCanvasW * kLvglBufLines;
constexpr int kPwmBits = 10;   // ESP32-S3 LEDC 用 XTAL 40MHz，12bit 上限仅 ~9.8kHz，10bit 才能达到 19kHz
constexpr int kPwmMax = (1 << kPwmBits) - 1;
constexpr int kPwmFreq = 19000;

float easeInOut(float t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    return t < 0.5f ? 2 * t * t : 1 - (-2 * t + 2) * (-2 * t + 2) / 2;
}
}  // namespace

DisplayManager &DisplayManager::instance() {
    static DisplayManager s;
    return s;
}

bool DisplayManager::begin() {
    // 背光先关，避免上电花屏
    m_panels[0].blChannel = 0;
    m_panels[1].blChannel = 1;
    ledcSetup(0, kPwmFreq, kPwmBits);
    ledcSetup(1, kPwmFreq, kPwmBits);
    ledcAttachPin(PIN_LCD_A_BL, 0);
    ledcAttachPin(PIN_LCD_B_BL, 1);
    writePwm(0);

    spi_bus_config_t bus = {};
    bus.mosi_io_num = PIN_LCD_MOSI;
    bus.miso_io_num = -1;
    bus.sclk_io_num = PIN_LCD_SCLK;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = kTxSlotPixels * 2;
    if (spi_bus_initialize(kHost, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
        log_e("[display] spi bus init failed");
        return false;
    }

    m_txFree = xSemaphoreCreateCounting(kTxSlots, kTxSlots);
    for (auto &buf : m_tx) {
        buf = static_cast<uint16_t *>(heap_caps_malloc(kTxSlotPixels * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
        if (!buf) {
            log_e("[display] tx buffer alloc failed");
            return false;
        }
    }

    const int cs[2] = {PIN_LCD_A_CS, PIN_LCD_B_CS};
    for (int i = 0; i < 2; ++i) {
        esp_lcd_panel_io_spi_config_t cfg = {};
        cfg.cs_gpio_num = cs[i];
        cfg.dc_gpio_num = PIN_LCD_DC;
        cfg.spi_mode = 0;
        cfg.pclk_hz = kLcdSpiHz;
        cfg.trans_queue_depth = kTxSlots;
        cfg.on_color_trans_done = &DisplayManager::onTransDone;
        cfg.user_ctx = this;
        cfg.lcd_cmd_bits = 8;
        cfg.lcd_param_bits = 8;
        if (esp_lcd_new_panel_io_spi(reinterpret_cast<esp_lcd_spi_bus_handle_t>(kHost), &cfg, &m_panels[i].io) != ESP_OK) {
            log_e("[display] panel io %d init failed", i);
            return false;
        }
    }

    for (int i = 0; i < 2; ++i) {
        const uint32_t *w = reinterpret_cast<const uint32_t *>(m_panels[i].io);
        log_i("[dbg] io%d=%p w=%08x %08x %08x %08x", i, m_panels[i].io,
              (unsigned)w[0], (unsigned)w[1], (unsigned)w[2], (unsigned)w[3]);
    }

    // 共用 RES：一次硬件复位两块屏
    pinMode(PIN_LCD_RST, OUTPUT);
    digitalWrite(PIN_LCD_RST, HIGH);
    delay(20);
    digitalWrite(PIN_LCD_RST, LOW);
    delay(20);
    digitalWrite(PIN_LCD_RST, HIGH);
    delay(120);

    m_panels[0].xOffset = kPanelAXOffset;
    m_panels[0].yOffset = kPanelAYOffset;
    m_panels[1].xOffset = kPanelBXOffset;
    m_panels[1].yOffset = kPanelBYOffset;
    initPanel(m_panels[0], kPanelAMadctl);
    initPanel(m_panels[1], kPanelBMadctl);
    log_i("[display] dual NV3007 ready, spi %u Hz", (unsigned)kLcdSpiHz);
    return true;
}

void DisplayManager::initPanel(Panel &p, uint8_t madctl) {
    const uint8_t *seq = kNv3007Init;
    const uint8_t *end = kNv3007Init + sizeof(kNv3007Init);
    while (seq < end) {
        const uint8_t cmd = seq[0];
        const uint8_t len = seq[1];
        if (len == kNv3007DelayFlag) {
            delay(seq[2]);
            seq += 3;
            continue;
        }
        esp_lcd_panel_io_tx_param(p.io, cmd, len ? seq + 2 : nullptr, len);
        seq += 2 + len;
    }
    esp_lcd_panel_io_tx_param(p.io, 0x36, &madctl, 1);
    esp_lcd_panel_io_tx_param(p.io, kNv3007Invert ? 0x21 : 0x20, nullptr, 0);
    clearPanel(p);
    esp_lcd_panel_io_tx_param(p.io, 0x29, nullptr, 0);  // DISPON
    delay(20);
}

void DisplayManager::clearPanel(Panel &p) {
    for (int y = 0; y < kPanelH; y += kLvglBufLines) {
        const int rows = std::min(kLvglBufLines, kPanelH - y);
        xSemaphoreTake(m_txFree, portMAX_DELAY);
        uint16_t *buf = m_tx[m_txNext];
        m_txNext = (m_txNext + 1) % kTxSlots;
        memset(buf, 0, kPanelW * rows * 2);
        sendWindow(p, 0, y, kPanelW - 1, y + rows - 1);
        esp_lcd_panel_io_tx_color(p.io, 0x2C, buf, kPanelW * rows * 2);
    }
}

void DisplayManager::sendWindow(Panel &p, int x0, int y0, int x1, int y1) {
    x0 += p.xOffset;
    x1 += p.xOffset;
    y0 += p.yOffset;
    y1 += p.yOffset;
    const uint8_t caset[4] = {uint8_t(x0 >> 8), uint8_t(x0), uint8_t(x1 >> 8), uint8_t(x1)};
    const uint8_t raset[4] = {uint8_t(y0 >> 8), uint8_t(y0), uint8_t(y1 >> 8), uint8_t(y1)};
    esp_lcd_panel_io_tx_param(p.io, 0x2A, caset, 4);
    esp_lcd_panel_io_tx_param(p.io, 0x2B, raset, 4);
}

lv_display_t *DisplayManager::createLvglDisplay() {
    const size_t bytes = kCanvasW * kLvglBufLines * 2;
    m_lvBuf = static_cast<uint8_t *>(heap_caps_aligned_alloc(4, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (!m_lvBuf) {
        log_e("[display] lvgl buffer alloc failed");
        return nullptr;
    }
    m_disp = lv_display_create(kCanvasW, kCanvasH);
    lv_display_set_color_format(m_disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(m_disp, m_lvBuf, nullptr, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(m_disp, &DisplayManager::flushCb);
    lv_display_set_user_data(m_disp, this);
    return m_disp;
}

void DisplayManager::flushCb(lv_display_t *disp, const lv_area_t *area, uint8_t *px) {
    auto *self = static_cast<DisplayManager *>(lv_display_get_user_data(disp));
    const int srcW = lv_area_get_width(area);
    const uint16_t *src = reinterpret_cast<const uint16_t *>(px);

    static int dbgN = 0;
    if (dbgN < 4) {
        const uint32_t *w0 = reinterpret_cast<const uint32_t *>(self->m_panels[0].io);
        const uint32_t *w1 = reinterpret_cast<const uint32_t *>(self->m_panels[1].io);
        log_w("[dbg] flush%d area(%d,%d)-(%d,%d) px=%p io0=%p[%08x %08x %08x] io1=%p[%08x %08x %08x] heap=%u large=%u hwm=%u",
              dbgN++, (int)area->x1, (int)area->y1, (int)area->x2, (int)area->y2, px,
              self->m_panels[0].io, (unsigned)w0[0], (unsigned)w0[1], (unsigned)w0[2],
              self->m_panels[1].io, (unsigned)w1[0], (unsigned)w1[1], (unsigned)w1[2],
              (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
              (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
              (unsigned)uxTaskGetStackHighWaterMark(nullptr));
    }

    for (int i = 0; i < 2; ++i) {
        const int px0 = i * kPanelW;
        const int x1 = std::max<int>(area->x1, px0);
        const int x2 = std::min<int>(area->x2, px0 + kPanelW - 1);
        if (x1 > x2) continue;
        const int w = x2 - x1 + 1;
        const int h = area->y2 - area->y1 + 1;

        xSemaphoreTake(self->m_txFree, portMAX_DELAY);
        uint16_t *dst = self->m_tx[self->m_txNext];
        self->m_txNext = (self->m_txNext + 1) % kTxSlots;

        // 拷贝本屏部分并转为大端 RGB565
        const uint16_t *row = src + (x1 - area->x1);
        uint16_t *out = dst;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const uint16_t c = row[x];
                out[x] = static_cast<uint16_t>((c >> 8) | (c << 8));
            }
            row += srcW;
            out += w;
        }
        Panel &p = self->m_panels[i];
        self->sendWindow(p, x1 - px0, area->y1, x2 - px0, area->y2);
        esp_lcd_panel_io_tx_color(p.io, 0x2C, dst, w * h * 2);
    }
    lv_display_flush_ready(disp);
}

bool IRAM_ATTR DisplayManager::onTransDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *ctx) {
    auto *self = static_cast<DisplayManager *>(ctx);
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(self->m_txFree, &woken);
    return woken == pdTRUE;
}

// ---------------- 背光 ----------------

void DisplayManager::fadeBacklight(float level, uint32_t durationMs, uint32_t delayMs) {
    portENTER_CRITICAL(&m_mux);
    m_from = m_level.load();
    m_target = level;
    m_fadeStart = millis() + delayMs;
    m_fadeDur = durationMs;
    portEXIT_CRITICAL(&m_mux);
}

void DisplayManager::setBrightness(uint8_t percent) {
    m_brightness = static_cast<uint8_t>(constrain(percent, 10, 100));
    writePwm(m_level.load());
}

void DisplayManager::tick() {
    portENTER_CRITICAL(&m_mux);
    const float from = m_from, target = m_target;
    const uint32_t start = m_fadeStart, dur = m_fadeDur;
    portEXIT_CRITICAL(&m_mux);

    const uint32_t now = millis();
    float level;
    if (static_cast<int32_t>(now - start) < 0) {
        level = from;
    } else if (dur == 0 || now - start >= dur) {
        level = target;
    } else {
        level = from + (target - from) * easeInOut(float(now - start) / float(dur));
    }
    if (level != m_level.load()) {
        m_level.store(level);
        writePwm(level);
    }
}

void DisplayManager::writePwm(float level) {
    // 渐变曲线按平方处理（人眼感知更均匀），用户亮度线性缩放
    const float l = constrain(level, 0.0f, 1.0f);
    const uint32_t duty = static_cast<uint32_t>(l * l * (m_brightness / 100.0f) * kPwmMax + 0.5f);
    ledcWrite(0, duty);
    ledcWrite(1, duty);
}

}  // namespace af
