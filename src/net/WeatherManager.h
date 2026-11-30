/**
 * @file WeatherManager.h
 * @brief Open-Meteo 天气：定时请求、JSON 解析、WMO 代码映射、失败退避重试（需求 3.4 / 5.3）
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * - 免费接口 api.open-meteo.com 仅限非商业使用；配置了 API Key 时改用 customer-api.open-meteo.com。
 * - 只配置了城市名时，先用 Open-Meteo 地理编码接口解析经纬度并缓存。
 * - 只在 NetworkTask 中调用，HTTP 请求不会阻塞 UI。
 */
#pragma once
#include <Arduino.h>
#include "AppConstants.h"
#include "config/ConfigManager.h"

namespace af {

class WeatherManager {
public:
    static WeatherManager &instance();

    // NetworkTask 周期调用；connected 为当前 STA 是否已连网
    void tick(bool connected, const AppConfig &cfg);
    // 配置变化（城市、经纬度、Key、间隔）后立即刷新
    void invalidate() { m_nextMs = 0; m_geoCity[0] = '\0'; }

    static WeatherCond mapWmo(int code);

private:
    WeatherManager() = default;
    bool resolveCity(const AppConfig &cfg, float &lat, float &lon);
    bool fetch(const AppConfig &cfg, float lat, float lon);
    bool httpGet(const String &url, String &body);

    uint32_t m_nextMs = 0;
    int      m_failStep = 0;
    char     m_geoCity[97] = "";
    float    m_geoLat = 0, m_geoLon = 0;
};

}  // namespace af
