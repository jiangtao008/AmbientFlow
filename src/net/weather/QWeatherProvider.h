/**
 * @file QWeatherProvider.h
 * @brief 和风天气（QWeather）：地区名 / 经纬度定位，实况与 3 天预报请求，图标代码映射
 * @author Ambient Flow
 * @date 2026-12-21
 *
 * - 基址为用户的 API Host（AppConfig::qwHost），Key 通过请求头 X-QW-Api-Key 传递。
 * - 响应默认 Gzip 压缩，由 WeatherHttp 自动解压。
 * - 不支持 IP 定位（平台无此接口）。地区名解析出的 Location ID 缓存在内存中。
 */
#pragma once
#include <ArduinoJson.h>
#include "net/weather/WeatherProvider.h"
namespace af {
class QWeatherProvider : public WeatherProvider {
public:
    bool fetch(const AppConfig &cfg, WeatherSnapshot &s, bool &forecastOk) override;
    void invalidate() override { m_locId[0] = '\0'; }
    static WeatherCond mapIcon(int icon);
private:
    // 返回请求用的 location 参数（Location ID 或“经度,纬度”），失败返回空串
    String location(const AppConfig &cfg);
    // GET 并解析；code != "200" 也返回 false
    bool getJson(const AppConfig &cfg, const String &path, JsonDocument &filter, JsonDocument &doc);
    char m_locId[16] = "";
};
}  // namespace af
