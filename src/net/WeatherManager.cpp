/**
 * @file WeatherManager.cpp
 * @brief Open-Meteo 天气请求实现
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "net/WeatherManager.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include "AppState.h"

namespace af {

namespace {
constexpr uint32_t kRetryMs[] = {60 * 1000, 120 * 1000, 300 * 1000};  // 失败退避：1 / 2 / 5 分钟
constexpr uint32_t kHttpTimeoutMs = 8000;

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

WeatherManager &WeatherManager::instance() {
    static WeatherManager s;
    return s;
}

WeatherCond WeatherManager::mapWmo(int code) {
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

void WeatherManager::tick(bool connected, const AppConfig &cfg) {
    const bool configured = cfg.hasLatLon || cfg.city[0];
    {
        WeatherSnapshot s = AppState::weather();
        if (s.configured != configured) {
            s.configured = configured;
            AppState::setWeather(s);
        }
    }
    if (!connected || !configured) return;
    if (m_nextMs && static_cast<int32_t>(millis() - m_nextMs) < 0) return;

    float lat = cfg.lat, lon = cfg.lon;
    bool ok = cfg.hasLatLon || resolveCity(cfg, lat, lon);
    ok = ok && fetch(cfg, lat, lon);

    if (ok) {
        m_failStep = 0;
        m_nextMs = millis() + cfg.weatherInterval * 60UL * 1000UL;
    } else {
        // 失败时保留最后一次有效数据，按退避间隔重试
        WeatherSnapshot s = AppState::weather();
        s.lastOk = false;
        AppState::setWeather(s);
        m_nextMs = millis() + kRetryMs[m_failStep];
        if (m_failStep < 2) ++m_failStep;
    }
    if (m_nextMs == 0) m_nextMs = 1;
}

bool WeatherManager::httpGet(const String &url, String &body) {
    const bool https = url.startsWith("https://");
    WiFiClient plain;
    WiFiClientSecure secure;
    if (https) secure.setInsecure();   // 仅用于保护 API Key 不被明文传输
    HTTPClient http;
    http.setTimeout(kHttpTimeoutMs);
    http.setConnectTimeout(kHttpTimeoutMs);
    http.useHTTP10(true);
    if (!http.begin(https ? static_cast<WiFiClient &>(secure) : plain, url)) return false;
    const int code = http.GET();
    if (code != HTTP_CODE_OK) {
        log_w("[weather] http %d", code);
        http.end();
        return false;
    }
    body = http.getString();
    http.end();
    return body.length() > 0;
}

bool WeatherManager::resolveCity(const AppConfig &cfg, float &lat, float &lon) {
    if (strcmp(m_geoCity, cfg.city) == 0) {
        lat = m_geoLat;
        lon = m_geoLon;
        return true;
    }
    const String lang = cfg.lang == Lang::Zh ? "zh" : "en";
    const String url = String("http://geocoding-api.open-meteo.com/v1/search?count=1&format=json&language=") + lang +
                       "&name=" + urlEncode(cfg.city);
    String body;
    if (!httpGet(url, body)) return false;

    JsonDocument filter;
    filter["results"][0]["latitude"] = true;
    filter["results"][0]["longitude"] = true;
    JsonDocument doc;
    if (deserializeJson(doc, body, DeserializationOption::Filter(filter)) != DeserializationError::Ok) return false;
    JsonVariantConst r = doc["results"][0];
    if (r.isNull()) {
        log_w("[weather] city not found");
        return false;
    }
    m_geoLat = r["latitude"].as<float>();
    m_geoLon = r["longitude"].as<float>();
    strlcpy(m_geoCity, cfg.city, sizeof(m_geoCity));
    lat = m_geoLat;
    lon = m_geoLon;
    log_i("[weather] city resolved %.3f,%.3f", lat, lon);
    return true;
}

bool WeatherManager::fetch(const AppConfig &cfg, float lat, float lon) {
    const bool paid = cfg.apiKey[0] != '\0';
    String url = paid ? "https://customer-api.open-meteo.com/v1/forecast?" : "http://api.open-meteo.com/v1/forecast?";
    url += "latitude=" + String(lat, 4) + "&longitude=" + String(lon, 4);
    url += "&current=temperature_2m,weather_code,wind_speed_10m";
    url += "&daily=temperature_2m_max,temperature_2m_min,precipitation_probability_max";
    url += "&timezone=auto&forecast_days=1&wind_speed_unit=ms";
    if (paid) url += "&apikey=" + urlEncode(cfg.apiKey);

    String body;
    if (!httpGet(url, body)) return false;

    JsonDocument filter;
    filter["current"]["temperature_2m"] = true;
    filter["current"]["weather_code"] = true;
    filter["current"]["wind_speed_10m"] = true;
    filter["daily"]["temperature_2m_max"] = true;
    filter["daily"]["temperature_2m_min"] = true;
    filter["daily"]["precipitation_probability_max"] = true;
    JsonDocument doc;
    const auto err = deserializeJson(doc, body, DeserializationOption::Filter(filter));
    if (err != DeserializationError::Ok || doc["current"].isNull()) {
        log_w("[weather] parse failed: %s", err.c_str());
        return false;
    }

    WeatherSnapshot s = AppState::weather();
    s.valid = true;
    s.lastOk = true;
    s.configured = true;
    s.temp = doc["current"]["temperature_2m"] | 0.0f;
    s.cond = mapWmo(doc["current"]["weather_code"] | 2);
    s.wind = doc["current"]["wind_speed_10m"] | 0.0f;
    s.hi = doc["daily"]["temperature_2m_max"][0] | s.temp;
    s.lo = doc["daily"]["temperature_2m_min"][0] | s.temp;
    s.rainProb = doc["daily"]["precipitation_probability_max"][0] | 0;
    s.updatedAt = ::time(nullptr);
    AppState::setWeather(s);
    log_i("[weather] %.1fC code->%d", s.temp, static_cast<int>(s.cond));
    return true;
}

}  // namespace af
