/**
 * @file ProvisionManager.cpp
 * @brief 配置模式实现（含 Web 固件升级 OTA、艺术展示图片上传）
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "provision/ProvisionManager.h"
#include <ArduinoJson.h>
#include <DNSServer.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include "AppState.h"
#include "art/ArtStore.h"
#include "assets/web/index_html_gz.h"
#include "config/ConfigManager.h"
#include "net/NetworkManager.h"
#include "net/MqttManager.h"
#include "system/SystemManager.h"

namespace af {

namespace {
WebServer g_server(80);
DNSServer g_dns;
char g_pendingSsid[33] = "";       // POST /api/wifi 已校验、待写入的 Wi-Fi
char g_pendingPass[65] = "";
const IPAddress kApIp(192, 168, 4, 1);
const IPAddress kApMask(255, 255, 255, 0);

constexpr uint32_t kSaveShowMs = 400;        // "正在保存" 至少显示的时间
constexpr uint32_t kConnectTimeoutMs = 20000;
constexpr uint32_t kScanCacheMs = 15000;

// 固件标识：本工程每个固件的只读数据段里都有这串字符（下面的匹配代码引用了它），
// 上传的文件中找不到它就拒绝写入启动分区，防止刷入其他工程的固件。'<' 在串中只出现一次，匹配失败时可直接回退。
constexpr char kFwMarker[] = "<AmbientFlow-firmware-image>";
constexpr size_t kFwMarkerLen = sizeof(kFwMarker) - 1;
constexpr uint32_t kOtaYieldChunks = 8;      // 每写入若干块让出一次 CPU，避免 Core 0 空闲任务看门狗超时

const char *otaErrorCode(uint8_t err) {
    switch (err) {
        case UPDATE_ERROR_SPACE:
        case UPDATE_ERROR_SIZE: return "too_large";
        case UPDATE_ERROR_MAGIC_BYTE:
        case UPDATE_ERROR_READ:
        case UPDATE_ERROR_ACTIVATE: return "invalid_image";
        default: return "write_failed";
    }
}

volatile int g_discReason = 0;
volatile int g_discCount = 0;

// 艺术展示图片：multipart 字段名为 left / right
int artSide(const String &s) { return s == "left" ? 0 : s == "right" ? 1 : -1; }
bool isAuthReason(int r) {
    return r == WIFI_REASON_AUTH_FAIL || r == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT || r == WIFI_REASON_HANDSHAKE_TIMEOUT ||
           r == WIFI_REASON_AUTH_EXPIRE || r == WIFI_REASON_802_1X_AUTH_FAILED || r == WIFI_REASON_MIC_FAILURE;
}
}  // namespace

ProvisionManager &ProvisionManager::instance() {
    static ProvisionManager s;
    return s;
}

void ProvisionManager::begin() {
    WiFi.onEvent(
        [](arduino_event_id_t, arduino_event_info_t info) {
            g_discReason = info.wifi_sta_disconnected.reason;
            g_discCount = g_discCount + 1;
        },
        ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
}

void ProvisionManager::requestEnter(bool firstSetup) {
    m_reqFirst = firstSetup;
    m_reqEnter = true;
}

void ProvisionManager::requestExit() { m_reqExit = true; }

void ProvisionManager::setState(ProvState s, ProvFailReason r) {
    m_state = s;
    m_reason = r;
    m_stateAt = millis();
    AppState::updateSystem([&](SystemSnapshot &sys) {
        sys.provState = s;
        sys.provReason = r;
    });
    AppState::postUi(UiEventType::ProvisionStatus);
}

void ProvisionManager::doEnter() {
    if (m_active) return;
    m_firstSetup = m_reqFirst;
    NetworkManager::instance().setPaused(true);

    // 热点名：AmbientFlow-XXXX（MAC 后 4 位）；密码：每次随机 8 位数字
    uint8_t mac[6];
    WiFi.macAddress(mac);
    char ssid[33], pass[9];
    snprintf(ssid, sizeof(ssid), "AmbientFlow-%02X%02X", mac[4], mac[5]);
    for (int i = 0; i < 8; ++i) pass[i] = static_cast<char>('0' + esp_random() % 10);
    pass[8] = '\0';

    WiFi.mode(WIFI_AP_STA);
    WiFi.softAPConfig(kApIp, kApIp, kApMask);
    WiFi.softAP(ssid, pass, 6, 0, 4);
    g_dns.setErrorReplyCode(DNSReplyCode::NoError);
    g_dns.start(53, "*", kApIp);
    if (!m_routesReady) {
        setupRoutes();
        m_routesReady = true;
    }
    g_server.begin();

    m_active = true;
    m_pendingApply = false;
    m_rebootAt = 0;
    m_scanJson = "";
    m_scanAt = 0;
    m_scanning = false;
    touch();
    AppState::updateSystem([&](SystemSnapshot &sys) {
        sys.provisioning = true;
        sys.firstSetup = m_firstSetup;
        strlcpy(sys.apSsid, ssid, sizeof(sys.apSsid));
        strlcpy(sys.apPass, pass, sizeof(sys.apPass));
    });
    setState(ProvState::Waiting);
    AppState::postUi(UiEventType::ProvisionEnter);
    log_i("[prov] enter, ap %s", ssid);
}

void ProvisionManager::doExit() {
    if (!m_active) return;
    g_server.stop();
    g_dns.stop();
    WiFi.scanDelete();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    m_active = false;
    m_firstSetup = false;
    m_scanJson = "";
    NetworkManager::instance().setPaused(false);
    AppState::updateSystem([](SystemSnapshot &sys) {
        sys.provisioning = false;
        sys.firstSetup = false;
        sys.apPass[0] = '\0';
    });
    AppState::postUi(UiEventType::ProvisionExit);
    log_i("[prov] exit");
}

void ProvisionManager::loopActive() {
    g_dns.processNextRequest();
    g_server.handleClient();
    const uint32_t now = millis();

    // 手机连接状态
    const int stations = WiFi.softAPgetStationNum();
    if (stations > 0 && m_state == ProvState::Waiting) touch();   // 手机刚连上算一次操作
    if (m_state == ProvState::Waiting && stations > 0) setState(ProvState::PhoneConnected);
    else if (m_state == ProvState::PhoneConnected && stations == 0) setState(ProvState::Waiting);

    // 提交后：保存 -> 连接
    if (m_state == ProvState::Saving && m_pendingApply && now - m_stateAt >= kSaveShowMs) {
        m_pendingApply = false;
        // 以当前配置为基准只替换 Wi-Fi，期间通过 /api/config 保存的其他配置不会被覆盖
        AppConfig cfg = ConfigManager::instance().get();
        strlcpy(cfg.ssid, g_pendingSsid, sizeof(cfg.ssid));
        strlcpy(cfg.password, g_pendingPass, sizeof(cfg.password));
        ConfigManager::instance().apply(cfg);
        strlcpy(m_connSsid, cfg.ssid, sizeof(m_connSsid));
        m_connIp[0] = '\0';
        m_authFails = 0;
        g_discCount = 0;
        g_discReason = 0;
        m_discSeen = 0;
        WiFi.disconnect(false, false);
        WiFi.begin(cfg.ssid, cfg.password[0] ? cfg.password : nullptr);
        setState(ProvState::Connecting);
    } else if (m_state == ProvState::Connecting) {
        touch();
        if (WiFi.status() == WL_CONNECTED) {
            strlcpy(m_connIp, WiFi.localIP().toString().c_str(), sizeof(m_connIp));
            setState(ProvState::Success);
        } else {
            if (g_discCount != m_discSeen) {
                m_discSeen = g_discCount;
                if (isAuthReason(g_discReason)) ++m_authFails;
            }
            ProvFailReason reason = ProvFailReason::None;
            if (m_authFails >= 2) reason = ProvFailReason::Auth;
            else if (now - m_stateAt >= kConnectTimeoutMs) {
                reason = isAuthReason(g_discReason)               ? ProvFailReason::Auth
                         : g_discReason == WIFI_REASON_NO_AP_FOUND ? ProvFailReason::NotFound
                                                                   : ProvFailReason::Timeout;
            }
            if (reason != ProvFailReason::None) {
                WiFi.disconnect(false, false);
                setState(ProvState::Failed, reason);
                log_w("[prov] connect failed, reason %d", g_discReason);
            }
        }
    } else if (m_state == ProvState::Success && now - m_stateAt >= kProvisionDoneHoldMs) {
        doExit();   // 保持热点 3 秒让页面拿到结果后切回正常页面
        return;
    }

    // 非首次配置：10 分钟无操作自动退出
    if (!m_firstSetup && now - m_lastActivity > kProvisionIdleMs) {
        log_i("[prov] idle timeout");
        doExit();
        return;
    }
    if (m_rebootAt && static_cast<int32_t>(now - m_rebootAt) >= 0) ESP.restart();
}

void ProvisionManager::task(void *) {
    auto &self = instance();
    for (;;) {
        if (self.m_reqEnter) {
            self.m_reqEnter = false;
            self.doEnter();
        }
        if (self.m_reqExit) {
            self.m_reqExit = false;
            self.doExit();   // 不保存未提交的修改
        }
        if (self.m_active) {
            self.loopActive();
            vTaskDelay(pdMS_TO_TICKS(2));
        } else {
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }
}

// ---------------- HTTP ----------------

void ProvisionManager::setupRoutes() {
    g_server.on("/", HTTP_GET, [this] { handleRoot(); });
    g_server.on("/index.html", HTTP_GET, [this] { handleRoot(); });
    g_server.on("/api/config", HTTP_GET, [this] { handleGetConfig(); });
    g_server.on("/api/config", HTTP_POST, [this] { handlePostConfig(); });
    g_server.on("/api/wifi", HTTP_POST, [this] { handlePostWifi(); });
    g_server.on("/api/status", HTTP_GET, [this] { handleStatus(); });
    g_server.on("/api/scan", HTTP_GET, [this] { handleScan(); });
    g_server.on("/api/info", HTTP_GET, [this] { handleInfo(); });
    g_server.on("/api/reboot", HTTP_POST, [this] { handleReboot(); });
    g_server.on("/api/factory-reset", HTTP_POST, [this] { handleFactoryReset(); });
    g_server.on("/api/ota", HTTP_POST, [this] { handleOtaDone(); }, [this] { handleOtaUpload(); });
    g_server.on("/api/art", HTTP_POST, [this] { handleArtDone(); }, [this] { handleArtUpload(); });
    g_server.on("/api/art/clear", HTTP_POST, [this] { handleArtClear(); });
    g_server.on("/api/art", HTTP_GET, [this] { handleArtGet(); });
    g_server.onNotFound([this] { handleNotFound(); });
}

void ProvisionManager::sendJson(int code, const String &body) {
    g_server.sendHeader("Cache-Control", "no-store");
    g_server.send(code, "application/json; charset=utf-8", body);
}

void ProvisionManager::handleRoot() {
    touch();
    g_server.sendHeader("Content-Encoding", "gzip");
    g_server.sendHeader("Cache-Control", "no-store");
    g_server.send_P(200, "text/html; charset=utf-8", reinterpret_cast<const char *>(kIndexHtmlGz), kIndexHtmlGzLen);
}

void ProvisionManager::handleNotFound() {
    // Captive Portal：所有探测地址（/generate_204、/hotspot-detect.html 等）与外部域名都跳转到配置页
    touch();
    g_server.sendHeader("Location", "http://192.168.4.1/", true);
    g_server.send(302, "text/plain", "");
}

void ProvisionManager::handleGetConfig() {
    touch();
    JsonDocument doc;
    ConfigManager::instance().toJson(ConfigManager::instance().get(), doc);
    const ArtStore &art = ArtStore::instance();
    doc["art"]["supported"] = art.supported();
    doc["art"]["left"] = art.has(0);
    doc["art"]["right"] = art.has(1);
    String out;
    serializeJson(doc, out);
    sendJson(200, out);
}

void ProvisionManager::handlePostConfig() {
    touch();
    JsonDocument in;
    if (deserializeJson(in, g_server.arg("plain")) != DeserializationError::Ok) {
        sendJson(400, "{\"ok\":false,\"errors\":{}}");
        return;
    }
    JsonDocument res;
    JsonObject errors = res["errors"].to<JsonObject>();
    AppConfig out;
    if (!ConfigManager::instance().fromJson(in.as<JsonVariantConst>(), ConfigManager::instance().get(), out, errors)) {
        res["ok"] = false;
        String body;
        serializeJson(res, body);
        sendJson(400, body);
        return;
    }
    // 只保存配置并立即生效：Wi-Fi 保持不变、不重连，设备继续停留在配置模式
    ConfigManager::instance().apply(out);
    sendJson(200, "{\"ok\":true}");
}

void ProvisionManager::handlePostWifi() {
    touch();
    JsonDocument in;
    if (deserializeJson(in, g_server.arg("plain")) != DeserializationError::Ok) {
        sendJson(400, "{\"ok\":false,\"errors\":{}}");
        return;
    }
    if (m_state == ProvState::Saving || m_state == ProvState::Connecting) {
        sendJson(409, "{\"ok\":false,\"errors\":{}}");   // 上一次连接尚未结束
        return;
    }
    const AppConfig base = ConfigManager::instance().get();
    const char *lang = in["lang"] | (base.lang == Lang::Zh ? "zh" : "en");
    JsonDocument res;
    JsonObject errors = res["errors"].to<JsonObject>();
    AppConfig out = base;
    if (!ConfigManager::instance().wifiFromJson(in["wifi"], strcmp(lang, "en") != 0, base, out, errors)) {
        res["ok"] = false;
        String body;
        serializeJson(res, body);
        sendJson(400, body);
        return;
    }
    strlcpy(g_pendingSsid, out.ssid, sizeof(g_pendingSsid));
    strlcpy(g_pendingPass, out.password, sizeof(g_pendingPass));
    m_pendingApply = true;
    setState(ProvState::Saving);
    sendJson(200, "{\"ok\":true}");
}

void ProvisionManager::handleStatus() {
    touch();
    JsonDocument doc;
    switch (m_state) {
        case ProvState::Saving: doc["state"] = "saving"; break;
        case ProvState::Connecting:
            doc["state"] = "connecting";
            doc["ssid"] = m_connSsid;
            break;
        case ProvState::Success:
            doc["state"] = "connected";
            doc["ssid"] = m_connSsid;
            doc["ip"] = m_connIp;
            break;
        case ProvState::Failed:
            doc["state"] = "failed";
            doc["reason"] = m_reason == ProvFailReason::Auth ? "auth" : m_reason == ProvFailReason::NotFound ? "not_found" : "timeout";
            break;
        default: doc["state"] = "idle"; break;
    }
    String out;
    serializeJson(doc, out);
    sendJson(200, out);
}

void ProvisionManager::handleScan() {
    touch();
    const uint32_t now = millis();
    if (!m_scanJson.isEmpty() && now - m_scanAt < kScanCacheMs) {
        sendJson(200, m_scanJson);
        return;
    }
    const int16_t n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING) {
        sendJson(200, "{\"scanning\":true}");
        return;
    }
    if (n >= 0 && m_scanning) {
        JsonDocument doc;
        JsonArray arr = doc["networks"].to<JsonArray>();
        for (int i = 0; i < n; ++i) {
            const String ssid = WiFi.SSID(i);
            if (ssid.isEmpty()) continue;   // 隐藏网络不返回
            JsonObject o = arr.add<JsonObject>();
            o["ssid"] = ssid;
            o["rssi"] = WiFi.RSSI(i);
            o["secure"] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
        }
        WiFi.scanDelete();
        m_scanning = false;
        m_scanJson = "";
        serializeJson(doc, m_scanJson);
        m_scanAt = now;
        sendJson(200, m_scanJson);
        return;
    }
    // 未开始或上次失败：发起异步扫描
    WiFi.scanDelete();
    WiFi.scanNetworks(true, false);
    m_scanning = true;
    sendJson(200, "{\"scanning\":true}");
}

void ProvisionManager::handleInfo() {
    touch();
    const DeviceInfo info = SystemManager::deviceInfo();
    JsonDocument doc;
    doc["name"] = info.name;
    doc["firmware"] = AF_FIRMWARE_VERSION;
    doc["build"] = SystemManager::buildTime();
    doc["mac"] = info.mac;
    doc["ip"] = info.ip;
    doc["ssid"] = info.ssid;
    doc["rssi"] = info.rssi;
    doc["uptime"] = info.uptimeSec;
    doc["freeHeap"] = info.freeHeap;
    doc["freePsram"] = info.freePsram;
    doc["sensorOk"] = info.sensorOk;
    doc["radarOk"] = info.radarOk;
    doc["mqtt"] = MqttManager::stateKey(MqttManager::instance().state());
    String out;
    serializeJson(doc, out);
    sendJson(200, out);
}

void ProvisionManager::handleReboot() {
    sendJson(200, "{\"ok\":true}");
    m_rebootAt = millis() + 500;
}

void ProvisionManager::handleFactoryReset() {
    ConfigManager::instance().factoryReset();
    ArtStore::instance().clearAll();
    sendJson(200, "{\"ok\":true}");
    m_rebootAt = millis() + 500;
}

void ProvisionManager::handleOtaUpload() {
    touch();
    HTTPUpload &up = g_server.upload();
    switch (up.status) {
        case UPLOAD_FILE_START:
            m_otaOk = false;
            m_otaError = nullptr;
            m_otaMarkerPos = 0;
            m_otaChunks = 0;
            if (Update.isRunning()) Update.abort();
            // 大小未知时按目标分区大小准备，超出分区会报 UPDATE_ERROR_SPACE
            if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) m_otaError = "no_partition";
            log_i("[ota] start %s", up.filename.c_str());
            break;
        case UPLOAD_FILE_WRITE:
            if (m_otaError) break;
            for (size_t i = 0; i < up.currentSize && m_otaMarkerPos < kFwMarkerLen; ++i) {
                const char c = static_cast<char>(up.buf[i]);
                if (c == kFwMarker[m_otaMarkerPos]) ++m_otaMarkerPos;
                else m_otaMarkerPos = c == kFwMarker[0] ? 1 : 0;
            }
            if (Update.write(up.buf, up.currentSize) != up.currentSize) {
                m_otaError = otaErrorCode(Update.getError());
                Update.abort();
                log_w("[ota] write failed: %s", m_otaError);
            }
            if (++m_otaChunks % kOtaYieldChunks == 0) vTaskDelay(1);
            break;
        case UPLOAD_FILE_END:
            if (m_otaError) break;
            if (m_otaMarkerPos < kFwMarkerLen) {
                m_otaError = "invalid_image";
                Update.abort();
                log_w("[ota] marker not found, rejected");
                break;
            }
            // end() 校验镜像（魔数、校验和、SHA256、芯片型号）并把它设为下次启动分区
            if (Update.end(true)) {
                m_otaOk = true;
                log_i("[ota] done, %u bytes", static_cast<unsigned>(up.totalSize));
            } else {
                m_otaError = otaErrorCode(Update.getError());
                log_w("[ota] verify failed: %s", m_otaError);
            }
            break;
        case UPLOAD_FILE_ABORTED:
            Update.abort();
            m_otaError = "aborted";
            log_w("[ota] upload aborted");
            break;
    }
}

void ProvisionManager::handleOtaDone() {
    touch();
    if (m_otaOk) {
        sendJson(200, "{\"ok\":true}");
        m_rebootAt = millis() + kOtaRebootDelayMs;
    } else {
        sendJson(400, String("{\"ok\":false,\"error\":\"") + (m_otaError ? m_otaError : "no_file") + "\"}");
    }
    m_otaOk = false;
    m_otaError = "no_file";
}

// ---------------- 艺术展示图片 ----------------

void ProvisionManager::handleArtUpload() {
    touch();
    HTTPUpload &up = g_server.upload();
    switch (up.status) {
        case UPLOAD_FILE_START:
            if (m_artBuf) heap_caps_free(m_artBuf);
            m_artBuf = nullptr;
            m_artLen = 0;
            m_artError = nullptr;
            m_artSide = artSide(up.name);
            if (!ArtStore::instance().supported()) m_artError = "no_partition";
            else if (m_artSide < 0) m_artError = "bad_side";
            else if (!(m_artBuf = static_cast<uint8_t *>(heap_caps_malloc(ArtStore::kPixelBytes, MALLOC_CAP_SPIRAM))))
                m_artError = "no_memory";
            break;
        case UPLOAD_FILE_WRITE:
            if (m_artError) break;
            if (m_artLen + up.currentSize > ArtStore::kPixelBytes) {
                m_artError = "bad_size";
                break;
            }
            memcpy(m_artBuf + m_artLen, up.buf, up.currentSize);
            m_artLen += up.currentSize;
            break;
        case UPLOAD_FILE_END:
            if (!m_artError && m_artLen != ArtStore::kPixelBytes) m_artError = "bad_size";
            break;
        case UPLOAD_FILE_ABORTED:
            m_artError = "aborted";
            break;
    }
}

void ProvisionManager::handleArtDone() {
    touch();
    // 大小校验通过后才擦写 Flash，失败时原图片保持不变
    const char *err = m_artError ? m_artError : !m_artBuf ? "no_file" : nullptr;
    if (!err && !ArtStore::instance().save(m_artSide, m_artBuf)) err = "write_failed";
    if (m_artBuf) heap_caps_free(m_artBuf);
    m_artBuf = nullptr;
    m_artLen = 0;
    m_artError = "no_file";
    if (err) {
        log_w("[art] upload rejected: %s", err);
        sendJson(400, String("{\"ok\":false,\"error\":\"") + err + "\"}");
    } else {
        sendJson(200, "{\"ok\":true}");
    }
}

void ProvisionManager::handleArtClear() {
    touch();
    const int side = artSide(g_server.arg("side"));
    if (side < 0 || !ArtStore::instance().supported()) {
        sendJson(400, "{\"ok\":false}");
        return;
    }
    ArtStore::instance().clear(side);
    sendJson(200, "{\"ok\":true}");
}

void ProvisionManager::handleArtGet() {
    touch();
    const int side = artSide(g_server.arg("side"));
    const ArtStore &art = ArtStore::instance();
    if (side < 0 || !art.has(side)) {
        sendJson(404, "{\"ok\":false}");
        return;
    }
    // 像素缓冲只在本任务（save / clear）中修改，渲染任务只读，这里直接发送无需加锁
    g_server.sendHeader("Cache-Control", "no-store");
    g_server.send_P(200, "application/octet-stream", reinterpret_cast<const char *>(art.pixels(side)), ArtStore::kPixelBytes);
}

}  // namespace af
