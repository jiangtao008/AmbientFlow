/**
 * @file OpenMeteoProvider.cpp
 * @brief Open-Meteo 天气请求实现（由原 net/WeatherManager 迁移）
 * @author Ambient Flow
 * @date 2026-12-21
 */
#include "net/weather/OpenMeteoProvider.h"
#include <ArduinoJson.h>
#include "net/weather/WeatherHttp.h"
namespace af {
namespace {
using weather_http::urlEncode;
// 风速（m/s）换算为蒲福风级，与其他平台的“风力级别”显示一致
int beaufort(float ms) {
    static const float kUpper[] = {0.3f, 1.6f, 3.4f, 5.5f, 8.0f, 10.8f, 13.9f, 17.2f, 20.8f, 24.5f, 28.5f, 32.7f};
    int level = 0;
    while (level < 12 && ms >= kUpper[level]) ++level;
    return level;
}
}  // namespace
WeatherCond OpenMeteoProvider::mapWmo(int code) {
    switch (code) {
        case 0:
        case 1: return WeatherCond::Sunny;
        case 2: return WeatherCond::Cloudy;
        case 3: return WeatherCond::Overcast;
        case 45:
        case 48: return WeatherCond::Fog;
        case 51: case 53: case 55: case 56: case 57:
        case 61: case 80: return WeatherCond::LightRain;
        case 63: case 66: case 67: case 81: return WeatherCond::Rain;
        case 65: case 82: return WeatherCond::HeavyRain;
        case 71: case 73: case 75: case 77: case 85: case 86: return WeatherCond::Snow;
        case 95: case 96: case 99: return WeatherCond::Storm;
        default: return WeatherCond::Cloudy;
    }
}
bool OpenMeteoProvider::resolveCity(const AppConfig &cfg, float &lat, float &lon) {
    if (m_geoCity[0] && strcmp(m_geoCity, cfg.city) == 0) {
        lat = m_geoLat;
        lon = m_geoLon;
        return true;
    }
    const String url = String("https://geocoding-api.open-meteo.com/v1/search?count=1&format=json&language=") +
                       (cfg.lang == Lang::Zh ? "zh" : "en") + "&name=" + urlEncode(cfg.city);
    JsonDocument filter, doc;
    filter["results"][0]["latitude"] = true;
    filter["results"][0]["longitude"] = true;
    if (!weather_http::getJson("openmeteo", url, filter, doc)) return false;
    JsonVariantConst r = doc["results"][0];
    if (r.isNull()) {
        log_w("[openmeteo] city not found");
        return false;
    }
    m_geoLat = r["latitude"].as<float>();
    m_geoLon = r["longitude"].as<float>();
    strlcpy(m_geoCity, cfg.city, sizeof(m_geoCity));
    lat = m_geoLat;
    lon = m_geoLon;
    log_i("[openmeteo] city resolved %.3f,%.3f", lat, lon);
    return true;
}
bool OpenMeteoProvider::fetch(const AppConfig &cfg, WeatherSnapshot &s, bool &forecastOk) {
    float lat = cfg.lat, lon = cfg.lon;
    if (cfg.weatherLoc == WeatherLoc::City && !resolveCity(cfg, lat, lon)) return false;
    const bool paid = cfg.apiKey()[0] != '\0';
    String url = paid ? "https://customer-api.open-meteo.com/v1/forecast?" : "https://api.open-meteo.com/v1/forecast?";
    url += "latitude=" + String(lat, 4) + "&longitude=" + String(lon, 4);
    url += "&current=temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m";
    url += "&daily=temperature_2m_max,temperature_2m_min,precipitation_probability_max";
    url += "&timezone=auto&forecast_days=1&wind_speed_unit=ms";
    if (paid) url += "&apikey=" + urlEncode(cfg.apiKey());
    JsonDocument filter, doc;
    JsonObject cur = filter["current"].to<JsonObject>();
    cur["temperature_2m"] = true;
    cur["relative_humidity_2m"] = true;
    cur["weather_code"] = true;
    cur["wind_speed_10m"] = true;
    JsonObject daily = filter["daily"].to<JsonObject>();
    daily["temperature_2m_max"] = true;
    daily["temperature_2m_min"] = true;
    daily["precipitation_probability_max"] = true;
    filter["reason"] = true;
    if (!weather_http::getJson("openmeteo", url, filter, doc)) return false;
    JsonVariantConst c = doc["current"];
    if (!c["temperature_2m"].is<float>()) {
        log_w("[openmeteo] live data empty %s", doc["reason"] | "");
        return false;
    }
    s.temp = c["temperature_2m"].as<float>();
    s.cond = mapWmo(c["weather_code"] | 2);
    s.humidity = c["relative_humidity_2m"].is<int>() ? constrain(c["relative_humidity_2m"].as<int>(), 0, 100) : -1;
    s.wind = c["wind_speed_10m"] | 0.0f;
    if (c["wind_speed_10m"].is<float>()) snprintf(s.windPower, sizeof(s.windPower), "%d", beaufort(s.wind));
    else s.windPower[0] = '\0';
    JsonVariantConst d = doc["daily"];
    s.rainProb = d["precipitation_probability_max"][0] | 0;
    forecastOk = d["temperature_2m_max"][0].is<float>() && d["temperature_2m_min"][0].is<float>();
    if (forecastOk) {
        s.hi = d["temperature_2m_max"][0].as<float>();
        s.lo = d["temperature_2m_min"][0].as<float>();
    }
    return true;
}
}  // namespace af
