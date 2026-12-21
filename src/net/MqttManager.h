/**
 * @file MqttManager.h
 * @brief MQTT 推送：定时把室内温湿度与天气以 JSON 发布到配置的主题，并发布 Home Assistant 自动发现消息
 * @author Ambient Flow
 * @date 2026-12-01
 *
 * - 客户端使用 Arduino 核心自带的 ESP-IDF esp-mqtt（自带任务与自动重连），只支持 mqtt://、无认证。
 * - tick() 只在 NetworkTask 中调用；esp-mqtt 事件回调运行在 MQTT 任务中，只改原子状态标志。
 * - 方案与数据格式见 aidlc-docs/MQTT推送方案.md。
 */
#pragma once
#include <Arduino.h>
#include <atomic>
#include "config/ConfigManager.h"

struct esp_mqtt_client;

namespace af {

enum class MqttState : uint8_t { Disabled = 0, Connecting, Connected, Error };

class MqttManager {
public:
    static MqttManager &instance();

    // NetworkTask 每秒调用；wifiConnected 为 STA 是否已连网
    void tick(bool wifiConnected, const AppConfig &cfg);

    MqttState state() const { return m_state.load(); }
    static const char *stateKey(MqttState s);   // disabled / connecting / connected / error

private:
    MqttManager() = default;
    void start(const AppConfig &cfg);
    void stop();
    void onConnected(const AppConfig &cfg);
    void publishState(const AppConfig &cfg);
    void publishDiscovery(const AppConfig &cfg, bool remove);
    static void onEvent(void *arg, const char *base, int32_t id, void *data);

    esp_mqtt_client *m_client = nullptr;
    std::atomic<MqttState> m_state{MqttState::Disabled};
    std::atomic<bool> m_justConnected{false};
    char     m_key[220] = "";        // 当前客户端使用的连接参数，变化时重建
    char     m_devId[16] = "";       // af_ + MAC 12 位十六进制，HA unique_id 前缀
    char     m_clientId[24] = "";
    char     m_availTopic[48] = "";  // ambientflow/<MAC>/availability
    uint32_t m_nextPubMs = 0;
};

}  // namespace af
