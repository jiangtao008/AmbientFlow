/**
 * @file ConfigManager.h
 * @brief 配置项定义、默认值、NVS 读写、校验与 JSON 转换（需求 3.8 / 3.9，接口说明第 2 节）
 * @author Ambient Flow
 * @date 2026-11-30
 */
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <freertos/semphr.h>
#include <atomic>
#include "AppConstants.h"

namespace af {

struct AppConfig {
    // Wi-Fi
    char ssid[33]     = "";
    char password[65] = "";
    // 时间
    char tzId[48]     = "Asia/Shanghai";
    char tz[48]       = "CST-8";
    char ntp[64]      = "ntp.aliyun.com";
    bool hour24       = true;
    // 天气
    WeatherSource weatherSource = WeatherSource::Amap;  // 天气平台
    WeatherLoc weatherLoc = WeatherLoc::Ip;  // 位置方式：IP 定位 / 地区名 / 经纬度（须为当前平台支持的方式）
    char  city[97]    = "";      // 地区名，仅 City 模式使用；≤ 48 个字符（UTF-8 最多 4 字节/字符的保守上限内）
    bool  hasLatLon   = false;   // 经纬度，仅 LatLon 模式使用
    float lat         = 0;
    float lon         = 0;
    char  apiKeys[kWeatherSourceCount][65] = {};  // 每个平台各存一份 Key，下标为 WeatherSource
    char  qwHost[64]  = "";      // 和风天气 API Host（控制台-设置中查看）
    uint8_t weatherInterval = 60;  // 分钟：15 / 30 / 60
    const char *apiKey() const { return apiKeys[static_cast<size_t>(weatherSource) % kWeatherSourceCount]; }
    // MQTT 推送（无认证、mqtt://）
    bool     mqttEnabled  = false;
    char     mqttHost[64] = "";
    uint16_t mqttPort     = 1883;
    char     mqttTopic[128] = "";    // 为空时由 ConfigManager 补默认值 ambientflow/<MAC 后 4 位>/state
    uint16_t mqttInterval = 60;      // 秒：10～3600
    bool     haDiscovery  = true;    // Home Assistant 自动发现
    // 显示
    Lang      lang        = Lang::Zh;
    ThemeId   theme       = ThemeId::Fluid;
    uint8_t   brightness  = 80;
    AnimSpeed animSpeed   = AnimSpeed::Normal;
    PageId    defaultPage = PageId::Home;
    // 雷达
    uint16_t    leaveDelay  = 20;   // 秒
    Sensitivity sensitivity = Sensitivity::Medium;
    float       maxDistance = 0;    // 米，0 = 雷达默认
    // 传感器
    float  tempOffset = 0;
    int8_t humOffset  = 0;
    // 设备
    char deviceName[97] = "AmbientFlow";  // ≤ 24 个字符

    bool hasWifi() const { return ssid[0] != '\0'; }
};

class ConfigManager {
public:
    static ConfigManager &instance();

    void begin();
    AppConfig get();
    uint32_t revision() const { return m_rev.load(); }  // 每次配置变化 +1，供各模块轮询

    // 应用新配置并写入 NVS（只写变化的项）
    void apply(const AppConfig &cfg);

    // KEY2 切换主题：立即生效，延迟 kThemeSaveDelayMs 写入 NVS
    void setThemeDeferred(ThemeId theme);
    void tick();  // 处理延迟写入，SystemTask 周期调用

    void factoryReset();

    // JSON：GET /api/config 结构；不输出密码与 API Key 明文
    void toJson(const AppConfig &cfg, JsonDocument &doc);
    // 解析 POST /api/config。base 为当前配置（未提交的密码 / API Key 保持不变）。
    // 校验失败时 errors 中按字段路径写入提示（按 lang 选择中英文），返回 false。
    // 不含 wifi 节时 Wi-Fi 保持 base 中的值。
    bool fromJson(JsonVariantConst in, const AppConfig &base, AppConfig &out, JsonObject errors);
    // 只解析 Wi-Fi 节（ssid / password），供 POST /api/wifi 与 fromJson 共用；zh 选择提示语言。
    bool wifiFromJson(JsonVariantConst wifi, bool zh, const AppConfig &base, AppConfig &out, JsonObject errors);

    static const char *themeKey(ThemeId t);
    static const char *pageKey(PageId p);

private:
    ConfigManager() = default;
    void load();
    void save(const AppConfig &old, const AppConfig &cfg);

    SemaphoreHandle_t m_lock = nullptr;
    AppConfig m_cfg;
    std::atomic<uint32_t> m_rev{0};
    uint32_t m_themeSaveAt = 0;
    bool m_themePending = false;
};

}  // namespace af
