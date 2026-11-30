/**
 * @file SensorManager.h
 * @brief DHT20 温湿度采集：I2C 驱动、CRC 校验、异常过滤、偏移补偿（需求 2.3）
 * @author Ambient Flow
 * @date 2026-11-30
 */
#pragma once
#include <Arduino.h>

namespace af {

class SensorManager {
public:
    static SensorManager &instance();
    void begin();
    // SensorTask 入口：每 kSensorIntervalMs 采集一次
    static void task(void *arg);

private:
    SensorManager() = default;
    bool initChip();
    bool readRaw(float &temp, float &hum);
    void sampleOnce();

    bool  m_chipReady = false;
    int   m_failCount = 0;
    bool  m_hasRaw = false;
    float m_lastTemp = 0;          // 最近一次接受的原始温度（未补偿）
    float m_pendingTemp = NAN;     // 跳变待确认值
};

}  // namespace af
