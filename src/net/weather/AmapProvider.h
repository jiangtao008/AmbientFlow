/**
 * @file AmapProvider.h
 * @brief 高德天气：IP 定位 / 地区名 / 经纬度解析 adcode，实况与预报请求，天气文字映射
 * @author Ambient Flow
 * @date 2026-12-21
 *
 * - 接口：restapi.amap.com 的 /v3/ip、/v3/geocode/geo、/v3/geocode/regeo、/v3/weather/weatherInfo。
 * - adcode 缓存在内存中，配置变化（invalidate）或重启后重新定位。
 */
#pragma once
#include <ArduinoJson.h>
#include "net/weather/WeatherProvider.h"
namespace af {
class AmapProvider : public WeatherProvider {
public:
    bool fetch(const AppConfig &cfg, WeatherSnapshot &s, bool &forecastOk) override;
    void invalidate() override { m_adcode[0] = '\0'; }
    // 高德天气现象（中文描述）映射为 WeatherCond
    static WeatherCond mapText(const char *text);
private:
    bool resolveAdcode(const AppConfig &cfg);
    bool fetchLive(const AppConfig &cfg, WeatherSnapshot &s);
    bool fetchForecast(const AppConfig &cfg, WeatherSnapshot &s);
    // GET 并按 filter 解析；status != "1" 也返回 false
    bool getJson(const String &url, JsonDocument &filter, JsonDocument &doc);
    char m_adcode[12] = "";
};
}  // namespace af
