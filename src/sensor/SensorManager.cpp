/**
 * @file SensorManager.cpp
 * @brief DHT20 驱动与采集任务
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * 协议（DHT20 数据手册）：上电 100ms 后读状态字，(status & 0x18) != 0x18 时初始化 0x1B/0x1C/0x1E 寄存器；
 * 测量命令 0xAC 0x33 0x00，等待 80ms 后读 7 字节：状态、湿度 20bit、温度 20bit、CRC8（多项式 0x31，初值 0xFF）。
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
constexpr uint8_t kAddr = 0x38;
constexpr int kFailThreshold = 3;       // 连续失败次数达到后标记异常
constexpr float kMaxJump = 5.0f;        // 相邻采样温度跳变上限

uint8_t crc8(const uint8_t *d, int n) {
    uint8_t crc = 0xFF;
    for (int i = 0; i < n; ++i) {
        crc ^= d[i];
        for (int b = 0; b < 8; ++b) crc = (crc & 0x80) ? uint8_t((crc << 1) ^ 0x31) : uint8_t(crc << 1);
    }
    return crc;
}

bool readStatus(uint8_t &st) {
    Wire.beginTransmission(kAddr);
    Wire.write(0x71);
    if (Wire.endTransmission() != 0) return false;
    if (Wire.requestFrom(kAddr, uint8_t(1)) != 1) return false;
    st = Wire.read();
    return true;
}

void resetRegister(uint8_t reg) {
    Wire.beginTransmission(kAddr);
    Wire.write(reg);
    Wire.write(0x00);
    Wire.write(0x00);
    Wire.endTransmission();
    delay(5);
    uint8_t v[3] = {0};
    if (Wire.requestFrom(kAddr, uint8_t(3)) == 3) {
        for (auto &b : v) b = Wire.read();
    }
    delay(10);
    Wire.beginTransmission(kAddr);
    Wire.write(uint8_t(0xB0 | reg));
    Wire.write(v[1]);
    Wire.write(v[2]);
    Wire.endTransmission();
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
    if (!m_chipReady) log_w("[sensor] DHT20 not responding");
}

bool SensorManager::initChip() {
    uint8_t st = 0;
    if (!readStatus(st)) return false;
    if ((st & 0x18) != 0x18) {
        resetRegister(0x1B);
        resetRegister(0x1C);
        resetRegister(0x1E);
        delay(10);
    }
    return true;
}

bool SensorManager::readRaw(float &temp, float &hum) {
    Wire.beginTransmission(kAddr);
    Wire.write(0xAC);
    Wire.write(0x33);
    Wire.write(0x00);
    if (Wire.endTransmission() != 0) return false;
    vTaskDelay(pdMS_TO_TICKS(80));

    uint8_t d[7];
    for (int retry = 0; retry < 3; ++retry) {
        if (Wire.requestFrom(kAddr, uint8_t(7)) != 7) return false;
        for (auto &b : d) b = Wire.read();
        if (!(d[0] & 0x80)) break;           // 忙位清零 = 测量完成
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (d[0] & 0x80) return false;
    if (crc8(d, 6) != d[6]) return false;

    const uint32_t rawH = (uint32_t(d[1]) << 12) | (uint32_t(d[2]) << 4) | (d[3] >> 4);
    const uint32_t rawT = (uint32_t(d[3] & 0x0F) << 16) | (uint32_t(d[4]) << 8) | d[5];
    hum = rawH * 100.0f / 1048576.0f;
    temp = rawT * 200.0f / 1048576.0f - 50.0f;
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
            if (!snap.error) log_w("[sensor] DHT20 error");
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
