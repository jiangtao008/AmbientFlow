/**
 * @file SystemManager.h
 * @brief 系统状态机：人体感应状态、屏幕唤醒/熄屏、按键事件分发（含组合长按）、设备信息收集（需求 2.5 / 3.5 / 3.10）
 * @author Ambient Flow
 * @date 2026-11-30
 */
#pragma once
#include <Arduino.h>
#include "AppConstants.h"

namespace af {

struct DeviceInfo {
    char     name[97] = "";
    char     mac[18] = "";
    char     ip[16] = "";
    char     ssid[33] = "";
    int      rssi = 0;
    bool     wifiConnected = false;
    uint32_t uptimeSec = 0;
    uint32_t freeHeap = 0;
    uint32_t freePsram = 0;
    bool     sensorOk = false;
    bool     radarOk = false;
};

class SystemManager {
public:
    static SystemManager &instance();
    void begin();
    static void task(void *arg);

    static DeviceInfo deviceInfo();
    static const char *buildTime();   // "YYYY-MM-DD HH:MM"

private:
    SystemManager() = default;
    void scanKeys(uint32_t now);
    void updatePresence(uint32_t now);
    void wake();
    void sleep();
    void setPresence(Presence p);

    // 按键
    struct Key {
        int  pin;
        bool stable = false;      // 消抖后的按下状态
        bool raw = false;
        uint32_t changedAt = 0;
    };
    Key m_keys[2] = {{0}, {0}};
    bool m_comboActive = false;   // 本次按键过程中出现过双键同时按下
    bool m_comboFired = false;
    uint32_t m_comboStart = 0;

    // 人体状态机
    Presence m_presence = Presence::Wakeup;
    uint32_t m_stateAt = 0;
    uint32_t m_leaveAt = 0;
    uint32_t m_lastMoveAt = 0;
    bool     m_screenOn = true;
    uint32_t m_cfgRev = UINT32_MAX;
};

}  // namespace af
