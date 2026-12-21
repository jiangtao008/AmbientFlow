/**
 * @file WeatherService.h
 * @brief 天气调度：按配置选择平台、判断是否已配置、定时刷新、失败退避重试（需求 3.4 / 5.3）
 * @author Ambient Flow
 * @date 2026-12-21
 *
 * - 平台实现见 net/weather/*Provider，平台能力表见 AppConstants.h 的 kWeatherSources。
 * - 切换平台后立即刷新；新平台成功之前保留上一次的有效数据。
 * - 只在 NetworkTask 中调用，HTTP 请求不会阻塞 UI。
 */
#pragma once
#include <Arduino.h>
#include "config/ConfigManager.h"
namespace af {
class WeatherService {
public:
    static WeatherService &instance();
    // NetworkTask 周期调用；connected 为当前 STA 是否已连网
    void tick(bool connected, const AppConfig &cfg);
    // 天气相关配置变化后清除所有平台的定位缓存并立即刷新
    void invalidate();
    // 当前平台所需参数是否齐全（Key、Host、所选位置方式对应的输入）
    static bool configured(const AppConfig &cfg);
private:
    WeatherService() = default;
    uint32_t m_nextMs = 0;
    int      m_failStep = 0;
};
}  // namespace af
