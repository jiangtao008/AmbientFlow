/**
 * @file HistoryManager.h
 * @brief 当日温湿度聚合（需求 3.3）：按 kBucketMinutes 时间桶求平均，当天最高/最低基于全部原始采样
 * @author Ambient Flow
 * @date 2026-11-30
 */
#pragma once
#include <Arduino.h>
#include <freertos/semphr.h>
#include <time.h>
#include "AppConstants.h"

namespace af {

struct CurveData {
    float   temp[kBucketCount];   // 每桶平均值，无数据为 NAN
    float   hum[kBucketCount];
    int     lastBucket = -1;      // 最新有数据的桶
    bool    hasData = false;
    float   tMin = 0, tMax = 0;   // 原始采样统计
    float   hMin = 0, hMax = 0;
    uint32_t version = 0;         // 数据变化计数
};

class HistoryManager {
public:
    static HistoryManager &instance();
    void begin();

    // 写入一次原始采样（只在时间已同步时调用）
    void addSample(const struct tm &local, float temp, float hum);
    // 跨天检查：本地日期变化时清空
    void checkDay(const struct tm &local);
    void snapshot(CurveData &out);
    uint32_t version() const { return m_version; }

private:
    HistoryManager() = default;
    void clearLocked(int dayKey);

    SemaphoreHandle_t m_lock = nullptr;
    float    m_tSum[kBucketCount];
    float    m_hSum[kBucketCount];
    uint16_t m_count[kBucketCount];
    int      m_dayKey = -1;
    int      m_lastBucket = -1;
    bool     m_hasStats = false;
    float    m_tMin = 0, m_tMax = 0, m_hMin = 0, m_hMax = 0;
    volatile uint32_t m_version = 0;
};

}  // namespace af
