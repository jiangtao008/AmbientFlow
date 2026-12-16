/**
 * @file AmapWeatherManager.cpp
 * @brief 高德天气请求实现
 * @author Ambient Flow
 * @date 2026-12-16
 *
 * 高德返回的数字字段为字符串（如 "temperature":"25"），统一按字符串读取后再转换。
 * IP 定位失败时 adcode / city 返回空数组 []，按“非空字符串”判断是否有效。
 */
#include "net/AmapWeatherManager.h"
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <algorithm>
#include "AppState.h"
namespace af {
namespace {
constexpr uint32_t kRetryMs[] = {60 * 1000, 120 * 1000, 300 * 1000};  // 失败退避：1 / 2 / 5 分钟
constexpr uint32_t kHttpTimeoutMs = 8000;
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
// 高德字段可能是字符串、空数组或缺失，统一取非空字符串，否则返回 ""
const char *str(JsonVariantConst v) {
    const char *s = v.is<const char *>() ? v.as<const char *>() : nullptr;
    return s ? s : "";
}
String urlEncode(const char *s) {
    static const char *hex = "0123456789ABCDEF";
    String out;
    for (; *s; ++s) {
        const uint8_t c = static_cast<uint8_t>(*s);
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0x0F];
        }
    }
    return out;
}
}  // namespace
AmapWeatherManager &AmapWeatherManager::instance() {
    static AmapWeatherManager s;
    return s;
}
WeatherCond AmapWeatherManager::mapText(const char *text) {
    if (!text) return WeatherCond::Cloudy;
    for (const CondRule &r : kCondRules)
        if (strstr(text, r.key)) return r.cond;
    return WeatherCond::Cloudy;
}
void AmapWeatherManager::tick(bool connected, const AppConfig &cfg) {
    const bool configured = cfg.apiKey[0] && (cfg.weatherLoc == WeatherLoc::Ip || cfg.city[0]);
    {
        WeatherSnapshot s = AppState::weather();
        if (s.configured != configured) {
            s.configured = configured;
            AppState::setWeather(s);
        }
    }
    if (!connected || !configured) return;
    if (m_nextMs && static_cast<int32_t>(millis() - m_nextMs) < 0) return;
    WeatherSnapshot s = AppState::weather();
    const bool hadData = s.valid;
    if (resolveAdcode(cfg) && fetchLive(cfg, s)) {
        // 预报失败不影响本次刷新：最高 / 最低沿用上次的值，首次则用当前温度
        if (!fetchForecast(cfg, s) && !hadData) s.hi = s.lo = s.temp;
        s.valid = true;
        s.lastOk = true;
        s.configured = true;
        s.updatedAt = ::time(nullptr);
        AppState::setWeather(s);
        log_i("[amap] %s %.0fC hum %d%% wind %s hi %.0f lo %.0f", m_adcode, s.temp, s.humidity, s.windPower, s.hi, s.lo);
        m_failStep = 0;
        m_nextMs = millis() + cfg.weatherInterval * 60UL * 1000UL;
    } else {
        // 失败时保留最后一次有效数据，按退避间隔重试
        s = AppState::weather();
        s.lastOk = false;
        AppState::setWeather(s);
        m_nextMs = millis() + kRetryMs[m_failStep];
        if (m_failStep < 2) ++m_failStep;
    }
    if (m_nextMs == 0) m_nextMs = 1;
}
bool AmapWeatherManager::getJson(const String &url, JsonDocument &filter, JsonDocument &doc) {
    WiFiClientSecure client;
    client.setInsecure();   // 仅用于保护 Key 不被明文传输
    HTTPClient http;
    http.setTimeout(kHttpTimeoutMs);
    http.setConnectTimeout(kHttpTimeoutMs);
    http.useHTTP10(true);
    if (!http.begin(client, url)) return false;
    const int code = http.GET();
    if (code != HTTP_CODE_OK) {
        log_w("[amap] http %d", code);
        http.end();
        return false;
    }
    const String body = http.getString();
    http.end();
    filter["status"] = true;
    filter["info"] = true;
    filter["infocode"] = true;
    const auto err = deserializeJson(doc, body, DeserializationOption::Filter(filter));
    if (err != DeserializationError::Ok) {
        log_w("[amap] parse failed: %s", err.c_str());
        return false;
    }
    // HTTP 200 不代表成功：Key 无效、超限等情况通过 status / infocode 返回
    if (strcmp(str(doc["status"]), "1") != 0) {
        log_w("[amap] api error %s %s", str(doc["infocode"]), str(doc["info"]));
        return false;
    }
    return true;
}
bool AmapWeatherManager::resolveAdcode(const AppConfig &cfg) {
    if (m_adcode[0]) return true;
    const String key = urlEncode(cfg.apiKey);
    JsonDocument filter, doc;
    const char *adcode = "";
    if (cfg.weatherLoc == WeatherLoc::Ip) {
        filter["adcode"] = true;
        filter["city"] = true;
        if (!getJson(String(kBase) + "/v3/ip?output=JSON&key=" + key, filter, doc)) return false;
        adcode = str(doc["adcode"]);
    } else {
        filter["geocodes"][0]["adcode"] = true;
        if (!getJson(String(kBase) + "/v3/geocode/geo?output=JSON&address=" + urlEncode(cfg.city) + "&key=" + key, filter,
                     doc))
            return false;
        adcode = str(doc["geocodes"][0]["adcode"]);
    }
    if (!adcode[0]) {
        log_w("[amap] %s locate failed: no adcode", cfg.weatherLoc == WeatherLoc::Ip ? "ip" : "city");
        return false;
    }
    strlcpy(m_adcode, adcode, sizeof(m_adcode));
    log_i("[amap] adcode %s", m_adcode);
    return true;
}
bool AmapWeatherManager::fetchLive(const AppConfig &cfg, WeatherSnapshot &s) {
    JsonDocument filter, doc;
    JsonObject f = filter["lives"][0].to<JsonObject>();
    f["weather"] = true;
    f["temperature"] = true;
    f["humidity"] = true;
    f["windpower"] = true;
    const String url = String(kBase) + "/v3/weather/weatherInfo?extensions=base&output=JSON&city=" + m_adcode +
                       "&key=" + urlEncode(cfg.apiKey);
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
bool AmapWeatherManager::fetchForecast(const AppConfig &cfg, WeatherSnapshot &s) {
    JsonDocument filter, doc;
    JsonObject f = filter["forecasts"][0]["casts"][0].to<JsonObject>();
    f["daytemp"] = true;
    f["nighttemp"] = true;
    const String url = String(kBase) + "/v3/weather/weatherInfo?extensions=all&output=JSON&city=" + m_adcode +
                       "&key=" + urlEncode(cfg.apiKey);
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
