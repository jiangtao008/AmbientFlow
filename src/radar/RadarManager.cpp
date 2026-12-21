/**
 * @file RadarManager.cpp
 * @brief LD2410D 雷达解析与状态估算
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "radar/RadarManager.h"
#include <math.h>
#include "AppState.h"
#include "config/ConfigManager.h"
#include "pins.h"

namespace af {

namespace {
HardwareSerial &uart() { return Serial1; }

constexpr uint32_t kNoDataReopenMs = 5000;   // 无有效数据多久后重开串口
constexpr uint32_t kOkTimeoutMs = 3000;      // 多久无数据视为通信异常
constexpr uint32_t kListenMs = 2000;         // 开串口后先只听多久（不发指令）
constexpr uint32_t kTrendWindowMs = 2000;
constexpr float kTrendSlope = 0.15f;         // m/s，超过视为靠近/远离

int moveThreshold(Sensitivity s) {
    switch (s) {
        case Sensitivity::Low: return 50;
        case Sensitivity::High: return 15;
        default: return 30;
    }
}
}  // namespace

RadarManager &RadarManager::instance() {
    static RadarManager s;
    return s;
}

void RadarManager::begin() { openUart(); }

void RadarManager::openUart() {
    uart().end();
    uart().setRxBufferSize(1024);
    uart().begin(m_baud, SERIAL_8N1, PIN_RADAR_RX, PIN_RADAR_TX);
    m_openMs = millis();
    m_len = 0;
    m_lineLen = 0;
    m_inBinary = false;
    m_inAck = false;
    m_ackLen = 0;
    m_dbgN = 0;
    m_dbgUntil = millis() + kListenMs;   // 先只听 2 秒：不发送任何指令，收到的字节只可能来自雷达
    log_i("[radar] uart open @%u (listen only)", (unsigned)m_baud);
}

// 救援：使能配置 -> 设为正常工作模式（文本上报）-> 结束配置（手册 5.2.2 / 5.2.8 / 5.2.3）
// 模块被留在配置模式（不上报）或工程模式（二进制帧）时，让它回到 distance/OFF 文本输出
void RadarManager::sendRescue() {
    static const uint8_t kEnable[2] = {0x01, 0x00};
    static const uint8_t kNormalMode[6] = {0x00, 0x00, 0x64, 0x00, 0x00, 0x00};
    sendCommand(0x00FF, kEnable, sizeof(kEnable));
    delay(100);
    sendCommand(0x0012, kNormalMode, sizeof(kNormalMode));
    delay(100);
    sendCommand(0x00FE, nullptr, 0);
    log_i("[radar] rescue sent (enable-config, normal-mode, end-config) @%u", (unsigned)m_baud);
}

void RadarManager::sendCommand(uint16_t cmd, const uint8_t *value, uint8_t len) {
    uint8_t f[20];
    int n = 0;
    f[n++] = 0xFD; f[n++] = 0xFC; f[n++] = 0xFB; f[n++] = 0xFA;
    const uint16_t dataLen = 2 + len;
    f[n++] = uint8_t(dataLen); f[n++] = uint8_t(dataLen >> 8);
    f[n++] = uint8_t(cmd); f[n++] = uint8_t(cmd >> 8);
    for (int i = 0; i < len && n < 16; ++i) f[n++] = value[i];
    f[n++] = 0x04; f[n++] = 0x03; f[n++] = 0x02; f[n++] = 0x01;
    uart().write(f, n);
}

void RadarManager::feed(uint8_t b) {
    // 调试：短暂记录原始字节，便于排查波特率/接线
    if (m_dbgN < static_cast<int>(sizeof(m_dbg)) && static_cast<int32_t>(millis() - m_dbgUntil) < 0)
        m_dbg[m_dbgN++] = b;

    // ---- 二进制帧 ----
    static const uint8_t kHead[4] = {0xF4, 0xF3, 0xF2, 0xF1};
    static const uint8_t kAckHead[4] = {0xFD, 0xFC, 0xFB, 0xFA};
    if (!m_inBinary) {
        // 命令应答帧：FD FC FB FA | 长度 | 命令字 | 状态 | 数据 | 04 03 02 01
        if (m_inAck) {
            m_ack[m_ackLen++] = b;
            if (m_ackLen >= 6) {
                const int dataLen = m_ack[4] | (m_ack[5] << 8);
                const int total = 6 + dataLen + 4;
                if (dataLen <= 0 || total > static_cast<int>(sizeof(m_ack))) {
                    m_inAck = false;
                    m_ackLen = 0;
                } else if (m_ackLen == total) {
                    const bool footerOk = m_ack[total - 4] == 0x04 && m_ack[total - 3] == 0x03 &&
                                          m_ack[total - 2] == 0x02 && m_ack[total - 1] == 0x01;
                    if (footerOk && dataLen >= 4) {
                        const uint16_t cmd = m_ack[6] | (m_ack[7] << 8);
                        const uint16_t st = m_ack[8] | (m_ack[9] << 8);
                        log_i("[radar] ack cmd=0x%04X status=0x%04X", cmd, st);
                    } else {
                        log_w("[radar] ack frame bad (footer=%d len=%d)", footerOk, dataLen);
                    }
                    m_inAck = false;
                    m_ackLen = 0;
                }
            }
            return;
        }
        if (m_ackLen < 4) {
            if (b == kAckHead[m_ackLen]) {
                m_ack[m_ackLen++] = b;
                if (m_ackLen == 4) m_inAck = true;
                return;
            }
            m_ackLen = (b == kAckHead[0]) ? 1 : 0;
            if (m_ackLen) {
                m_ack[0] = b;
                return;
            }
        }

        // 帧头匹配（滑动）
        if (m_len < 4) {
            if (b == kHead[m_len]) {
                m_buf[m_len++] = b;
                if (m_len == 4) m_inBinary = true;
                return;
            }
            m_len = (b == kHead[0]) ? 1 : 0;
            if (m_len) {
                m_buf[0] = b;
                return;
            }
        }
    } else {
        m_buf[m_len++] = b;
        if (m_len >= 6) {
            const int dataLen = m_buf[4] | (m_buf[5] << 8);
            const int total = 6 + dataLen + 4;
            if (dataLen <= 0 || total > static_cast<int>(sizeof(m_buf))) {
                m_inBinary = false;
                m_len = 0;
            } else if (m_len == total) {
                if (m_buf[total - 4] == 0xF8 && m_buf[total - 3] == 0xF7 && m_buf[total - 2] == 0xF6 && m_buf[total - 1] == 0xF5) {
                    parseBinary(m_buf + 6, dataLen);
                }
                m_inBinary = false;
                m_len = 0;
            }
        }
        return;
    }

    // ---- ASCII 行 ----
    if (b == '\r' || b == '\n') {
        if (m_lineLen > 0) {
            m_line[m_lineLen] = '\0';
            parseAscii(m_line);
            m_lineLen = 0;
        }
    } else if (b >= 0x20 && b < 0x7F) {
        if (m_lineLen < static_cast<int>(sizeof(m_line)) - 1) m_line[m_lineLen++] = static_cast<char>(b);
        else m_lineLen = 0;
    } else {
        m_lineLen = 0;
    }
}

void RadarManager::parseBinary(const uint8_t *d, int len) {
    // LD2410D 工程模式（手册表 5-7）：检测结果(1B: 0 无人 / 1 有人 / 2 有人静止) | 目标距离(2B, cm)
    // | 16 门运动能量(16×4B) | 16 门微动&静止能量(16×4B)；能量 dB = 10*log10(原始值)，范围 0~95
    if (len < 3) return;
    const uint8_t state = d[0];
    if (state > 2) return;
    const int distCm = d[1] | (d[2] << 8);

    // 取各距离门最大能量，dB 线性映射到 0~100（与灵敏度阈值同一量纲）
    auto maxEnergy = [&](int offset) -> int {
        if (len < offset + kGateN * 4) return 0;
        uint32_t mx = 0;
        for (int g = 0; g < kGateN; ++g) {
            const uint8_t *p = d + offset + g * 4;
            const uint32_t v = p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24);
            if (v > mx) mx = v;
        }
        if (mx == 0) return 0;
        const float db = 10.0f * log10f(static_cast<float>(mx));
        return static_cast<int>(constrain(db / 95.0f * 100.0f, 0.0f, 100.0f));
    };
    const int moveEnergy = maxEnergy(3);
    const int stillEnergy = maxEnergy(3 + kGateN * 4);

    m_asciiMode = false;
    onTarget(state != 0, distCm / 100.0f, moveEnergy, stillEnergy, state == 1);
}

void RadarManager::parseAscii(const char *line) {
    const uint32_t now = millis();
    if (strncmp(line, "distance:", 9) == 0) {
        const int cm = atoi(line + 9);
        if (cm < 0 || cm > 1000) return;
        const float d = cm / 100.0f;
        // 距离变化速度 -> 估算运动能量
        if (m_lastDist >= 0 && now > m_lastDistMs) {
            const float speed = fabsf(d - m_lastDist) / ((now - m_lastDistMs) / 1000.0f);
            m_speedEma += (fminf(speed, 2.0f) - m_speedEma) * 0.3f;
        }
        m_lastDist = d;
        m_lastDistMs = now;
        const int energy = static_cast<int>(constrain(m_speedEma / 0.6f * 100.0f, 0.0f, 100.0f));
        m_asciiMode = true;
        onTarget(true, d, energy, 60, false);
    } else if (strcmp(line, "OFF") == 0) {
        m_asciiMode = true;
        m_lastDist = -1;
        m_speedEma = 0;
        onTarget(false, 0, 0, 0, false);
    } else if (strcmp(line, "ON") == 0) {
        m_asciiMode = true;
        onTarget(true, m_distance, m_moveEnergy, 60, false);
    }
}

void RadarManager::onTarget(bool present, float distanceM, int moveEnergy, int stillEnergy, bool movingFlag) {
    const AppConfig cfg = ConfigManager::instance().get();
    const uint32_t now = millis();
    const bool firstFrame = m_lastValidMs == 0;
    m_lastValidMs = now;
    if (firstFrame) log_i("[radar] first frame parsed, present=%d dist=%.2f", present ? 1 : 0, distanceM);

    if (present && cfg.maxDistance > 0 && distanceM > cfg.maxDistance) present = false;
    m_present = present;
    m_distance = present ? distanceM : 0;
    m_moveEnergy = present ? moveEnergy : 0;
    m_stillEnergy = present ? stillEnergy : 0;
    const int th = moveThreshold(cfg.sensitivity);
    m_moving = present && m_moveEnergy >= th && (movingFlag || m_asciiMode);

    // 距离趋势
    if (!present || distanceM <= 0) {
        m_trendCount = 0;
        m_trend = 0;
        return;
    }
    m_trendT[m_trendHead] = now / 1000.0f;
    m_trendD[m_trendHead] = distanceM;
    m_trendHead = (m_trendHead + 1) % kTrendN;
    if (m_trendCount < kTrendN) ++m_trendCount;

    // 只用窗口内的样本做最小二乘
    float st = 0, sd = 0, stt = 0, std_ = 0;
    int n = 0;
    const float tNow = now / 1000.0f;
    for (int i = 0; i < m_trendCount; ++i) {
        const int k = (m_trendHead - 1 - i + kTrendN) % kTrendN;
        const float t = m_trendT[k] - tNow;
        if (-t * 1000.0f > kTrendWindowMs) break;
        st += t; sd += m_trendD[k]; stt += t * t; std_ += t * m_trendD[k];
        ++n;
    }
    if (n >= 5) {
        const float den = n * stt - st * st;
        if (fabsf(den) > 1e-6f) {
            const float slope = (n * std_ - st * sd) / den;  // m/s，负值为靠近
            if (slope < -kTrendSlope) m_trend = 1;
            else if (slope > kTrendSlope) m_trend = -1;
            else if (fabsf(slope) < kTrendSlope * 0.5f) m_trend = 0;   // 回差
        }
    }
}

void RadarManager::publish() {
    const uint32_t now = millis();
    RadarSnapshot s;
    s.ok = m_lastValidMs && now - m_lastValidMs < kOkTimeoutMs;
    s.present = s.ok && m_present;
    s.moving = s.present && m_moving;
    s.distance = m_distance;
    s.moveEnergy = static_cast<uint8_t>(constrain(m_moveEnergy, 0, 100));
    s.stillEnergy = static_cast<uint8_t>(constrain(m_stillEnergy, 0, 100));
    s.trend = s.present ? m_trend : 0;
    AppState::setRadar(s);
}

void RadarManager::task(void *) {
    auto &self = instance();
    uint32_t lastPublish = 0;
    for (;;) {
        while (uart().available()) self.feed(static_cast<uint8_t>(uart().read()));

        const uint32_t now = millis();
        // 只听窗口结束：打印原始字节样本（窗口内我们没发过任何字节，收到的只可能来自雷达）
        if (self.m_dbgUntil && static_cast<int32_t>(now - self.m_dbgUntil) >= 0) {
            char hx[3 * sizeof(self.m_dbg) + 8];
            int o = 0;
            const int n = self.m_dbgN < static_cast<int>(sizeof(self.m_dbg)) ? self.m_dbgN : static_cast<int>(sizeof(self.m_dbg));
            for (int i = 0; i < n && o < static_cast<int>(sizeof(hx)) - 4; ++i)
                o += snprintf(hx + o, sizeof(hx) - o, "%02X ", self.m_dbg[i]);
            if (o) hx[o - 1] = '\0';
            else hx[0] = '\0';
            log_i("[radar] @%u listen %d bytes: %s", static_cast<unsigned>(self.m_baud), self.m_dbgN,
                  self.m_dbgN ? hx : "(none)");
            // 窗口内没解析出任何有效帧（没字节 / 配置模式 / 工程帧未识别）：发一次救援切回正常文本上报
            const bool noValid = self.m_lastValidMs == 0 || self.m_lastValidMs < self.m_openMs;
            if (noValid && !self.m_rescueSent) {
                self.m_rescueSent = true;
                self.sendRescue();
                delay(100);
                self.m_dbgN = 0;
                self.m_dbgUntil = millis() + kListenMs;   // 再听 2 秒看是否恢复上报
                continue;
            }
            self.m_dbgUntil = 0;
        }
        // 通信异常自动恢复：长时间无有效数据时重开串口（波特率固定 115200）
        const uint32_t ref = self.m_lastValidMs > self.m_openMs ? self.m_lastValidMs : self.m_openMs;
        if (now - ref > kNoDataReopenMs) {
            if (self.m_lastValidMs) log_w("[radar] no data, reopen uart");
            self.openUart();
        }
        if (now - lastPublish >= 100) {
            lastPublish = now;
            self.publish();
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

}  // namespace af
