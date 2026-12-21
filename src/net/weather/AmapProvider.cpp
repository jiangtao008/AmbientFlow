/**
 * @file AmapProvider.cpp
 * @brief 高德天气请求实现
 * @author Ambient Flow
 * @date 2026-12-21
 *
 * 高德返回的数字字段为字符串（如 "temperature":"25"），统一按字符串读取后再转换。
 * 定位失败时 adcode / city 返回空数组 []，按“非空字符串”判断是否有效。
 */
#include "net/weather/AmapProvider.h"
#include <algorithm>
#include "net/weather/WeatherHttp.h"
namespace af {
namespace {
using weather_http::str;
using weather_http::urlEncode;
constexpr const char *kBase = "https://restapi.amap.com";
// 天气现象关键字，从上往下匹配，先命中者生效（UTF-8 转义，避免源码中出现中文字面量）
struct CondRule {
    const char *key;
    WeatherCond cond;
};
const CondRule kCondRules[] = {
    {"\xE9\x9B\xB7", WeatherCond::Storm},                  // 雷
    {"\xE9\x9B\xAA", WeatherCond::Snow},                   // 雪
    {"\xE5\x86\xB0\xE9\x9B\xB9", WeatherCond::Snow},       // 冰雹
    {"\xE5\x86\xBB\xE9\x9B\xA8", WeatherCond::Snow},       // 冻雨
    {"\xE6\x9A\xB4\xE9\x9B\xA8", WeatherCond::HeavyRain},  // 暴雨
    {"\xE5\xA4\xA7\xE9\x9B\xA8", WeatherCond::HeavyRain},  // 大雨
    {"\xE4\xB8\xAD\xE9\x9B\xA8", WeatherCond::Rain},       // 中雨
    {"\xE9\x9B\xA8", WeatherCond::LightRain},              // 雨（小雨、毛毛雨、阵雨等）
    {"\xE9\x9B\xBE", WeatherCond::Fog},                    // 雾
    {"\xE9\x9C\xBE", WeatherCond::Fog},                    // 霾
    {"\xE6\xB2\x99", WeatherCond::Fog},                    // 沙
    {"\xE5\xB0\x98", WeatherCond::Fog},                    // 尘
    {"\xE9\x98\xB4", WeatherCond::Overcast},               // 阴
    {"\xE6\x99\xB4", WeatherCond::Sunny},                  // 晴
    {"\xE4\xBA\x91", WeatherCond::Cloudy},                 // 云
};
const char *locName(WeatherLoc l) {
    switch (l) {
        case WeatherLoc::City: return "city";
        case WeatherLoc::LatLon: return "latlon";
        default: return "ip";
    }
}
}  // namespace
WeatherCond AmapProvider::mapText(const char *text) {
    if (!text) return WeatherCond::Cloudy;
    for (const CondRule &r : kCondRules)
        if (strstr(text, r.key)) return r.cond;
    return WeatherCond::Cloudy;
}
bool AmapProvider::fetch(const AppConfig &cfg, WeatherSnapshot &s, bool &forecastOk) {
    if (!resolveAdcode(cfg) || !fetchLive(cfg, s)) return false;
    forecastOk = fetchForecast(cfg, s);
    return true;
}
bool AmapProvider::getJson(const String &url, JsonDocument &filter, JsonDocument &doc) {
    filter["status"] = true;
    filter["info"] = true;
    filter["infocode"] = true;
    if (!weather_http::getJson("amap", url, filter, doc)) return false;
    // HTTP 200 不代表成功：Key 无效、超限等情况通过 status / infocode 返回
    if (strcmp(str(doc["status"]), "1") != 0) {
        log_w("[amap] api error %s %s", str(doc["infocode"]), str(doc["info"]));
        return false;
    }
    return true;
}
bool AmapProvider::resolveAdcode(const AppConfig &cfg) {
    if (m_adcode[0]) return true;
    const String key = urlEncode(cfg.apiKey());
    JsonDocument filter, doc;
    const char *adcode = "";
    if (cfg.weatherLoc == WeatherLoc::City) {
        filter["geocodes"][0]["adcode"] = true;
        if (!getJson(String(kBase) + "/v3/geocode/geo?output=JSON&address=" + urlEncode(cfg.city) + "&key=" + key, filter,
                     doc))
            return false;
        adcode = str(doc["geocodes"][0]["adcode"]);
    } else if (cfg.weatherLoc == WeatherLoc::LatLon) {
        // 高德坐标格式为“经度,纬度”
        filter["regeocode"]["addressComponent"]["adcode"] = true;
        const String loc = String(cfg.lon, 6) + "," + String(cfg.lat, 6);
        if (!getJson(String(kBase) + "/v3/geocode/regeo?output=JSON&location=" + loc + "&key=" + key, filter, doc))
            return false;
        adcode = str(doc["regeocode"]["addressComponent"]["adcode"]);
    } else {
        filter["adcode"] = true;
        if (!getJson(String(kBase) + "/v3/ip?output=JSON&key=" + key, filter, doc)) return false;
        adcode = str(doc["adcode"]);
    }
    if (!adcode[0]) {
        log_w("[amap] %s locate failed: no adcode", locName(cfg.weatherLoc));
        return false;
    }
    strlcpy(m_adcode, adcode, sizeof(m_adcode));
    log_i("[amap] adcode %s", m_adcode);
    return true;
}
bool AmapProvider::fetchLive(const AppConfig &cfg, WeatherSnapshot &s) {
    JsonDocument filter, doc;
    JsonObject f = filter["lives"][0].to<JsonObject>();
    f["weather"] = true;
    f["temperature"] = true;
    f["humidity"] = true;
    f["windpower"] = true;
    const String url = String(kBase) + "/v3/weather/weatherInfo?extensions=base&output=JSON&city=" + m_adcode +
                       "&key=" + urlEncode(cfg.apiKey());
    if (!getJson(url, filter, doc)) return false;
    JsonVariantConst live = doc["lives"][0];
    const char *temp = str(live["temperature"]);
    if (!temp[0]) {
        log_w("[amap] live data empty");
        return false;
    }
    s.temp = atof(temp);
    s.cond = mapText(str(live["weather"]));
    const char *hum = str(live["humidity"]);
    s.humidity = hum[0] ? constrain(atoi(hum), 0, 100) : -1;
    // 屏幕字库没有 ≤ / ≥，转为 <= / >=；其余非 ASCII 字节丢弃
    const char *wp = str(live["windpower"]);
    size_t n = 0;
    while (*wp && n + 2 < sizeof(s.windPower)) {
        if (strncmp(wp, "\xE2\x89\xA4", 3) == 0 || strncmp(wp, "\xE2\x89\xA5", 3) == 0) {
            s.windPower[n++] = wp[2] == '\xA4' ? '<' : '>';
            s.windPower[n++] = '=';
            wp += 3;
        } else if (static_cast<uint8_t>(*wp) < 0x80) {
            s.windPower[n++] = *wp++;
        } else {
            ++wp;
        }
    }
    s.windPower[n] = '\0';
    return true;
}
bool AmapProvider::fetchForecast(const AppConfig &cfg, WeatherSnapshot &s) {
    JsonDocument filter, doc;
    JsonObject f = filter["forecasts"][0]["casts"][0].to<JsonObject>();
    f["daytemp"] = true;
    f["nighttemp"] = true;
    const String url = String(kBase) + "/v3/weather/weatherInfo?extensions=all&output=JSON&city=" + m_adcode +
                       "&key=" + urlEncode(cfg.apiKey());
    if (!getJson(url, filter, doc)) return false;
    JsonVariantConst today = doc["forecasts"][0]["casts"][0];
    const char *day = str(today["daytemp"]);
    const char *night = str(today["nighttemp"]);
    if (!day[0] || !night[0]) {
        log_w("[amap] forecast data empty");
        return false;
    }
    const float d = atof(day), nt = atof(night);
    s.hi = std::max(d, nt);
    s.lo = std::min(d, nt);
    return true;
}
}  // namespace af
