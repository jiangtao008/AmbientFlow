/**
 * @file AppConstants.h
 * @brief 全局常量与公共枚举（画布尺寸、时序参数、主题 / 页面 / 语言等）
 * @author Ambient Flow
 * @date 2026-11-30
 */
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifndef AF_FIRMWARE_VERSION
#define AF_FIRMWARE_VERSION "v1.0.0"
#endif

namespace af {

// ---------- 画布 ----------
constexpr int kCanvasW = 856;              // 逻辑画布宽
constexpr int kCanvasH = 142;              // 逻辑画布高
constexpr int kPanelW  = 428;              // 单屏旋转后宽
constexpr int kPanelH  = 142;              // 单屏旋转后高
constexpr int kSeamX0  = 412;              // 中缝避让区（不放文字、二维码）
constexpr int kSeamX1  = 444;

// ---------- 显示 ----------
constexpr uint32_t kLcdSpiHz       = 40 * 1000 * 1000;  // SPI 时钟，可按真机提高
constexpr int      kLvglBufLines   = 16;                // LVGL 局部刷新缓冲行数
constexpr uint32_t kWakeFadeMs     = 500;               // 屏幕渐入
constexpr uint32_t kSleepFadeMs    = 1000;              // 屏幕渐出
constexpr uint32_t kTextWakeDelay  = 200;               // 唤醒时文字较背光延迟
constexpr uint32_t kPageFadeMs     = 600;
constexpr uint32_t kThemeFadeMs    = 1000;
constexpr uint32_t kValueFadeMs    = 300;
constexpr int      kPageShiftPx    = 16;
constexpr int      kTargetFps      = 12;
constexpr uint32_t kBootMs         = 2200;              // 开机动画时长，之后 kThemeFadeMs 交叉淡化到主题
constexpr int      kBootFps        = 20;                // 开机动画帧率（受 SPI 带宽限制，约 20 FPS 封顶）

// ---------- 传感器与曲线 ----------
constexpr uint32_t kSensorIntervalMs = 10 * 1000;       // 原始采样间隔
constexpr int      kBucketMinutes    = 5;               // 曲线显示点间隔
constexpr int      kBucketCount      = 24 * 60 / kBucketMinutes;  // 288
constexpr int      kHumDisplayMax    = 99;              // 湿度最大显示

// ---------- 按键 ----------
constexpr uint32_t kDebounceMs   = 20;
constexpr uint32_t kComboHoldMs  = 1500;

// ---------- 配置 ----------
constexpr uint8_t  kConfigVersion      = 1;
constexpr uint32_t kThemeSaveDelayMs   = 5000;          // KEY2 连续切换主题后延迟写入
constexpr uint32_t kProvisionIdleMs    = 10 * 60 * 1000;
constexpr uint32_t kProvisionDoneHoldMs = 3000;         // 连接成功后保持热点
// ---------- OTA ----------
constexpr uint32_t kOtaConfirmMs       = 30 * 1000;     // 新固件稳定运行多久后确认有效，之前复位会回滚到旧固件
constexpr uint32_t kOtaRebootDelayMs   = 1000;          // 升级成功后延迟重启，让页面先拿到结果

// ---------- 枚举 ----------
enum class Lang : uint8_t { Zh = 0, En = 1 };

// 新主题只能追加在末尾：NVS 按序号保存主题
enum class ThemeId : uint8_t { Fluid = 0, Aurora, Particle, Wave, Nebula, Blossom, Ink, Crt, Matrix, Count };

enum class PageId : uint8_t { Home = 0, Curve, Art, Info, Count, Provision = 0xFF };

enum class AnimSpeed : uint8_t { Slow = 0, Normal, Fast };

enum class Sensitivity : uint8_t { Low = 0, Medium, High };

// 人体感应工作状态（需求 3.5.1）
enum class Presence : uint8_t { Sleep = 0, Wakeup, Idle, Active, Leaving };

// 天气状况（WMO 代码映射后）
enum class WeatherCond : uint8_t { Sunny = 0, Cloudy, Overcast, LightRain, Rain, HeavyRain, Storm, Snow, Fog, Count };
// 天气位置方式：IP 定位 / 地区名 / 经纬度
enum class WeatherLoc : uint8_t { Ip = 0, City = 1, LatLon = 2 };
// 天气平台；新增平台时在末尾追加，并同步 kWeatherSources、WeatherService 的实现表和 Web 页平台表
enum class WeatherSource : uint8_t { Amap = 0, QWeather, Seniverse, OpenMeteo, Count };
constexpr size_t kWeatherSourceCount = static_cast<size_t>(WeatherSource::Count);
constexpr uint8_t locBit(WeatherLoc l) { return static_cast<uint8_t>(1u << static_cast<uint8_t>(l)); }
struct WeatherSourceInfo {
    const char *key;      // /api/config 中 weather.source 的取值
    const char *nvsKey;   // 该平台 API Key 的 NVS 键名
    uint8_t     locMask;  // 支持的位置方式（locBit 组合）
    bool        keyRequired;
    bool        hostRequired;  // 是否需要独立 API Host（和风）
};
inline constexpr WeatherSourceInfo kWeatherSources[kWeatherSourceCount] = {
    {"amap", "apikey", locBit(WeatherLoc::Ip) | locBit(WeatherLoc::City) | locBit(WeatherLoc::LatLon), true, false},
    {"qweather", "qwkey", locBit(WeatherLoc::City) | locBit(WeatherLoc::LatLon), true, true},
    {"seniverse", "snkey", locBit(WeatherLoc::Ip) | locBit(WeatherLoc::City) | locBit(WeatherLoc::LatLon), true, false},
    {"openmeteo", "omkey", locBit(WeatherLoc::City) | locBit(WeatherLoc::LatLon), false, false},
};
inline const WeatherSourceInfo &weatherSourceInfo(WeatherSource s) {
    const auto i = static_cast<size_t>(s);
    return kWeatherSources[i < kWeatherSourceCount ? i : 0];
}

// 配置模式状态（屏幕与 /api/status 共用）
enum class ProvState : uint8_t { Waiting = 0, PhoneConnected, Saving, Connecting, Success, Failed };

enum class ProvFailReason : uint8_t { None = 0, Auth, NotFound, Timeout };

}  // namespace af
