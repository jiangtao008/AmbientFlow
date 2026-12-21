/**
 * @file SeniverseProvider.cpp
 * @brief 心知天气请求实现
 * @author Ambient Flow
 * @date 2026-12-21
 *
 * 心知的数字字段为字符串；出错时返回 status / status_code 且没有 results。
 */
#include "net/weather/SeniverseProvider.h"
#include <ArduinoJson.h>
#include <algorithm>
#include "net/weather/WeatherHttp.h"
namespace af {
namespace {
using weather_http::str;
using weather_http::urlEncode;
constexpr const char *kBase = "https://api.seniverse.com/v3/weather/";
String location(const AppConfig &cfg) {
    switch (cfg.weatherLoc) {
        case WeatherLoc::City: return urlEncode(cfg.city);
        case WeatherLoc::LatLon: return String(cfg.lat, 2) + ":" + String(cfg.lon, 2);  // 纬度在前
        default: return "ip";
    }
}
bool getJson(const String &url, JsonDocument &filter, JsonDocument &doc) {
    filter["status"] = true;
    filter["status_code"] = true;
    if (!weather_http::getJson("seniverse", url, filter, doc)) return false;
    if (doc["results"][0].isNull()) {
        log_w("[seniverse] api error %s %s", str(doc["status_code"]), str(doc["status"]));
        return false;
    }
    return true;
}
}  // namespace
WeatherCond SeniverseProvider::mapCode(int code) {
    if (code >= 0 && code <= 3) return WeatherCond::Sunny;
    if (code >= 4 && code <= 8) return WeatherCond::Cloudy;
    if (code == 9) return WeatherCond::Overcast;
    if (code >= 10 && code <= 12) return WeatherCond::Storm;
    if (code == 13) return WeatherCond::LightRain;
    if (code == 14) return WeatherCond::Rain;
    if (code >= 15 && code <= 18) return WeatherCond::HeavyRain;
    if (code >= 19 && code <= 25) return WeatherCond::Snow;
    if (code >= 26 && code <= 31) return WeatherCond::Fog;
    return WeatherCond::Cloudy;
}
bool SeniverseProvider::fetch(const AppConfig &cfg, WeatherSnapshot &s, bool &forecastOk) {
    const String q = "?language=zh-Hans&unit=c&key=" + urlEncode(cfg.apiKey()) + "&location=" + location(cfg);
    {
        JsonDocument filter, doc;
        JsonObject f = filter["results"][0]["now"].to<JsonObject>();
        f["code"] = true;
        f["temperature"] = true;
        f["humidity"] = true;
        f["wind_scale"] = true;
        if (!getJson(String(kBase) + "now.json" + q, filter, doc)) return false;
        JsonVariantConst now = doc["results"][0]["now"];
        const char *temp = str(now["temperature"]);
        if (!temp[0]) {
            log_w("[seniverse] live data empty");
            return false;
        }
        s.temp = atof(temp);
        const char *code = str(now["code"]);
        s.cond = code[0] ? mapCode(atoi(code)) : WeatherCond::Cloudy;
        const char *hum = str(now["humidity"]);
        s.humidity = hum[0] ? constrain(atoi(hum), 0, 100) : -1;
        const char *ws = str(now["wind_scale"]);
        size_t n = 0;
        for (; *ws && n + 1 < sizeof(s.windPower); ++ws)
            if (static_cast<uint8_t>(*ws) < 0x80) s.windPower[n++] = *ws;
        s.windPower[n] = '\0';
    }
    JsonDocument filter, doc;
    filter["results"][0]["daily"][0]["high"] = true;
    filter["results"][0]["daily"][0]["low"] = true;
    forecastOk = false;
    if (getJson(String(kBase) + "daily.json" + q + "&start=0&days=1", filter, doc)) {
        JsonVariantConst today = doc["results"][0]["daily"][0];
        const char *hi = str(today["high"]);
        const char *lo = str(today["low"]);
        if (hi[0] && lo[0]) {
            const float a = atof(hi), b = atof(lo);
            s.hi = std::max(a, b);
            s.lo = std::min(a, b);
            forecastOk = true;
        } else {
            log_w("[seniverse] forecast data empty");
        }
    }
    return true;
}
}  // namespace af
