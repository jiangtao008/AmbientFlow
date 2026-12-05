/**
 * @file SensorManager.cpp
 * @brief SHT40 驱动与采集任务
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * 协议（SHT40 数据手册）：I2C 地址 0x44；软复位 0x94；单次高精度测量命令 0xFD，
 * 等待约 10ms 后读 6 字节：温度 2B + CRC8 + 湿度 2B + CRC8（多项式 0x31，初值 0xFF）。
 * 温度 T = -45 + 175 * S_T / 65535；湿度 RH = -6 + 125 * S_RH / 65535（截到 0~100）。
 */
#include "sensor/SensorManager.h"
#include <Wire.h>
#include <math.h>
#include <time.h>
#include "AppState.h"
#include "config/ConfigManager.h"
#include "history/HistoryManager.h"
#include "pins.h"

namespace af {

namespace {
constexpr uint8_t kAddr = 0x44;        // SHT40 默认 I2C 地址（ADDR 接地；接 VDD 时为 0x45）
constexpr int kFailThreshold = 3;       // 连续失败次数达到后标记异常
constexpr float kMaxJump = 5.0f;        // 相邻采样温度跳变上限

uint8_t crc8(const uint8_t *d, int n) {   // SHT40：多项式 0x31，初值 0xFF
    uint8_t crc = 0xFF;
    for (int i = 0; i < n; ++i) {
        crc ^= d[i];
        for (int b = 0; b < 8; ++b) crc = (crc & 0x80) ? uint8_t((crc << 1) ^ 0x31) : uint8_t(crc << 1);
    }
    return crc;
}
}  // namespace

SensorManager &SensorManager::instance() {
    static SensorManager s;
    return s;
}

void SensorManager::begin() {
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);
    Wire.setTimeOut(50);
    delay(100);
    m_chipReady = initChip();
    if (!m_chipReady) log_w("[sensor] SHT40 not responding");
}

bool SensorManager::initChip() {
    // SHT40 无需寄存器初始化，软复位确认在线即可；复位后需约 1ms 恢复
    Wire.beginTransmission(kAddr);
    Wire.write(0x94);
    const bool ack = (Wire.endTransmission() == 0);
    if (ack) delay(1);
    return ack;
}

bool SensorManager::readRaw(float &temp, float &hum) {
    Wire.beginTransmission(kAddr);
    Wire.write(0xFD);                      // 高精度单次测量（温 + 湿）
    if (Wire.endTransmission() != 0) return false;
    vTaskDelay(pdMS_TO_TICKS(10));         // 高精度典型 8.2ms，留余量

    uint8_t d[6];
    if (Wire.requestFrom(kAddr, uint8_t(6)) != 6) return false;
    for (auto &b : d) b = Wire.read();
    if (crc8(d, 2) != d[2]) return false;      // 温度 CRC
    if (crc8(d + 3, 2) != d[5]) return false;  // 湿度 CRC

    const uint16_t rawT = (uint16_t(d[0]) << 8) | d[1];
    const uint16_t rawH = (uint16_t(d[3]) << 8) | d[4];
    temp = -45.0f + 175.0f * rawT / 65535.0f;
    hum = -6.0f + 125.0f * rawH / 65535.0f;
    if (hum > 100.0f) hum = 100.0f;
    else if (hum < 0.0f) hum = 0.0f;
    return true;
}

void SensorManager::sampleOnce() {
    if (!m_chipReady) m_chipReady = initChip();

    float t = 0, h = 0;
    bool ok = m_chipReady && readRaw(t, h);
    // 物理范围过滤
    if (ok && (t < -40 || t > 85 || h < 0 || h > 100 || isnan(t) || isnan(h))) ok = false;
    // 跳变过滤：单次大跳变先暂存，连续两次接近才接受（真实环境变化）
    if (ok && m_hasRaw && fabsf(t - m_lastTemp) > kMaxJump) {
        if (!isnan(m_pendingTemp) && fabsf(t - m_pendingTemp) < 1.0f) {
            m_pendingTemp = NAN;
        } else {
            m_pendingTemp = t;
            ok = false;
        }
    }

    SensorSnapshot snap = AppState::sensor();
    if (ok) {
        m_failCount = 0;
        m_hasRaw = true;
        m_lastTemp = t;
        m_pendingTemp = NAN;
        const AppConfig cfg = ConfigManager::instance().get();
        snap.temp = t + cfg.tempOffset;
        snap.hum = constrain(h + cfg.humOffset, 0.0f, 100.0f);
        snap.hasValue = true;
        snap.error = false;
        snap.lastOkMs = millis();
    } else {
        if (++m_failCount >= kFailThreshold) {
            if (!snap.error) log_w("[sensor] SHT40 error");
            snap.error = true;
            m_chipReady = false;     // 下次重新初始化
        }
    }
    AppState::setSensor(snap);

    // 当日曲线：时间未同步时不写入
    if (AppState::time().synced) {
        time_t now = ::time(nullptr);
        struct tm local;
        localtime_r(&now, &local);
        if (ok) HistoryManager::instance().addSample(local, snap.temp, snap.hum);
        else HistoryManager::instance().checkDay(local);
    }
}

void SensorManager::task(void *) {
    auto &self = instance();
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        self.sampleOnce();
        vTaskDelayUntil(&last, pdMS_TO_TICKS(kSensorIntervalMs));
    }
}

}  // namespace af
