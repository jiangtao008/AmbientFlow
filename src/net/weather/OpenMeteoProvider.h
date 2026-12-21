/**
 * @file OpenMeteoProvider.h
 * @brief Open-Meteo：地区名（地理编码）/ 经纬度定位，实况与当天预报一次请求，WMO 代码映射
 * @author Ambient Flow
 * @date 2026-12-21
 *
 * - 免费接口 api.open-meteo.com 无需 Key，仅限非商业使用；填写 Key 时改用 customer-api.open-meteo.com。
 * - 不支持 IP 定位。地区名解析出的经纬度缓存在内存中。
 */
#pragma once
#include "net/weather/WeatherProvider.h"
namespace af {
class OpenMeteoProvider : public WeatherProvider {
public:
    bool fetch(const AppConfig &cfg, WeatherSnapshot &s, bool &forecastOk) override;
    void invalidate() override { m_geoCity[0] = '\0'; }
    static WeatherCond mapWmo(int code);
private:
    bool resolveCity(const AppConfig &cfg, float &lat, float &lon);
    char  m_geoCity[97] = "";
    float m_geoLat = 0, m_geoLon = 0;
};
}  // namespace af
