/**
 * @file ProvisionManager.h
 * @brief 配置模式：SoftAP + 随机密码、HTTP Server（Web 配置页面与接口）、Captive Portal DNS、
 *        提交后的 Wi-Fi 连接验证、Web 固件升级 OTA（需求 3.7 / 3.8，接口说明 web/接口说明.md）
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * ProvisionTask 常驻，未进入配置模式时空闲等待；WebServer / DNSServer 为静态对象，反复进出不分配新内存。
 */
#pragma once
#include <Arduino.h>
#include "AppConstants.h"

namespace af {

class ProvisionManager {
public:
    static ProvisionManager &instance();
    void begin();
    static void task(void *arg);

    // 线程安全：由 SystemTask 调用，实际处理在 ProvisionTask 中
    void requestEnter(bool firstSetup);
    void requestExit();
    bool active() const { return m_active; }
    bool firstSetup() const { return m_firstSetup; }

private:
    ProvisionManager() = default;
    void doEnter();
    void doExit();
    void loopActive();
    void setState(ProvState s, ProvFailReason r = ProvFailReason::None);
    void setupRoutes();

    // HTTP 处理
    void handleRoot();
    void handleGetConfig();
    void handlePostConfig();  // 保存除 Wi-Fi 外的配置，立即生效，不重连
    void handlePostWifi();    // 保存 Wi-Fi 并连接（saving -> connecting -> connected / failed）
    void handleStatus();
    void handleScan();
    void handleInfo();
    void handleReboot();
    void handleFactoryReset();
    void handleOtaUpload();   // multipart 分块写入 Flash
    void handleOtaDone();     // 上传结束后返回结果
    void handleArtUpload();   // 艺术展示图片：接收到 PSRAM 暂存区
    void handleArtDone();     // 校验大小后写入 Flash
    void handleArtClear();
    void handleArtGet();      // 读取已设置的图片（RGB565 原始像素），供配置页预览
    void handleNotFound();
    void sendJson(int code, const String &body);
    void touch() { m_lastActivity = millis(); }

    volatile bool m_reqEnter = false;
    volatile bool m_reqExit = false;
    volatile bool m_reqFirst = false;
    volatile bool m_active = false;
    volatile bool m_firstSetup = false;
    bool m_routesReady = false;

    ProvState      m_state = ProvState::Waiting;
    ProvFailReason m_reason = ProvFailReason::None;
    uint32_t m_lastActivity = 0;
    uint32_t m_stateAt = 0;         // 进入当前状态的时间
    uint32_t m_rebootAt = 0;
    bool     m_pendingApply = false;
    int      m_authFails = 0;
    int      m_discSeen = 0;      // 已处理的断开事件数
    char     m_connSsid[33] = "";
    char     m_connIp[16] = "";

    // 扫描缓存
    String   m_scanJson;
    uint32_t m_scanAt = 0;
    bool     m_scanning = false;
    // OTA 上传
    bool        m_otaOk = false;
    const char *m_otaError = "no_file";   // 返回给页面的错误码
    size_t      m_otaMarkerPos = 0;      // 固件标识已匹配的字符数
    uint32_t    m_otaChunks = 0;
    // 艺术展示图片上传
    uint8_t    *m_artBuf = nullptr;      // PSRAM 暂存区，上传开始时分配，结束后释放
    size_t      m_artLen = 0;
    int         m_artSide = -1;
    const char *m_artError = "no_file";
};

}  // namespace af
