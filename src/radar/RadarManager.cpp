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

constexpr uint32_t kNoDataReopenMs = 5000;   // 无有效数据多久后重开串口 / 切换波特率
constexpr uint32_t kOkTimeoutMs = 3000;      // 多久无数据视为通信异常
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
    // 尝试开启工程模式（输出能量信息）：使能配置 -> 开启工程模式 -> 结束配置。模块不支持时忽略。
    const uint8_t enable[2] = {0x01, 0x00};
    sendCommand(0x00FF, enable, 2);
    delay(50);
    sendCommand(0x0062, nullptr, 0);
    delay(50);
    sendCommand(0x00FE, nullptr, 0);
    log_i("[radar] uart open @%u", (unsigned)m_baud);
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
    // ---- 二进制帧 ----
    static const uint8_t kHead[4] = {0xF4, 0xF3, 0xF2, 0xF1};
    if (!m_inBinary) {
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
    // LD2410 系列：d[0] 类型（0x01 工程 / 0x02 基础），d[1] = 0xAA
    if (len < 11 || d[1] != 0xAA) return;
    const uint8_t state = d[2];             // 0 无人 / 1 运动 / 2 静止 / 3 运动+静止
    const int moveDist = d[3] | (d[4] << 8);
    const int moveEnergy = d[5];
    const int stillDist = d[6] | (d[7] << 8);
    const int stillEnergy = d[8];
    const bool moving = state == 1 || state == 3;
    const bool present = state != 0;
    const int distCm = moving ? moveDist : stillDist;
    m_asciiMode = false;
    onTarget(present, distCm / 100.0f, moveEnergy, stillEnergy, moving);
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
    m_lastValidMs = now;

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
        // 通信异常自动恢复：长时间无有效数据时切换波特率重开串口
        const uint32_t ref = self.m_lastValidMs > self.m_openMs ? self.m_lastValidMs : self.m_openMs;
        if (now - ref > kNoDataReopenMs) {
            if (self.m_lastValidMs) log_w("[radar] no data, reopen uart");
            self.m_baud = self.m_baud == 115200 ? 256000 : 115200;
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
