/**
 * @file I18n.h
 * @brief 设备屏幕文案表（中 / 英），界面代码只通过 Str 取文案
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * 注意：tools/gen_fonts.py 会扫描 I18n.cpp 中的全部汉字生成中文字库，新增文案后需重新生成字库。
 */
#pragma once
#include <stddef.h>
#include <time.h>
#include "AppConstants.h"

namespace af {

enum class Str : uint16_t {
    // 主页
    Temp, Hum, SensorErr, Disconnected,
    Comfortable, Humid, Dry, Warm, Cool,
    High, Low, Rain, Wind, Level, OutHum, Updated,
    Am, Pm,
    // 天气（与 WeatherCond 顺序一致）
    WSunny, WCloudy, WOvercast, WLightRain, WRain, WHeavyRain, WStorm, WSnow, WFog,
    // 设备信息
    InfoDevice, InfoFirmware, InfoBuild, InfoMac, InfoIp, InfoWifi,
    InfoNtp, InfoWeather, InfoUptime, InfoSensor, InfoRadar, InfoMemory,
    Synced, NotSynced, Ok, Error, UpdateFailed, NotConfigured,
    // 人体状态（与 Presence 顺序一致）
    PSleep, PWakeup, PIdle, PActive, PLeaving,
    // 配置页
    Step1, Step2, Password, ExitHint,
    // 配置状态（与 ProvState 顺序一致）
    ProvWaiting, ProvPhone, ProvSaving, ProvConnecting, ProvSuccess, ProvFailed,
    // 失败原因（与 ProvFailReason 顺序一致，None 占位）
    FailNone, FailAuth, FailNotFound, FailTimeout,
    // 运行时长格式：参数依次为 天、时、分
    UptimeFmt,
    Count
};

class I18n {
public:
    static void setLang(Lang l);
    static Lang lang();
    static bool zh() { return lang() == Lang::Zh; }

    static const char *tr(Str s);
    static const char *weather(WeatherCond c);
    static const char *presence(Presence p);
    static const char *provState(ProvState s);
    static const char *failReason(ProvFailReason r);

    // 日期：中文「2026年11月30日   星期一」，英文「MON  ·  30 NOV 2026」
    static void formatDate(char *out, size_t n, const struct tm &t);
};

inline const char *tr(Str s) { return I18n::tr(s); }

}  // namespace af
