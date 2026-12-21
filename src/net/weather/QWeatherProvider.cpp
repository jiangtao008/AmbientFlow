/**
 * @file QWeatherProvider.cpp
 * @brief 和风天气请求实现
 * @author Ambient Flow
 * @date 2026-12-21
 *
 * 和风的数字字段为字符串（如 "temp":"24"），按字符串读取后再转换。
 */
#include "net/weather/QWeatherProvider.h"
#include <algorithm>
#include "net/weather/WeatherHttp.h"
namespace af {
namespace {
using weather_http::str;
using weather_http::urlEncode;
}  // namespace
WeatherCond QWeatherProvider::mapIcon(int icon) {
    switch (icon) {
        case 100: case 150: return WeatherCond::Sunny;
        case 101: case 102: case 103: case 151: case 152: case 153: return WeatherCond::Cloudy;
        case 104: return WeatherCond::Overcast;
        case 302: case 303: case 304: return WeatherCond::Storm;
        case 305: case 309: case 314: case 399: return WeatherCond::LightRain;
        case 300: case 301: case 306: case 313: case 315: case 350: case 351: return WeatherCond::Rain;
        case 307: case 308: case 310: case 311: case 312: case 316: case 317: case 318: return WeatherCond::HeavyRain;
        default: break;
    }
    if (icon >= 400 && icon <= 499) return WeatherCond::Snow;
    if (icon >= 500 && icon <= 515) return WeatherCond::Fog;
    return WeatherCond::Cloudy;
}
bool QWeatherProvider::getJson(const AppConfig &cfg, const String &path, JsonDocument &filter, JsonDocument &doc) {
    filter["code"] = true;
    const String url = String("https://") + cfg.qwHost + path;
    if (!weather_http::getJson("qweather", url, filter, doc, "X-QW-Api-Key", cfg.apiKey())) return false;
    if (strcmp(str(doc["code"]), "200") != 0) {
        log_w("[qweather] api error %s", str(doc["code"]));
        return false;
    }
    return true;
}
String QWeatherProvider::location(const AppConfig &cfg) {
    if (cfg.weatherLoc == WeatherLoc::LatLon) return String(cfg.lon, 2) + "," + String(cfg.lat, 2);  // 经度在前
    if (m_locId[0]) return m_locId;
    JsonDocument filter, doc;
    filter["location"][0]["id"] = true;
    if (!getJson(cfg, "/geo/v2/city/lookup?number=1&location=" + urlEncode(cfg.city), filter, doc)) return "";
    const char *id = str(doc["location"][0]["id"]);
    if (!id[0]) {
        log_w("[qweather] city not found");
        return "";
    }
    strlcpy(m_locId, id, sizeof(m_locId));
    log_i("[qweather] location id %s", m_locId);
    return m_locId;
}
bool QWeatherProvider::fetch(const AppConfig &cfg, WeatherSnapshot &s, bool &forecastOk) {
    const String loc = location(cfg);
    if (!loc.length()) return false;
    {
        JsonDocument filter, doc;
        JsonObject f = filter["now"].to<JsonObject>();
        f["temp"] = true;
        f["icon"] = true;
        f["humidity"] = true;
        f["windScale"] = true;
        if (!getJson(cfg, "/v7/weather/now?location=" + loc, filter, doc)) return false;
        JsonVariantConst now = doc["now"];
        const char *temp = str(now["temp"]);
        if (!temp[0]) {
            log_w("[qweather] live data empty");
            return false;
        }
        s.temp = atof(temp);
        s.cond = mapIcon(atoi(str(now["icon"])));
        const char *hum = str(now["humidity"]);
        s.humidity = hum[0] ? constrain(atoi(hum), 0, 100) : -1;
        // 风力等级形如 "3" 或 "4-5"，只保留 ASCII
        const char *ws = str(now["windScale"]);
        size_t n = 0;
        for (; *ws && n + 1 < sizeof(s.windPower); ++ws)
            if (static_cast<uint8_t>(*ws) < 0x80) s.windPower[n++] = *ws;
        s.windPower[n] = '\0';
    }
    JsonDocument filter, doc;
    filter["daily"][0]["tempMax"] = true;
    filter["daily"][0]["tempMin"] = true;
    forecastOk = false;
    if (getJson(cfg, "/v7/weather/3d?location=" + loc, filter, doc)) {
        const char *hi = str(doc["daily"][0]["tempMax"]);
        const char *lo = str(doc["daily"][0]["tempMin"]);
        if (hi[0] && lo[0]) {
            const float a = atof(hi), b = atof(lo);
            s.hi = std::max(a, b);
            s.lo = std::min(a, b);
            forecastOk = true;
        } else {
            log_w("[qweather] forecast data empty");
        }
    }
    return true;
}
}  // namespace af
