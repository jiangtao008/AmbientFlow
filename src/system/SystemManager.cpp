/**
 * @file SystemManager.cpp
 * @brief 系统状态机与按键处理
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "system/SystemManager.h"
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_timer.h>
#include "AppState.h"
#include "config/ConfigManager.h"
#include "display/DisplayManager.h"
#include "pins.h"
#include "provision/ProvisionManager.h"

namespace af {

namespace {
constexpr uint32_t kWakeupHoldMs = 700;     // WAKEUP 持续时间，之后进入 IDLE / ACTIVE
constexpr uint32_t kStillAfterMs = 1500;    // 连续多久未检测到明显移动判为静止
}  // namespace

SystemManager &SystemManager::instance() {
    static SystemManager s;
    return s;
}

const char *SystemManager::buildTime() {
    // __DATE__ = "Nov 30 2026"，__TIME__ = "15:30:28"
    static char buf[20] = "";
    if (!buf[0]) {
        static const char *months = "JanFebMarAprMayJunJulAugSepOctNovDec";
        const char *d = __DATE__;
        char mon[4] = {d[0], d[1], d[2], 0};
        const int m = (strstr(months, mon) - months) / 3 + 1;
        const int day = atoi(d + 4);
        const int year = atoi(d + 7);
        snprintf(buf, sizeof(buf), "%04d-%02d-%02d %.5s", year, m, day, __TIME__);
    }
    return buf;
}

DeviceInfo SystemManager::deviceInfo() {
    DeviceInfo info;
    const AppConfig cfg = ConfigManager::instance().get();
    const NetSnapshot net = AppState::net();
    strlcpy(info.name, cfg.deviceName, sizeof(info.name));
    strlcpy(info.mac, net.mac, sizeof(info.mac));
    strlcpy(info.ip, net.ip, sizeof(info.ip));
    strlcpy(info.ssid, net.ssid, sizeof(info.ssid));
    info.rssi = net.rssi;
    info.wifiConnected = net.connected;
    info.uptimeSec = static_cast<uint32_t>(esp_timer_get_time() / 1000000ULL);
    info.freeHeap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    info.freePsram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    const SensorSnapshot s = AppState::sensor();
    info.sensorOk = s.hasValue && !s.error;
    info.radarOk = AppState::radar().ok;
    return info;
}

void SystemManager::begin() {
    m_keys[0].pin = PIN_KEY1;
    m_keys[1].pin = PIN_KEY2;
    for (auto &k : m_keys) pinMode(k.pin, INPUT);   // 外部下拉，按下为高电平
    m_stateAt = millis();
}

void SystemManager::setPresence(Presence p) {
    if (p == m_presence) return;
    m_presence = p;
    m_stateAt = millis();
    AppState::updateSystem([p](SystemSnapshot &s) { s.presence = p; });
}

void SystemManager::wake() {
    if (m_screenOn) return;
    m_screenOn = true;
    // 背光渐亮 500ms，文字由 UI 延迟 200ms 渐显
    DisplayManager::instance().fadeBacklight(1.0f, kWakeFadeMs);
    AppState::postUi(UiEventType::Wake);
}

void SystemManager::sleep() {
    if (!m_screenOn) return;
    m_screenOn = false;
    // 文字先淡出，背光随后 800ms 渐暗（合计约 1000ms）
    DisplayManager::instance().fadeBacklight(0.0f, kSleepFadeMs - kTextWakeDelay, kTextWakeDelay);
    AppState::postUi(UiEventType::Sleep);
}

void SystemManager::scanKeys(uint32_t now) {
    bool pressed[2];
    bool released[2] = {false, false};
    for (int i = 0; i < 2; ++i) {
        Key &k = m_keys[i];
        const bool raw = digitalRead(k.pin) == HIGH;
        if (raw != k.raw) {
            k.raw = raw;
            k.changedAt = now;
        }
        if (k.stable != k.raw && now - k.changedAt >= kDebounceMs) {
            k.stable = k.raw;
            if (!k.stable) released[i] = true;
        }
        pressed[i] = k.stable;
    }

    // 组合长按：双键同时按下满 kComboHoldMs（1.5 秒）立即触发，期间及松开时不触发单键功能
    if (pressed[0] && pressed[1]) {
        if (!m_comboActive) {
            m_comboActive = true;
            m_comboFired = false;
            m_comboStart = now;
        } else if (!m_comboFired && now - m_comboStart >= kComboHoldMs) {
            m_comboFired = true;
            auto &prov = ProvisionManager::instance();
            if (prov.active()) {
                if (!prov.firstSetup()) prov.requestExit();   // 首次配置必须完成 Wi-Fi 配置
            } else {
                wake();
                prov.requestEnter(false);
            }
        }
    }
    if (!pressed[0] && !pressed[1]) {
        if (m_comboActive) {
            m_comboActive = false;
            return;   // 组合键过程结束，吞掉松开事件
        }
    }
    if (m_comboActive) return;

    for (int i = 0; i < 2; ++i) {
        if (!released[i]) continue;
        if (ProvisionManager::instance().active()) continue;   // 配置页不参与页面 / 主题切换
        if (!m_screenOn) {   // 熄屏时按键只唤醒
            wake();
            setPresence(Presence::Wakeup);
            continue;
        }
        if (m_presence == Presence::Leaving) m_leaveAt = now + ConfigManager::instance().get().leaveDelay * 1000UL;
        AppState::postUi(i == 0 ? UiEventType::NextPage : UiEventType::NextTheme);
    }
}

void SystemManager::updatePresence(uint32_t now) {
    const RadarSnapshot r = AppState::radar();
    const bool provisioning = ProvisionManager::instance().active();
    // 雷达通信异常时按有人处理，避免屏幕永远不亮
    const bool present = !r.ok || r.present;
    if (r.moving) m_lastMoveAt = now;
    const bool moving = r.ok && r.present && now - m_lastMoveAt < kStillAfterMs;
    const uint32_t leaveDelayMs = ConfigManager::instance().get().leaveDelay * 1000UL;

    if (provisioning) wake();   // 配置模式屏幕常亮

    switch (m_presence) {
        case Presence::Sleep:
            if (present || provisioning) {
                wake();
                setPresence(Presence::Wakeup);
            }
            break;
        case Presence::Wakeup:
            if (now - m_stateAt >= kWakeupHoldMs) {
                if (!present) {
                    m_leaveAt = now + leaveDelayMs;
                    setPresence(Presence::Leaving);
                } else {
                    setPresence(moving ? Presence::Active : Presence::Idle);
                }
            }
            break;
        case Presence::Idle:
        case Presence::Active:
            if (!present) {
                m_leaveAt = now + leaveDelayMs;
                setPresence(Presence::Leaving);
            } else {
                setPresence(moving ? Presence::Active : Presence::Idle);
            }
            break;
        case Presence::Leaving:
            if (present) {
                wake();
                setPresence(moving ? Presence::Active : Presence::Idle);
            } else if (!provisioning && static_cast<int32_t>(now - m_leaveAt) >= 0) {
                sleep();
                setPresence(Presence::Sleep);
            }
            break;
    }
}

void SystemManager::task(void *) {
    auto &self = instance();
    auto &disp = DisplayManager::instance();
    // 上电即唤醒：背光渐亮
    self.m_screenOn = false;
    self.wake();
    bool otaChecked = false;
    for (;;) {
        const uint32_t now = millis();
        // OTA 回滚确认：本固件是刚升级上来的（PENDING_VERIFY）且已稳定运行一段时间，标记为有效
        if (!otaChecked && now >= kOtaConfirmMs) {
            otaChecked = true;
            esp_ota_img_states_t st;
            if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
                esp_ota_mark_app_valid_cancel_rollback();
                log_i("[ota] new firmware %s confirmed", AF_FIRMWARE_VERSION);
            }
        }
        auto &cm = ConfigManager::instance();
        if (cm.revision() != self.m_cfgRev) {
            self.m_cfgRev = cm.revision();
            disp.setBrightness(cm.get().brightness);
        }
        self.scanKeys(now);
        self.updatePresence(now);
        disp.tick();
        cm.tick();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

}  // namespace af
