/**
 * @file TimeManager.h
 * @brief NTP 校时、时区管理、本地时间维护（需求 3.1 / 5.2）
 * @author Ambient Flow
 * @date 2026-11-30
 */
#pragma once
#include <Arduino.h>
#include <time.h>

namespace af {

class TimeManager {
public:
    static TimeManager &instance();

    // 设置时区与 NTP 服务器（可重复调用，配置变化时重新生效）
    void configure(const char *tz, const char *ntp);
    // NetworkTask 周期调用：维护同步状态快照
    void tick();
    // 当前本地时间；未同步时返回 false
    static bool now(struct tm &out);

private:
    TimeManager() = default;
    static void onSync(struct timeval *tv);

    char m_tz[48] = "";
    char m_ntp[64] = "";
};

}  // namespace af
