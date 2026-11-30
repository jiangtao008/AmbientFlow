/**
 * @file AppState.cpp
 * @brief 共享快照与 UI 事件队列实现
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "AppState.h"

namespace af {

SemaphoreHandle_t AppState::s_lock    = nullptr;
QueueHandle_t     AppState::s_uiQueue = nullptr;

namespace {
SensorSnapshot  g_sensor;
RadarSnapshot   g_radar;
WeatherSnapshot g_weather;
NetSnapshot     g_net;
TimeSnapshot    g_time;
SystemSnapshot  g_system;
RenderState     g_render;
}  // namespace

void AppState::begin() {
    s_lock    = xSemaphoreCreateMutex();
    s_uiQueue = xQueueCreate(16, sizeof(UiEvent));
}

#define AF_STATE_ACCESSORS(Type, name, setter, var)            \
    Type AppState::name() {                                    \
        LockGuard g(s_lock);                                   \
        return var;                                            \
    }                                                          \
    void AppState::setter(const Type &s) {                     \
        LockGuard g(s_lock);                                   \
        var = s;                                               \
    }

AF_STATE_ACCESSORS(SensorSnapshot, sensor, setSensor, g_sensor)
AF_STATE_ACCESSORS(RadarSnapshot, radar, setRadar, g_radar)
AF_STATE_ACCESSORS(WeatherSnapshot, weather, setWeather, g_weather)
AF_STATE_ACCESSORS(NetSnapshot, net, setNet, g_net)
AF_STATE_ACCESSORS(TimeSnapshot, time, setTime, g_time)
AF_STATE_ACCESSORS(SystemSnapshot, system, setSystem, g_system)
AF_STATE_ACCESSORS(RenderState, render, setRender, g_render)

#undef AF_STATE_ACCESSORS

void AppState::updateSystem(const std::function<void(SystemSnapshot &)> &fn) {
    LockGuard g(s_lock);
    fn(g_system);
}

void AppState::postUi(UiEventType type, int32_t arg) {
    UiEvent ev{type, arg};
    xQueueSend(s_uiQueue, &ev, 0);
}

bool AppState::takeUi(UiEvent &ev) {
    return xQueueReceive(s_uiQueue, &ev, 0) == pdTRUE;
}

}  // namespace af
