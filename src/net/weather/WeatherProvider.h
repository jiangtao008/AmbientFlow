/**
 * @file WeatherProvider.h
 * @brief 天气平台接口：每个平台只负责定位、请求和解析，调度与退避由 WeatherService 统一处理
 * @author Ambient Flow
 * @date 2026-12-21
 *
 * 新增平台：实现本接口，在 AppConstants.h 的 WeatherSource / kWeatherSources 中登记，
 * 并在 WeatherService.cpp 的实现表中加一项。
 */
#pragma once
#include "AppState.h"
#include "config/ConfigManager.h"
namespace af {
class WeatherProvider {
public:
    virtual ~WeatherProvider() = default;
    // 拉取实况与当天预报写入 s（只改本平台提供的字段）。
    // 返回实况是否成功；forecastOk 返回当天最高 / 最低温度是否已写入。
    virtual bool fetch(const AppConfig &cfg, WeatherSnapshot &s, bool &forecastOk) = 0;
    // 清除定位缓存（adcode、Location ID、经纬度等）
    virtual void invalidate() {}
};
}  // namespace af
