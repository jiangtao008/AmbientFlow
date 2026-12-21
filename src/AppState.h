/**
 * @file AppState.h
 * @brief 任务间共享的数据快照与 UI 事件队列
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * 每个模块只写自己的快照，读方整体拷贝；一把互斥锁保护全部快照（结构体都很小，拷贝开销可忽略）。
 */
#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/queue.h>
#include <time.h>
#include <functional>
#include "AppConstants.h"

namespace af {

struct SensorSnapshot {
    bool     hasValue = false;     // 至少有过一次有效数据
    bool     error    = false;     // 当前处于异常状态
    float    temp     = 0;         // 已补偿的温度（°C）
    float    hum      = 0;         // 已补偿的湿度（%RH，0~100）
    uint32_t lastOkMs = 0;
};

struct RadarSnapshot {
    bool     ok          = false;  // 通信正常
    bool     present     = false;  // 有人（已考虑最大检测距离）
    bool     moving      = false;  // 运动能量超过灵敏度阈值
    float    distance    = 0;      // 目标距离（米）
    uint8_t  moveEnergy  = 0;      // 0~100
    uint8_t  stillEnergy = 0;      // 0~100
    int8_t   trend       = 0;      // 1 靠近 / -1 远离 / 0 无明显趋势
};

struct WeatherSnapshot {
    bool        valid     = false;
    WeatherCond cond      = WeatherCond::Cloudy;
    float       temp      = 0;
    float       hi        = 0;
    float       lo        = 0;
    int         rainProb  = 0;      // %（仅 Open-Meteo）
    float       wind      = 0;      // m/s（仅 Open-Meteo）
    int         humidity  = -1;     // 室外湿度 %，-1 表示无数据（如心知免费版）
    char        windPower[8] = "";  // 风力级别（ASCII），"≤"/"≥" 已转为 "<="/">="，如 "<=3"、"4-5"；空串表示无数据
    time_t      updatedAt = 0;      // 最近一次成功更新（本地时间戳）
    bool        lastOk    = true;   // 最近一次请求是否成功
    bool        configured = false; // 当前平台所需参数是否齐全（见 WeatherService::configured）
};

struct NetSnapshot {
    bool     connected = false;
    char     ssid[33]  = {0};
    int      rssi      = 0;
    char     ip[16]    = {0};
    char     mac[18]   = {0};
};

struct TimeSnapshot {
    bool   synced   = false;
    time_t lastSync = 0;
};

struct SystemSnapshot {
    Presence presence   = Presence::Wakeup;
    bool     provisioning = false;
    bool     firstSetup = false;          // 首次配置（无有效 Wi-Fi）
    ProvState provState = ProvState::Waiting;
    ProvFailReason provReason = ProvFailReason::None;
    char     apSsid[33] = {0};
    char     apPass[9]  = {0};
};

// UI 与背景渲染之间共享的页面过渡状态（由 UI 任务写入）
struct RenderState {
    PageId   page       = PageId::Home;
    PageId   prevPage   = PageId::Home;
    uint32_t pageT0     = 0;     // 页面切换开始时刻（millis）
    ThemeId  theme      = ThemeId::Fluid;
    ThemeId  prevTheme  = ThemeId::Fluid;
    uint32_t themeT0    = 0;
    bool     textVisible = true;   // 文字层渐显（唤醒）/ 渐隐（熄屏）
    uint32_t textT0     = 0;
};

enum class UiEventType : uint8_t {
    NextPage,          // KEY1
    NextTheme,         // KEY2
    ConfigChanged,     // 配置已更新（语言、主题、默认页面等）
    ProvisionEnter,
    ProvisionExit,
    ProvisionStatus,   // 配置模式状态变化
    Wake,              // 背光渐亮 + 文字渐显
    Sleep,             // 文字淡出 + 背光渐暗
};

struct UiEvent {
    UiEventType type;
    int32_t     arg = 0;
};

class AppState {
public:
    static void begin();

    static SensorSnapshot  sensor();
    static void            setSensor(const SensorSnapshot &s);
    static RadarSnapshot   radar();
    static void            setRadar(const RadarSnapshot &s);
    static WeatherSnapshot weather();
    static void            setWeather(const WeatherSnapshot &s);
    static NetSnapshot     net();
    static void            setNet(const NetSnapshot &s);
    static TimeSnapshot    time();
    static void            setTime(const TimeSnapshot &s);
    static SystemSnapshot  system();
    static void            setSystem(const SystemSnapshot &s);
    // 读-改-写：多个模块各自修改 SystemSnapshot 的不同字段时使用
    static void            updateSystem(const std::function<void(SystemSnapshot &)> &fn);
    static RenderState     render();
    static void            setRender(const RenderState &s);

    // 投递 UI 事件（任意任务可调用，不阻塞）
    static void postUi(UiEventType type, int32_t arg = 0);
    static bool takeUi(UiEvent &ev);

private:
    static SemaphoreHandle_t s_lock;
    static QueueHandle_t     s_uiQueue;
};

// 互斥锁 RAII 守卫
class LockGuard {
public:
    explicit LockGuard(SemaphoreHandle_t m) : m_(m) { xSemaphoreTake(m_, portMAX_DELAY); }
    ~LockGuard() { xSemaphoreGive(m_); }
    LockGuard(const LockGuard &) = delete;
    LockGuard &operator=(const LockGuard &) = delete;
private:
    SemaphoreHandle_t m_;
};

}  // namespace af
