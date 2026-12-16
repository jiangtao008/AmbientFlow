/**
 * @file AmapWeatherManager.h
 * @brief 高德天气：IP 定位 / 地区名解析 adcode、实况与预报请求、天气文字映射、失败退避重试（需求 3.4 / 5.3）
 * @author Ambient Flow
 * @date 2026-12-16
 *
 * - 接口：restapi.amap.com 的 /v3/ip、/v3/geocode/geo、/v3/weather/weatherInfo，Key 使用 AppConfig::apiKey。
 * - adcode 缓存在内存中，配置变化（invalidate）或重启后重新定位。
 * - 只在 NetworkTask 中调用，HTTP 请求不会阻塞 UI。
 */
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include "AppConstants.h"
#include "config/ConfigManager.h"
namespace af {
struct WeatherSnapshot;
class AmapWeatherManager {
public:
    static AmapWeatherManager &instance();
    // NetworkTask 周期调用；connected 为当前 STA 是否已连网
    void tick(bool connected, const AppConfig &cfg);
    // 配置变化（位置方式、地区名、Key、间隔）后清除 adcode 缓存并立即刷新
    void invalidate() { m_nextMs = 0; m_adcode[0] = '\0'; }
    // 高德天气现象（中文描述）映射为 WeatherCond
    static WeatherCond mapText(const char *text);
private:
    AmapWeatherManager() = default;
    bool resolveAdcode(const AppConfig &cfg);
    bool fetchLive(const AppConfig &cfg, WeatherSnapshot &s);
    bool fetchForecast(const AppConfig &cfg, WeatherSnapshot &s);
    // GET 并按 filter 解析 JSON；HTTP 非 200、解析失败或 status != "1" 均返回 false
    bool getJson(const String &url, JsonDocument &filter, JsonDocument &doc);
    uint32_t m_nextMs = 0;
    int      m_failStep = 0;
    char     m_adcode[12] = "";
};
}  // namespace af
