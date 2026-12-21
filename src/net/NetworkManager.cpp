/**
 * @file NetworkManager.cpp
 * @brief Wi-Fi 自动重连（指数退避，最长 60 秒）与 NetworkTask 主循环
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "net/NetworkManager.h"
#include <WiFi.h>
#include "AppState.h"
#include "config/ConfigManager.h"
#include "net/TimeManager.h"
#include "net/weather/WeatherService.h"
#include "net/MqttManager.h"

namespace af {

namespace {
constexpr uint32_t kMaxBackoffMs = 60 * 1000;
}

NetworkManager &NetworkManager::instance() {
    static NetworkManager s;
    return s;
}

void NetworkManager::begin() {
    WiFi.persistent(false);       // 凭据由 ConfigManager 保存，避免 SDK 重复写 Flash
    WiFi.setAutoReconnect(false); // 重连由本模块按退避策略处理
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    NetSnapshot s;
    strlcpy(s.mac, WiFi.macAddress().c_str(), sizeof(s.mac));
    AppState::setNet(s);
}

void NetworkManager::connect(const char *ssid, const char *pass) {
    strlcpy(m_ssid, ssid, sizeof(m_ssid));
    strlcpy(m_pass, pass, sizeof(m_pass));
    if (!ssid[0]) return;
    log_i("[net] connecting to %s", ssid);
    WiFi.disconnect(false, false);
    WiFi.begin(ssid, pass[0] ? pass : nullptr);
    // 给本次连接留 15 秒，再叠加退避间隔
    m_retryAt = millis() + 15000 + m_backoffMs;
}

void NetworkManager::updateSnapshot() {
    NetSnapshot s = AppState::net();
    s.connected = WiFi.status() == WL_CONNECTED;
    if (s.connected) {
        strlcpy(s.ssid, WiFi.SSID().c_str(), sizeof(s.ssid));
        strlcpy(s.ip, WiFi.localIP().toString().c_str(), sizeof(s.ip));
        s.rssi = WiFi.RSSI();
    } else {
        s.ssid[0] = '\0';
        s.ip[0] = '\0';
        s.rssi = 0;
    }
    AppState::setNet(s);
}

void NetworkManager::loopOnce() {
    auto &cm = ConfigManager::instance();
    const AppConfig cfg = cm.get();

    // 时区与 NTP 配置随时生效（configTzTime 内部去重）
    TimeManager::instance().configure(cfg.tz, cfg.ntp);
    TimeManager::instance().tick();
    // MQTT 在配置模式中也保持运行（STA 仍连着原网络时），Web 页设备信息可看到实时连接状态
    MqttManager::instance().tick(WiFi.status() == WL_CONNECTED, cfg);

    if (m_paused) {
        updateSnapshot();
        return;
    }

    if (cm.revision() != m_cfgRev) {
        m_cfgRev = cm.revision();
        // 只有天气相关配置变化时才立即重新请求
        char wkey[sizeof(m_weatherKey)];
        snprintf(wkey, sizeof(wkey), "%d|%d|%s|%d|%.4f|%.4f|%s|%s|%u", static_cast<int>(cfg.weatherSource),
                 static_cast<int>(cfg.weatherLoc), cfg.city, cfg.hasLatLon, cfg.lat, cfg.lon, cfg.apiKey(), cfg.qwHost,
                 cfg.weatherInterval);
        if (strcmp(wkey, m_weatherKey) != 0) {
            strlcpy(m_weatherKey, wkey, sizeof(m_weatherKey));
            WeatherService::instance().invalidate();
        }
        const bool same = strcmp(cfg.ssid, m_ssid) == 0 && strcmp(cfg.password, m_pass) == 0;
        if (!same) {
            m_backoffMs = 2000;
            // 配置模式中已用新凭据连上时无需重连
            if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == cfg.ssid) {
                strlcpy(m_ssid, cfg.ssid, sizeof(m_ssid));
                strlcpy(m_pass, cfg.password, sizeof(m_pass));
            } else {
                connect(cfg.ssid, cfg.password);
            }
        }
    }

    const bool connected = WiFi.status() == WL_CONNECTED;
    if (connected) {
        if (!m_wasConnected) log_i("[net] connected, ip %s", WiFi.localIP().toString().c_str());
        m_backoffMs = 2000;
    } else if (m_ssid[0] && static_cast<int32_t>(millis() - m_retryAt) >= 0) {
        // 后台持续重连，不自动进入配置模式（需求 3.7.1）
        connect(m_ssid, m_pass);
        m_backoffMs = std::min(m_backoffMs * 2, kMaxBackoffMs);
    }
    m_wasConnected = connected;
    updateSnapshot();

    WeatherService::instance().tick(connected, cfg);
}

void NetworkManager::task(void *) {
    auto &self = instance();
    for (;;) {
        self.loopOnce();
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

}  // namespace af
