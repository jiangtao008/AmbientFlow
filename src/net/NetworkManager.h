/**
 * @file NetworkManager.h
 * @brief Wi-Fi STA 管理与自动重连、网络状态快照；NetworkTask 同时驱动 NTP、天气与 MQTT 推送（需求 5.1）
 * @author Ambient Flow
 * @date 2026-11-30
 */
#pragma once
#include <Arduino.h>

namespace af {

class NetworkManager {
public:
    static NetworkManager &instance();
    void begin();
    static void task(void *arg);

    // 配置模式期间暂停 STA 管理与天气请求
    void setPaused(bool paused) { m_paused = paused; }

private:
    NetworkManager() = default;
    void loopOnce();
    void connect(const char *ssid, const char *pass);
    void updateSnapshot();

    volatile bool m_paused = false;
    uint32_t m_cfgRev = UINT32_MAX;
    char     m_ssid[33] = "";
    char     m_pass[65] = "";
    uint32_t m_retryAt = 0;
    uint32_t m_backoffMs = 2000;
    bool     m_wasConnected = false;
    char     m_weatherKey[320] = "";
};

}  // namespace af
