/**
 * @file I18n.cpp
 * @brief 中英文对照文案表（需求 3.11）
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "ui/I18n.h"
#include <stdio.h>
#include <atomic>

namespace af {

namespace {

std::atomic<uint8_t> g_lang{static_cast<uint8_t>(Lang::Zh)};

struct Entry {
    const char *zh;
    const char *en;
};

// 顺序必须与 Str 枚举一致
const Entry kTable[] = {
    // 主页
    {"温度", "TEMP"},
    {"湿度", "HUMIDITY"},
    {"传感器异常", "SENSOR ERROR"},
    {"网络未连接", "DISCONNECTED"},
    {"舒适", "COMFORTABLE"},
    {"潮湿", "HUMID"},
    {"干燥", "DRY"},
    {"偏热", "WARM"},
    {"偏冷", "COOL"},
    {"最高", "H"},
    {"最低", "L"},
    {"降雨", "RAIN"},
    {"风力", "WIND"},
    {"级", ""},
    {"湿度", "HUM"},
    {"更新于", "UPDATED"},
    {"上午", "AM"},
    {"下午", "PM"},
    // 天气
    {"晴", "SUNNY"},
    {"多云", "CLOUDY"},
    {"阴", "OVERCAST"},
    {"小雨", "LIGHT RAIN"},
    {"中雨", "RAIN"},
    {"大雨", "HEAVY RAIN"},
    {"雷阵雨", "STORM"},
    {"雪", "SNOW"},
    {"雾", "FOG"},
    // 设备信息
    {"设备名称", "DEVICE"},
    {"固件版本", "FIRMWARE"},
    {"编译时间", "BUILD"},
    {"MAC 地址", "MAC"},
    {"IP 地址", "IP"},
    {"Wi-Fi", "WI-FI"},
    {"时间同步", "NTP"},
    {"天气", "WEATHER"},
    {"运行时长", "UPTIME"},
    {"传感器", "SENSOR"},
    {"雷达", "RADAR"},
    {"内存", "MEMORY"},
    {"已同步", "SYNCED"},
    {"未同步", "NOT SYNCED"},
    {"正常", "OK"},
    {"异常", "ERROR"},
    {"更新失败", "FAILED"},
    {"未配置", "NOT SET"},
    // 人体状态
    {"休眠", "SLEEP"},
    {"唤醒", "WAKEUP"},
    {"静止", "IDLE"},
    {"移动", "ACTIVE"},
    {"离开", "LEAVING"},
    // 配置页
    {"第 1 步 · 连接 Wi-Fi", "STEP 1  ·  JOIN WI-FI"},
    {"第 2 步 · 打开配置页", "STEP 2  ·  SETUP PAGE"},
    {"密码", "PASSWORD"},
    {"同时长按两键 1.5 秒退出", "HOLD 2 KEYS 1.5S TO EXIT"},
    // 配置状态
    {"等待连接", "WAITING FOR CONNECTION"},
    {"手机已连接", "PHONE CONNECTED"},
    {"正在保存", "SAVING"},
    {"正在连接 Wi-Fi", "CONNECTING TO WI-FI"},
    {"配置成功", "SETUP COMPLETE"},
    {"连接失败", "CONNECTION FAILED"},
    // 失败原因
    {"", ""},
    {"密码错误", "WRONG PASSWORD"},
    {"未找到网络", "NETWORK NOT FOUND"},
    {"连接超时", "TIMEOUT"},
    // 运行时长
    {"%d 天 %02d 小时 %02d 分", "%dd %02dh %02dm"},
};

static_assert(sizeof(kTable) / sizeof(kTable[0]) == static_cast<size_t>(Str::Count), "I18n table size mismatch");

const char *const kWeekZh[] = {"日", "一", "二", "三", "四", "五", "六"};
const char *const kWeekEn[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
const char *const kMonEn[]  = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

}  // namespace

void I18n::setLang(Lang l) { g_lang.store(static_cast<uint8_t>(l)); }

Lang I18n::lang() { return static_cast<Lang>(g_lang.load()); }

const char *I18n::tr(Str s) {
    const auto idx = static_cast<size_t>(s);
    if (idx >= static_cast<size_t>(Str::Count)) return "";
    return zh() ? kTable[idx].zh : kTable[idx].en;
}

const char *I18n::weather(WeatherCond c) {
    return tr(static_cast<Str>(static_cast<int>(Str::WSunny) + static_cast<int>(c)));
}

const char *I18n::presence(Presence p) {
    return tr(static_cast<Str>(static_cast<int>(Str::PSleep) + static_cast<int>(p)));
}

const char *I18n::provState(ProvState s) {
    return tr(static_cast<Str>(static_cast<int>(Str::ProvWaiting) + static_cast<int>(s)));
}

const char *I18n::failReason(ProvFailReason r) {
    return tr(static_cast<Str>(static_cast<int>(Str::FailNone) + static_cast<int>(r)));
}

void I18n::formatDate(char *out, size_t n, const struct tm &t) {
    const int wd = (t.tm_wday >= 0 && t.tm_wday < 7) ? t.tm_wday : 0;
    const int mon = (t.tm_mon >= 0 && t.tm_mon < 12) ? t.tm_mon : 0;
    if (zh()) {
        snprintf(out, n, "%d年%d月%d日   星期%s", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, kWeekZh[wd]);
    } else {
        snprintf(out, n, "%s  ·  %02d %s %d", kWeekEn[wd], t.tm_mday, kMonEn[mon], t.tm_year + 1900);
    }
}

}  // namespace af
