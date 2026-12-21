/**
 * @file MqttManager.cpp
 * @brief MQTT 推送与 Home Assistant 自动发现实现
 * @author Ambient Flow
 * @date 2026-12-01
 */
#include "net/MqttManager.h"
#include <ArduinoJson.h>
#include <esp_mac.h>
#include <mqtt_client.h>
#include "AppState.h"

namespace af {
namespace {
constexpr int kKeepAliveSec = 30;
constexpr int kBufferSize = 1536;            // 发现消息约 500 字节，留足余量
constexpr const char *kHaPrefix = "homeassistant";
const char *const kCondKeys[] = {"sunny", "cloudy", "overcast", "lightRain", "rain", "heavyRain", "storm", "snow", "fog"};

// Home Assistant 传感器定义：值模板从推送的 JSON 中取字段，对应节为 null 时返回 none（HA 显示为未知）
struct HaEntity {
    const char *key;
    const char *name;
    const char *tpl;
    const char *unit;       // nullptr 表示文本传感器
    const char *devClass;
    const char *icon;
};
const HaEntity kHaEntities[] = {
    {"indoor_temp", "Indoor Temperature", "{{ value_json.indoor.temp if value_json.indoor else none }}", "\xC2\xB0" "C", "temperature", nullptr},
    {"indoor_hum", "Indoor Humidity", "{{ value_json.indoor.hum if value_json.indoor else none }}", "%", "humidity", nullptr},
    {"outdoor_temp", "Outdoor Temperature", "{{ value_json.weather.temp if value_json.weather else none }}", "\xC2\xB0" "C", "temperature", nullptr},
    {"outdoor_hum", "Outdoor Humidity", "{{ value_json.weather.hum if value_json.weather else none }}", "%", "humidity", nullptr},
    {"temp_high", "Today High", "{{ value_json.weather.hi if value_json.weather else none }}", "\xC2\xB0" "C", "temperature", nullptr},
    {"temp_low", "Today Low", "{{ value_json.weather.lo if value_json.weather else none }}", "\xC2\xB0" "C", "temperature", nullptr},
    {"weather", "Weather", "{{ value_json.weather.cond if value_json.weather else none }}", nullptr, nullptr, "mdi:weather-partly-cloudy"},
    {"wind_power", "Wind Power", "{{ value_json.weather.windPower if value_json.weather else none }}", nullptr, nullptr, "mdi:weather-windy"},
};
}  // namespace

MqttManager &MqttManager::instance() {
    static MqttManager s;
    return s;
}

const char *MqttManager::stateKey(MqttState s) {
    switch (s) {
        case MqttState::Connecting: return "connecting";
        case MqttState::Connected: return "connected";
        case MqttState::Error: return "error";
        default: return "disabled";
    }
}

void MqttManager::onEvent(void *arg, const char *, int32_t id, void *) {
    auto *self = static_cast<MqttManager *>(arg);
    switch (static_cast<esp_mqtt_event_id_t>(id)) {
        case MQTT_EVENT_BEFORE_CONNECT: self->m_state = MqttState::Connecting; break;
        case MQTT_EVENT_CONNECTED:
            self->m_state = MqttState::Connected;
            self->m_justConnected = true;
            break;
        case MQTT_EVENT_DISCONNECTED:
        case MQTT_EVENT_ERROR: self->m_state = MqttState::Error; break;
        default: break;
    }
}

void MqttManager::start(const AppConfig &cfg) {
    esp_mqtt_client_config_t mc = {};
    mc.host = cfg.mqttHost;
    mc.port = cfg.mqttPort;
    mc.transport = MQTT_TRANSPORT_OVER_TCP;
    mc.client_id = m_clientId;
    mc.keepalive = kKeepAliveSec;
    mc.buffer_size = kBufferSize;
    // 遗嘱：异常断开时由服务器把可用性改为 offline（HA 据此显示设备离线）
    mc.lwt_topic = m_availTopic;
    mc.lwt_msg = "offline";
    mc.lwt_qos = 1;
    mc.lwt_retain = 1;
    m_client = esp_mqtt_client_init(&mc);   // 配置中的字符串由 esp-mqtt 内部复制
    if (!m_client) {
        m_state = MqttState::Error;
        log_e("[mqtt] client init failed");
        return;
    }
    esp_mqtt_client_register_event(m_client, MQTT_EVENT_ANY, &MqttManager::onEvent, this);
    m_justConnected = false;
    m_state = MqttState::Connecting;
    if (esp_mqtt_client_start(m_client) != ESP_OK) {
        m_state = MqttState::Error;
        log_e("[mqtt] client start failed");
    }
    log_i("[mqtt] start %s:%u", cfg.mqttHost, cfg.mqttPort);
}

void MqttManager::stop() {
    if (!m_client) return;
    // 主动断开不会触发遗嘱，先自行发布 offline
    if (m_state == MqttState::Connected) esp_mqtt_client_publish(m_client, m_availTopic, "offline", 0, 0, 1);
    esp_mqtt_client_destroy(m_client);
    m_client = nullptr;
    m_key[0] = '\0';
    m_justConnected = false;
    m_state = MqttState::Disabled;
    log_i("[mqtt] stop");
}

void MqttManager::tick(bool wifiConnected, const AppConfig &cfg) {
    if (!m_devId[0]) {
        uint8_t mac[6];
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
        snprintf(m_devId, sizeof(m_devId), "af_%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        snprintf(m_clientId, sizeof(m_clientId), "AmbientFlow-%02X%02X", mac[4], mac[5]);
        snprintf(m_availTopic, sizeof(m_availTopic), "ambientflow/%s/availability", m_devId + 3);
    }
    const bool want = cfg.mqttEnabled && cfg.mqttHost[0] && cfg.mqttTopic[0] && wifiConnected;
    // 连接参数、主题、自动发现开关、设备名任一变化都重建客户端，连上后重新发布发现消息
    char key[sizeof(m_key)];
    snprintf(key, sizeof(key), "%s|%u|%s|%d|%s", cfg.mqttHost, cfg.mqttPort, cfg.mqttTopic, cfg.haDiscovery ? 1 : 0,
             cfg.deviceName);
    if (m_client && (!want || strcmp(key, m_key) != 0)) stop();
    if (!want) {
        m_state = cfg.mqttEnabled ? MqttState::Connecting : MqttState::Disabled;   // 已启用但 Wi-Fi 未连上时显示连接中
        return;
    }
    if (!m_client) {
        start(cfg);
        strlcpy(m_key, key, sizeof(m_key));
        return;
    }
    if (m_state != MqttState::Connected) return;
    const uint32_t now = millis();
    if (m_justConnected.exchange(false)) {
        onConnected(cfg);
        m_nextPubMs = now;
    }
    if (static_cast<int32_t>(now - m_nextPubMs) >= 0) {
        publishState(cfg);
        m_nextPubMs = now + cfg.mqttInterval * 1000UL;
    } else if (m_nextPubMs - now > cfg.mqttInterval * 1000UL) {
        m_nextPubMs = now + cfg.mqttInterval * 1000UL;   // 间隔改小后不必等完旧间隔
    }
}

void MqttManager::onConnected(const AppConfig &cfg) {
    esp_mqtt_client_publish(m_client, m_availTopic, "online", 0, 1, 1);
    // 关闭自动发现时发布空的保留消息，删除 HA 中之前创建的传感器
    publishDiscovery(cfg, !cfg.haDiscovery);
    log_i("[mqtt] connected, discovery %s", cfg.haDiscovery ? "on" : "off");
}

void MqttManager::publishDiscovery(const AppConfig &cfg, bool remove) {
    char topic[96];
    char payload[kBufferSize - 160];
    for (const HaEntity &e : kHaEntities) {
        snprintf(topic, sizeof(topic), "%s/sensor/%s/%s/config", kHaPrefix, m_devId, e.key);
        if (remove) {
            esp_mqtt_client_publish(m_client, topic, "", 0, 1, 1);
            continue;
        }
        JsonDocument doc;
        doc["name"] = e.name;
        doc["uniq_id"] = String(m_devId) + "_" + e.key;
        doc["stat_t"] = cfg.mqttTopic;
        doc["val_tpl"] = e.tpl;
        if (e.unit) {
            doc["unit_of_meas"] = e.unit;
            doc["stat_cla"] = "measurement";
        }
        if (e.devClass) doc["dev_cla"] = e.devClass;
        if (e.icon) doc["ic"] = e.icon;
        doc["avty_t"] = m_availTopic;
        JsonObject dev = doc["dev"].to<JsonObject>();
        dev["ids"].to<JsonArray>().add(m_devId);
        dev["name"] = cfg.deviceName;
        dev["mf"] = "Ambient Flow";
        dev["mdl"] = "AmbientFlow";
        dev["sw"] = AF_FIRMWARE_VERSION;
        const size_t n = serializeJson(doc, payload, sizeof(payload));
        if (n == 0 || n >= sizeof(payload) - 1) {
            log_w("[mqtt] discovery payload too large: %s", e.key);
            continue;
        }
        esp_mqtt_client_publish(m_client, topic, payload, static_cast<int>(n), 1, 1);
    }
}

void MqttManager::publishState(const AppConfig &cfg) {
    const SensorSnapshot s = AppState::sensor();
    const WeatherSnapshot w = AppState::weather();
    const bool hasIndoor = s.hasValue && !s.error;
    const bool hasWeather = w.valid && w.configured;
    if (!hasIndoor && !hasWeather) return;   // 都没有数据时不推送

    JsonDocument doc;
    doc["device"] = cfg.deviceName;
    const TimeSnapshot ts = AppState::time();
    if (ts.synced) doc["ts"] = static_cast<int64_t>(::time(nullptr));
    else doc["ts"] = nullptr;
    if (hasIndoor) {
        JsonObject in = doc["indoor"].to<JsonObject>();
        in["temp"] = serialized(String(s.temp, 1));
        in["hum"] = serialized(String(s.hum, 1));
    } else {
        doc["indoor"] = nullptr;
    }
    if (hasWeather) {
        JsonObject wo = doc["weather"].to<JsonObject>();
        const auto ci = static_cast<size_t>(w.cond);
        wo["cond"] = ci < sizeof(kCondKeys) / sizeof(kCondKeys[0]) ? kCondKeys[ci] : "cloudy";
        wo["temp"] = serialized(String(w.temp, 1));
        wo["hi"] = serialized(String(w.hi, 1));
        wo["lo"] = serialized(String(w.lo, 1));
        if (w.humidity >= 0) wo["hum"] = w.humidity;
        else wo["hum"] = nullptr;
        wo["windPower"] = w.windPower;
        wo["updatedAt"] = static_cast<int64_t>(w.updatedAt);
    } else {
        doc["weather"] = nullptr;
    }
    char payload[512];
    const size_t n = serializeJson(doc, payload, sizeof(payload));
    if (n == 0 || n >= sizeof(payload) - 1) {
        log_w("[mqtt] state payload too large");
        return;
    }
    if (esp_mqtt_client_publish(m_client, cfg.mqttTopic, payload, static_cast<int>(n), 0, 0) < 0)
        log_w("[mqtt] publish failed");
}

}  // namespace af
