/**
 * @file WeatherService.cpp
 * @brief 天气调度实现
 * @author Ambient Flow
 * @date 2026-12-21
 */
#include "net/weather/WeatherService.h"
#include "AppState.h"
#include "net/weather/AmapProvider.h"
#include "net/weather/OpenMeteoProvider.h"
#include "net/weather/QWeatherProvider.h"
#include "net/weather/SeniverseProvider.h"
namespace af {
namespace {
constexpr uint32_t kRetryMs[] = {60 * 1000, 120 * 1000, 300 * 1000};  // 失败退避：1 / 2 / 5 分钟
// 平台实现表，下标与 WeatherSource 一致
WeatherProvider *provider(WeatherSource src) {
    static AmapProvider amap;
    static QWeatherProvider qweather;
    static SeniverseProvider seniverse;
    static OpenMeteoProvider openMeteo;
    static WeatherProvider *const kList[] = {&amap, &qweather, &seniverse, &openMeteo};
    static_assert(sizeof(kList) / sizeof(kList[0]) == kWeatherSourceCount, "provider table out of sync");
    const auto i = static_cast<size_t>(src);
    return kList[i < kWeatherSourceCount ? i : 0];
}
}  // namespace
WeatherService &WeatherService::instance() {
    static WeatherService s;
    return s;
}
bool WeatherService::configured(const AppConfig &cfg) {
    const WeatherSourceInfo &info = weatherSourceInfo(cfg.weatherSource);
    if (!(info.locMask & locBit(cfg.weatherLoc))) return false;
    if (info.keyRequired && !cfg.apiKey()[0]) return false;
    if (info.hostRequired && !cfg.qwHost[0]) return false;
    switch (cfg.weatherLoc) {
        case WeatherLoc::City: return cfg.city[0] != '\0';
        case WeatherLoc::LatLon: return cfg.hasLatLon;
        default: return true;
    }
}
void WeatherService::invalidate() {
    m_nextMs = 0;
    m_failStep = 0;
    for (size_t i = 0; i < kWeatherSourceCount; ++i) provider(static_cast<WeatherSource>(i))->invalidate();
}
void WeatherService::tick(bool connected, const AppConfig &cfg) {
    const bool ready = configured(cfg);
    {
        WeatherSnapshot s = AppState::weather();
        if (s.configured != ready) {
            s.configured = ready;
            AppState::setWeather(s);
        }
    }
    if (!connected || !ready) return;
    if (m_nextMs && static_cast<int32_t>(millis() - m_nextMs) < 0) return;
    WeatherSnapshot s = AppState::weather();
    const bool hadData = s.valid;
    bool forecastOk = false;
    if (provider(cfg.weatherSource)->fetch(cfg, s, forecastOk)) {
        // 预报失败不影响本次刷新：最高 / 最低沿用上次的值，首次则用当前温度
        if (!forecastOk && !hadData) s.hi = s.lo = s.temp;
        s.valid = true;
        s.lastOk = true;
        s.configured = true;
        s.updatedAt = ::time(nullptr);
        AppState::setWeather(s);
        log_i("[weather] %s %.0fC hum %d%% wind %s hi %.0f lo %.0f", weatherSourceInfo(cfg.weatherSource).key, s.temp,
              s.humidity, s.windPower, s.hi, s.lo);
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
}  // namespace af
