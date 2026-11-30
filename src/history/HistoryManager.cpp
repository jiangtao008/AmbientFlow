/**
 * @file HistoryManager.cpp
 * @brief 当日曲线数据实现（RAM 固定缓冲区，重启丢失）
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "history/HistoryManager.h"
#include <math.h>
#include "AppState.h"

namespace af {

HistoryManager &HistoryManager::instance() {
    static HistoryManager s;
    return s;
}

void HistoryManager::begin() {
    m_lock = xSemaphoreCreateMutex();
    clearLocked(-1);
}

void HistoryManager::clearLocked(int dayKey) {
    memset(m_tSum, 0, sizeof(m_tSum));
    memset(m_hSum, 0, sizeof(m_hSum));
    memset(m_count, 0, sizeof(m_count));
    m_dayKey = dayKey;
    m_lastBucket = -1;
    m_hasStats = false;
    m_version = m_version + 1;
}

void HistoryManager::checkDay(const struct tm &local) {
    const int key = (local.tm_year + 1900) * 1000 + local.tm_yday;
    LockGuard g(m_lock);
    if (key != m_dayKey) {
        if (m_dayKey >= 0) log_i("[history] new day, clear curve");
        clearLocked(key);
    }
}

void HistoryManager::addSample(const struct tm &local, float temp, float hum) {
    checkDay(local);
    const int bucket = (local.tm_hour * 60 + local.tm_min) / kBucketMinutes;
    if (bucket < 0 || bucket >= kBucketCount) return;
    LockGuard g(m_lock);
    m_tSum[bucket] += temp;
    m_hSum[bucket] += hum;
    m_count[bucket]++;
    m_lastBucket = bucket;
    if (!m_hasStats) {
        m_tMin = m_tMax = temp;
        m_hMin = m_hMax = hum;
        m_hasStats = true;
    } else {
        m_tMin = fminf(m_tMin, temp);
        m_tMax = fmaxf(m_tMax, temp);
        m_hMin = fminf(m_hMin, hum);
        m_hMax = fmaxf(m_hMax, hum);
    }
    m_version = m_version + 1;
}

void HistoryManager::snapshot(CurveData &out) {
    LockGuard g(m_lock);
    for (int i = 0; i < kBucketCount; ++i) {
        if (m_count[i]) {
            out.temp[i] = m_tSum[i] / m_count[i];
            out.hum[i] = m_hSum[i] / m_count[i];
        } else {
            out.temp[i] = NAN;
            out.hum[i] = NAN;
        }
    }
    out.lastBucket = m_lastBucket;
    out.hasData = m_hasStats;
    out.tMin = m_tMin;
    out.tMax = m_tMax;
    out.hMin = m_hMin;
    out.hMax = m_hMax;
    out.version = m_version;
}

}  // namespace af
