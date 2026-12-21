/**
 * @file main.cpp
 * @brief 流境（Ambient Flow）固件入口：模块初始化与 FreeRTOS 任务创建（需求 7.3）
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * | 任务          | 核心 | 优先级 | 职责                                   |
 * |---------------|------|--------|----------------------------------------|
 * | UITask        | 1    | 3      | LVGL、页面、动效（唯一调用 LVGL 的任务）|
 * | SystemTask    | 1    | 4      | 按键、人体状态机、背光渐变、配置延迟写入 |
 * | AnimationTask | 0    | 1      | 背景艺术帧渲染                         |
 * | SensorTask    | 0    | 3      | DHT20 采集                             |
 * | RadarTask     | 0    | 3      | LD2410D 解析                           |
 * | NetworkTask   | 0    | 2      | Wi-Fi、NTP、天气、MQTT 推送            |
 * | ProvisionTask | 0    | 3      | 配置模式 HTTP Server 与 DNS（常驻，空闲时休眠） |
 */
#include <Arduino.h>
#include <esp_heap_caps.h>
#include "AppState.h"
#include "anim/AnimationManager.h"
#include "art/ArtStore.h"
#include "config/ConfigManager.h"
#include "display/DisplayManager.h"
#include "history/HistoryManager.h"
#include "net/NetworkManager.h"
#include "provision/ProvisionManager.h"
#include "radar/RadarManager.h"
#include "sensor/SensorManager.h"
#include "system/SystemManager.h"
#include "ui/I18n.h"
#include "ui/UIManager.h"

using namespace af;
// 覆盖 Arduino 核心的弱符号：启动时不要立即把 OTA 新固件标记为有效，
// 由 SystemTask 在稳定运行 kOtaConfirmMs 后确认；确认前复位或崩溃，bootloader 会回滚到上一个固件。
extern "C" bool verifyRollbackLater() { return true; }

namespace {
void startTask(TaskFunction_t fn, const char *name, uint32_t stack, UBaseType_t prio, BaseType_t core) {
    if (xTaskCreatePinnedToCore(fn, name, stack, nullptr, prio, nullptr, core) != pdPASS) {
        log_e("[main] create task %s failed", name);
    }
}
}  // namespace

void setup() {
    Serial.begin(115200);
    log_i("[main] Ambient Flow %s, build %s", AF_FIRMWARE_VERSION, SystemManager::buildTime());
    if (!psramFound()) log_e("[main] PSRAM not found, background animation disabled");

    AppState::begin();
    ConfigManager::instance().begin();
    const AppConfig cfg = ConfigManager::instance().get();
    I18n::setLang(cfg.lang);
    HistoryManager::instance().begin();

    NetworkManager::instance().begin();
    ProvisionManager::instance().begin();
    DisplayManager::instance().begin();
    DisplayManager::instance().setBrightness(cfg.brightness);
    ArtStore::instance().begin();
    const bool animOk = AnimationManager::instance().begin();
    if (!animOk) log_e("[main] animation buffers alloc failed");
    SensorManager::instance().begin();
    RadarManager::instance().begin();
    SystemManager::instance().begin();

    startTask(UIManager::task, "UITask", 12 * 1024, 3, 1);
    startTask(SystemManager::task, "SystemTask", 4 * 1024, 4, 1);
    if (animOk) startTask(AnimationManager::task, "AnimationTask", 8 * 1024, 1, 0);
    startTask(SensorManager::task, "SensorTask", 4 * 1024, 3, 0);
    startTask(RadarManager::task, "RadarTask", 4 * 1024, 3, 0);
    startTask(NetworkManager::task, "NetworkTask", 12 * 1024, 2, 0);
    startTask(ProvisionManager::task, "ProvisionTask", 8 * 1024, 3, 0);

    // 首次启动（NVS 中没有有效的 Wi-Fi 配置）自动进入配置模式
    if (!cfg.hasWifi()) ProvisionManager::instance().requestEnter(true);

    log_i("[main] started, heap %u, psram %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
          (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

void loop() {
    // 业务全部在 FreeRTOS 任务中运行
    vTaskDelete(nullptr);
}
