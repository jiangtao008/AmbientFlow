/**
 * @file TimeManager.cpp
 * @brief NTP 校时实现：SNTP 默认每小时自动校时，网络断开时继续使用本地系统时间
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "net/TimeManager.h"
#include <esp_sntp.h>
#include "AppState.h"

namespace af {

namespace {
constexpr time_t kValidEpoch = 1704067200;  // 2024-01-01，之前的时间视为未同步
volatile time_t g_lastSync = 0;
}  // namespace

TimeManager &TimeManager::instance() {
    static TimeManager s;
    return s;
}

void TimeManager::onSync(struct timeval *tv) {
    g_lastSync = tv ? tv->tv_sec : ::time(nullptr);
    log_i("[time] ntp synced");
}

void TimeManager::configure(const char *tz, const char *ntp) {
    if (strcmp(tz, m_tz) == 0 && strcmp(ntp, m_ntp) == 0) return;
    strlcpy(m_tz, tz, sizeof(m_tz));
    strlcpy(m_ntp, ntp, sizeof(m_ntp));
    sntp_set_time_sync_notification_cb(&TimeManager::onSync);
    // 备用服务器：国家授时中心、pool
    configTzTime(m_tz, m_ntp, "ntp.ntsc.ac.cn", "pool.ntp.org");
    log_i("[time] tz=%s ntp=%s", m_tz, m_ntp);
}

void TimeManager::tick() {
    TimeSnapshot s;
    s.lastSync = g_lastSync;
    s.synced = s.lastSync != 0 && ::time(nullptr) > kValidEpoch;
    AppState::setTime(s);
}

bool TimeManager::now(struct tm &out) {
    const time_t t = ::time(nullptr);
    localtime_r(&t, &out);
    return AppState::time().synced;
}

}  // namespace af
