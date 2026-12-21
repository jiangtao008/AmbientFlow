/**
 * @file SeniverseProvider.h
 * @brief 心知天气（Seniverse）：IP / 地区名 / 经纬度定位，实况与当天预报请求，天气代码映射
 * @author Ambient Flow
 * @date 2026-12-21
 *
 * - 接口：api.seniverse.com 的 /v3/weather/now.json、/v3/weather/daily.json，location 参数直接定位，无需单独请求。
 * - 免费版实况只有天气与温度，湿度、风力缺失时记为无数据。
 */
#pragma once
#include "net/weather/WeatherProvider.h"
namespace af {
class SeniverseProvider : public WeatherProvider {
public:
    bool fetch(const AppConfig &cfg, WeatherSnapshot &s, bool &forecastOk) override;
    static WeatherCond mapCode(int code);
};
}  // namespace af
