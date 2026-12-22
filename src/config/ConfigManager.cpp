/**
 * @file ConfigManager.cpp
 * @brief 配置持久化（NVS / Preferences）与 Web 接口 JSON 校验
 * @author Ambient Flow
 * @date 2026-11-30
 */
#include "config/ConfigManager.h"
#include <Preferences.h>
#include <esp_mac.h>
#include <math.h>
#include "AppState.h"

namespace af {

namespace {

constexpr const char *kNs = "af";

const char *const kThemeKeys[] = {"fluid", "aurora", "particle", "wave", "nebula", "blossom", "ink", "crt", "matrix"};
const char *const kPageKeys[]  = {"A", "B", "C", "D"};
const char *const kSpeedKeys[] = {"slow", "normal", "fast"};
const char *const kSensKeys[]  = {"low", "medium", "high"};
const char *const kLocKeys[]   = {"ip", "city", "latlon"};
const float kMaxDistances[]    = {0, 1, 1.5f, 2, 2.5f, 3, 4, 5};

// Web 页面校验提示（由浏览器显示，不经过设备字库）
enum class Err { Ssid, Password, Tz, Ntp, City, CityRequired, LatLon, LatLonRequired, LocUnsupported, QwHost, Interval, Invalid, Brightness, LeaveDelay, TempOffset, HumOffset, Name,
                 MqttHost, MqttPort, MqttTopic, MqttInterval };
struct ErrText {
    const char *zh;
    const char *en;
};
const ErrText kErrors[] = {
    {"请填写 Wi-Fi 名称（1～32 字节）", "SSID must be 1-32 bytes"},
    {"密码长度应为 8～64 位", "Password must be 8-64 characters"},
    {"时区无效", "Invalid time zone"},
    {"NTP 服务器地址无效", "Invalid NTP server"},
    {"地区名最多 48 个字符", "Region name must be at most 48 characters"},
    {"请填写地区名", "Region name is required"},
    {"经纬度需同时填写，纬度 -90～90，经度 -180～180", "Latitude (-90~90) and longitude (-180~180) are both required"},
    {"请填写经纬度", "Latitude and longitude are required"},
    {"当前天气平台不支持该位置方式", "This location mode is not supported by the selected provider"},
    {"请填写有效的 API Host", "Enter a valid API Host"},
    {"更新间隔只能是 15 / 30 / 60 分钟", "Interval must be 15 / 30 / 60 minutes"},
    {"取值无效", "Invalid value"},
    {"亮度范围为 10%～100%", "Brightness must be 10%-100%"},
    {"无人关闭延时范围为 10～300 秒", "Delay must be 10-300 seconds"},
    {"温度补偿范围为 -5.0～+5.0°C", "Temperature offset must be -5.0 to +5.0°C"},
    {"湿度补偿范围为 -10～+10%RH", "Humidity offset must be -10 to +10%RH"},
    {"设备名称为 1～24 个字符", "Device name must be 1-24 characters"},
    {"请填写有效的服务器地址", "Enter a valid server address"},
    {"端口范围为 1～65535", "Port must be 1-65535"},
    {"主题为 1～127 字节，不能包含 + 或 #", "Topic must be 1-127 bytes without + or #"},
    {"推送间隔范围为 10～3600 秒", "Interval must be 10-3600 seconds"},
};

size_t utf8Chars(const char *s) {
    size_t n = 0;
    for (; *s; ++s)
        if ((static_cast<uint8_t>(*s) & 0xC0) != 0x80) ++n;
    return n;
}

template <size_t N>
void copyStr(char (&dst)[N], const char *src) {
    strlcpy(dst, src ? src : "", N);
}

template <size_t N>
int indexOf(const char *const (&keys)[N], const char *v) {
    if (!v) return -1;
    for (size_t i = 0; i < N; ++i)
        if (strcmp(keys[i], v) == 0) return static_cast<int>(i);
    return -1;
}

bool validHost(const char *s) {
    const size_t n = strlen(s);
    if (n == 0 || n > 63) return false;
    for (size_t i = 0; i < n; ++i) {
        const char c = s[i];
        const bool alnum = isalnum(static_cast<unsigned char>(c));
        if (!alnum && c != '.' && c != '-') return false;
        if ((i == 0 || i == n - 1) && !alnum) return false;
    }
    return true;
}

// MQTT 发布主题：1～127 字节，不含通配符 + #
bool validTopic(const char *s) {
    const size_t n = strlen(s);
    return n >= 1 && n <= 127 && !strpbrk(s, "+#");
}

// 默认主题 ambientflow/<MAC 后 4 位>/state，与热点名 AmbientFlow-XXXX 对应
void fillDefaultTopic(AppConfig &c) {
    if (c.mqttTopic[0]) return;
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(c.mqttTopic, sizeof(c.mqttTopic), "ambientflow/%02x%02x/state", mac[4], mac[5]);
}

}  // namespace

ConfigManager &ConfigManager::instance() {
    static ConfigManager s;
    return s;
}

const char *ConfigManager::themeKey(ThemeId t) {
    const auto i = static_cast<size_t>(t);
    return i < static_cast<size_t>(ThemeId::Count) ? kThemeKeys[i] : kThemeKeys[0];
}

const char *ConfigManager::pageKey(PageId p) {
    const auto i = static_cast<size_t>(p);
    return i < 4 ? kPageKeys[i] : kPageKeys[0];
}

void ConfigManager::begin() {
    m_lock = xSemaphoreCreateMutex();
    load();
}

AppConfig ConfigManager::get() {
    LockGuard g(m_lock);
    return m_cfg;
}

void ConfigManager::load() {
    Preferences p;
    AppConfig c;  // 默认值
    if (!p.begin(kNs, true)) {
        log_w("[config] nvs namespace missing, using defaults");
        fillDefaultTopic(c);
        LockGuard g(m_lock);
        m_cfg = c;
        return;
    }
    const uint8_t ver = p.getUChar("ver", 0);
    if (ver > kConfigVersion) log_w("[config] newer config version %u, reading known keys only", ver);

    // 逐项读取并校验，缺失或非法时保留默认值
    if (p.isKey("ssid")) p.getString("ssid", c.ssid, sizeof(c.ssid));
    if (p.isKey("pass")) p.getString("pass", c.password, sizeof(c.password));
    if (p.isKey("tzid")) p.getString("tzid", c.tzId, sizeof(c.tzId));
    if (p.isKey("tz")) p.getString("tz", c.tz, sizeof(c.tz));
    if (!c.tz[0]) copyStr(c.tz, "CST-8");
    if (p.isKey("ntp")) p.getString("ntp", c.ntp, sizeof(c.ntp));
    if (!validHost(c.ntp)) copyStr(c.ntp, "ntp.aliyun.com");
    c.hour24 = p.getBool("h24", true);

    const uint8_t wsrc = p.getUChar("wsrc", 0);
    c.weatherSource = wsrc < kWeatherSourceCount ? static_cast<WeatherSource>(wsrc) : WeatherSource::Amap;
    const uint8_t wloc = p.getUChar("wloc", 0);
    c.weatherLoc = wloc <= 2 ? static_cast<WeatherLoc>(wloc) : WeatherLoc::Ip;
    if (p.isKey("city")) p.getString("city", c.city, sizeof(c.city));
    c.hasLatLon = p.getBool("hasll", false);
    c.lat = p.getFloat("lat", 0);
    c.lon = p.getFloat("lon", 0);
    if (c.hasLatLon && (fabsf(c.lat) > 90 || fabsf(c.lon) > 180)) c.hasLatLon = false;
    for (size_t i = 0; i < kWeatherSourceCount; ++i)
        if (p.isKey(kWeatherSources[i].nvsKey)) p.getString(kWeatherSources[i].nvsKey, c.apiKeys[i], sizeof(c.apiKeys[i]));
    if (p.isKey("qwhost")) p.getString("qwhost", c.qwHost, sizeof(c.qwHost));
    if (c.qwHost[0] && !validHost(c.qwHost)) c.qwHost[0] = '\0';
    const uint8_t wint = p.getUChar("wint", 60);
    c.weatherInterval = (wint == 15 || wint == 30 || wint == 60) ? wint : 60;

    c.mqttEnabled = p.getBool("mqen", false);
    if (p.isKey("mqhost")) p.getString("mqhost", c.mqttHost, sizeof(c.mqttHost));
    if (c.mqttHost[0] && !validHost(c.mqttHost)) c.mqttHost[0] = '\0';
    const uint16_t mport = p.getUShort("mqport", 1883);
    c.mqttPort = mport ? mport : 1883;
    if (p.isKey("mqtopic")) p.getString("mqtopic", c.mqttTopic, sizeof(c.mqttTopic));
    if (!validTopic(c.mqttTopic)) c.mqttTopic[0] = '\0';
    fillDefaultTopic(c);
    const uint16_t mint = p.getUShort("mqint", 60);
    c.mqttInterval = (mint >= 10 && mint <= 3600) ? mint : 60;
    c.haDiscovery = p.getBool("mqha", true);

    const uint8_t lang = p.getUChar("lang", 0);
    c.lang = lang <= 1 ? static_cast<Lang>(lang) : Lang::Zh;
    const uint8_t theme = p.getUChar("theme", 0);
    c.theme = theme < static_cast<uint8_t>(ThemeId::Count) ? static_cast<ThemeId>(theme) : ThemeId::Fluid;
    const uint8_t br = p.getUChar("bright", 80);
    c.brightness = (br >= 10 && br <= 100) ? br : 80;
    const uint8_t spd = p.getUChar("aspd", 1);
    c.animSpeed = spd <= 2 ? static_cast<AnimSpeed>(spd) : AnimSpeed::Normal;
    const uint8_t page = p.getUChar("dpage", 0);
    c.defaultPage = page < 4 ? static_cast<PageId>(page) : PageId::Home;

    const uint16_t ld = p.getUShort("ldelay", 20);
    c.leaveDelay = (ld >= 10 && ld <= 300) ? ld : 20;
    const uint8_t sens = p.getUChar("sens", 1);
    c.sensitivity = sens <= 2 ? static_cast<Sensitivity>(sens) : Sensitivity::Medium;
    const float md = p.getFloat("maxd", 0);
    c.maxDistance = (md >= 0 && md <= 5) ? md : 0;

    const float to = p.getFloat("toff", 0);
    c.tempOffset = (to >= -5 && to <= 5) ? to : 0;
    const int8_t ho = p.getChar("hoff", 0);
    c.humOffset = (ho >= -10 && ho <= 10) ? ho : 0;
    if (p.isKey("name")) p.getString("name", c.deviceName, sizeof(c.deviceName));
    if (!c.deviceName[0]) copyStr(c.deviceName, "AmbientFlow");
    p.end();

    LockGuard g(m_lock);
    m_cfg = c;
    log_i("[config] loaded v%u, wifi %s", ver, c.hasWifi() ? "set" : "empty");
}

void ConfigManager::save(const AppConfig &o, const AppConfig &c) {
    Preferences p;
    if (!p.begin(kNs, false)) {
        log_e("[config] nvs open failed");
        return;
    }
    // 只写入变化的项，减少 Flash 擦写
    if (p.getUChar("ver", 0) != kConfigVersion) p.putUChar("ver", kConfigVersion);
    auto str = [&](const char *key, const char *ov, const char *nv) {
        if (strcmp(ov, nv) != 0 || !p.isKey(key)) p.putString(key, nv);
    };
    str("ssid", o.ssid, c.ssid);
    str("pass", o.password, c.password);
    str("tzid", o.tzId, c.tzId);
    str("tz", o.tz, c.tz);
    str("ntp", o.ntp, c.ntp);
    str("city", o.city, c.city);
    for (size_t i = 0; i < kWeatherSourceCount; ++i) str(kWeatherSources[i].nvsKey, o.apiKeys[i], c.apiKeys[i]);
    str("qwhost", o.qwHost, c.qwHost);
    str("mqhost", o.mqttHost, c.mqttHost);
    str("mqtopic", o.mqttTopic, c.mqttTopic);
    str("name", o.deviceName, c.deviceName);
    if (o.hour24 != c.hour24) p.putBool("h24", c.hour24);
    if (o.hasLatLon != c.hasLatLon) p.putBool("hasll", c.hasLatLon);
    if (o.lat != c.lat) p.putFloat("lat", c.lat);
    if (o.lon != c.lon) p.putFloat("lon", c.lon);
    if (o.weatherSource != c.weatherSource) p.putUChar("wsrc", static_cast<uint8_t>(c.weatherSource));
    if (o.weatherLoc != c.weatherLoc) p.putUChar("wloc", static_cast<uint8_t>(c.weatherLoc));
    if (o.weatherInterval != c.weatherInterval) p.putUChar("wint", c.weatherInterval);
    if (o.mqttEnabled != c.mqttEnabled) p.putBool("mqen", c.mqttEnabled);
    if (o.mqttPort != c.mqttPort) p.putUShort("mqport", c.mqttPort);
    if (o.mqttInterval != c.mqttInterval) p.putUShort("mqint", c.mqttInterval);
    if (o.haDiscovery != c.haDiscovery) p.putBool("mqha", c.haDiscovery);
    if (o.lang != c.lang) p.putUChar("lang", static_cast<uint8_t>(c.lang));
    if (o.theme != c.theme) p.putUChar("theme", static_cast<uint8_t>(c.theme));
    if (o.brightness != c.brightness) p.putUChar("bright", c.brightness);
    if (o.animSpeed != c.animSpeed) p.putUChar("aspd", static_cast<uint8_t>(c.animSpeed));
    if (o.defaultPage != c.defaultPage) p.putUChar("dpage", static_cast<uint8_t>(c.defaultPage));
    if (o.leaveDelay != c.leaveDelay) p.putUShort("ldelay", c.leaveDelay);
    if (o.sensitivity != c.sensitivity) p.putUChar("sens", static_cast<uint8_t>(c.sensitivity));
    if (o.maxDistance != c.maxDistance) p.putFloat("maxd", c.maxDistance);
    if (o.tempOffset != c.tempOffset) p.putFloat("toff", c.tempOffset);
    if (o.humOffset != c.humOffset) p.putChar("hoff", c.humOffset);
    p.end();
}

void ConfigManager::apply(const AppConfig &cfg) {
    AppConfig old;
    {
        LockGuard g(m_lock);
        old = m_cfg;
        m_cfg = cfg;
        m_themePending = false;
    }
    // 读取 NVS 中实际保存的值作为比较基准：延迟写入的主题可能尚未落盘
    AppConfig stored = old;
    {
        Preferences p;
        if (p.begin(kNs, true)) {
            stored.theme = static_cast<ThemeId>(p.getUChar("theme", 0));
            p.end();
        }
    }
    save(stored, cfg);
    m_rev.fetch_add(1);
    AppState::postUi(UiEventType::ConfigChanged);
}

void ConfigManager::setThemeDeferred(ThemeId theme) {
    {
        LockGuard g(m_lock);
        m_cfg.theme = theme;
        m_themePending = true;
        m_themeSaveAt = millis() + kThemeSaveDelayMs;
    }
    m_rev.fetch_add(1);
}

void ConfigManager::tick() {
    ThemeId theme;
    {
        LockGuard g(m_lock);
        if (!m_themePending || static_cast<int32_t>(millis() - m_themeSaveAt) < 0) return;
        m_themePending = false;
        theme = m_cfg.theme;
    }
    Preferences p;
    if (p.begin(kNs, false)) {
        if (p.getUChar("theme", 255) != static_cast<uint8_t>(theme)) p.putUChar("theme", static_cast<uint8_t>(theme));
        p.end();
        log_i("[config] theme saved: %s", themeKey(theme));
    }
}

void ConfigManager::factoryReset() {
    Preferences p;
    if (p.begin(kNs, false)) {
        p.clear();
        p.end();
    }
    LockGuard g(m_lock);
    m_cfg = AppConfig();
    fillDefaultTopic(m_cfg);
    m_themePending = false;
    log_w("[config] factory reset");
}

void ConfigManager::toJson(const AppConfig &c, JsonDocument &doc) {
    doc["version"] = kConfigVersion;
    JsonObject wifi = doc["wifi"].to<JsonObject>();
    wifi["ssid"] = c.ssid;
    wifi["hasPassword"] = c.password[0] != '\0';
    JsonObject time = doc["time"].to<JsonObject>();
    time["tzId"] = c.tzId;
    time["tz"] = c.tz;
    time["ntp"] = c.ntp;
    time["hour24"] = c.hour24;
    JsonObject weather = doc["weather"].to<JsonObject>();
    weather["source"] = weatherSourceInfo(c.weatherSource).key;
    weather["loc"] = kLocKeys[static_cast<int>(c.weatherLoc)];
    weather["city"] = c.city;
    if (c.hasLatLon) {
        weather["lat"] = serialized(String(c.lat, 4));
        weather["lon"] = serialized(String(c.lon, 4));
    } else {
        weather["lat"] = nullptr;
        weather["lon"] = nullptr;
    }
    JsonObject hasKey = weather["hasApiKey"].to<JsonObject>();  // 按平台输出，不输出 Key 明文
    for (size_t i = 0; i < kWeatherSourceCount; ++i) hasKey[kWeatherSources[i].key] = c.apiKeys[i][0] != '\0';
    weather["qweatherHost"] = c.qwHost;
    weather["interval"] = c.weatherInterval;

    JsonObject mqtt = doc["mqtt"].to<JsonObject>();
    mqtt["enabled"] = c.mqttEnabled;
    mqtt["host"] = c.mqttHost;
    mqtt["port"] = c.mqttPort;
    mqtt["topic"] = c.mqttTopic;
    mqtt["interval"] = c.mqttInterval;
    mqtt["haDiscovery"] = c.haDiscovery;
    JsonObject display = doc["display"].to<JsonObject>();
    display["lang"] = c.lang == Lang::Zh ? "zh" : "en";
    display["theme"] = themeKey(c.theme);
    display["brightness"] = c.brightness;
    display["animSpeed"] = kSpeedKeys[static_cast<int>(c.animSpeed)];
    display["defaultPage"] = pageKey(c.defaultPage);
    JsonObject radar = doc["radar"].to<JsonObject>();
    radar["leaveDelay"] = c.leaveDelay;
    radar["sensitivity"] = kSensKeys[static_cast<int>(c.sensitivity)];
    radar["maxDistance"] = c.maxDistance;
    JsonObject sensor = doc["sensor"].to<JsonObject>();
    sensor["tempOffset"] = serialized(String(c.tempOffset, 1));
    sensor["humOffset"] = c.humOffset;
    doc["device"]["name"] = c.deviceName;
}

bool ConfigManager::wifiFromJson(JsonVariantConst wifi, bool zh, const AppConfig &base, AppConfig &out, JsonObject errors) {
    auto fail = [&](const char *field, Err e) {
        const ErrText &t = kErrors[static_cast<int>(e)];
        errors[field] = zh ? t.zh : t.en;
    };
    bool ok = true;
    const char *ssid = wifi["ssid"] | "";
    const size_t ssidLen = strlen(ssid);
    if (ssidLen < 1 || ssidLen > 32) {
        fail("wifi.ssid", Err::Ssid);
        ok = false;
    } else {
        copyStr(out.ssid, ssid);
    }
    if (!wifi["password"].isNull()) {  // 不传表示保持不变
        const char *pw = wifi["password"] | "";
        const size_t n = strlen(pw);
        if (n != 0 && (n < 8 || n > 64)) {
            fail("wifi.password", Err::Password);
            ok = false;
        } else {
            copyStr(out.password, pw);
        }
    } else if (ssidLen && strcmp(ssid, base.ssid) != 0) {
        out.password[0] = '\0';  // 换了网络且未提供密码：视为开放网络
    }
    return ok;
}

bool ConfigManager::fromJson(JsonVariantConst in, const AppConfig &base, AppConfig &out, JsonObject errors) {
    out = base;

    // 提示语言：优先使用本次提交的语言
    const char *langStr = in["display"]["lang"] | (base.lang == Lang::Zh ? "zh" : "en");
    const bool zh = strcmp(langStr, "en") != 0;
    auto fail = [&](const char *field, Err e) {
        const ErrText &t = kErrors[static_cast<int>(e)];
        errors[field] = zh ? t.zh : t.en;
    };

    // ---- Wi-Fi：不传 wifi 节表示保持不变（Wi-Fi 由 POST /api/wifi 单独配置） ----
    if (!in["wifi"].isNull()) wifiFromJson(in["wifi"], zh, base, out, errors);

    // ---- 时间 ----
    JsonVariantConst time = in["time"];
    const char *tz = time["tz"] | "";
    if (!tz[0] || strlen(tz) >= sizeof(out.tz)) fail("time.tz", Err::Tz);
    else copyStr(out.tz, tz);
    copyStr(out.tzId, time["tzId"] | base.tzId);
    const char *ntp = time["ntp"] | "";
    if (!validHost(ntp)) fail("time.ntp", Err::Ntp);
    else copyStr(out.ntp, ntp);
    out.hour24 = time["hour24"] | true;

    // ---- 天气 ----
    JsonVariantConst weather = in["weather"];
    // 平台、位置方式不传表示保持不变
    int src = -1;
    {
        const char *srcKey = weather["source"] | weatherSourceInfo(base.weatherSource).key;
        for (size_t i = 0; i < kWeatherSourceCount; ++i)
            if (strcmp(kWeatherSources[i].key, srcKey) == 0) src = static_cast<int>(i);
    }
    if (src < 0) fail("weather.source", Err::Invalid);
    else out.weatherSource = static_cast<WeatherSource>(src);
    const WeatherSourceInfo &srcInfo = weatherSourceInfo(out.weatherSource);
    const int loc = indexOf(kLocKeys, weather["loc"] | kLocKeys[static_cast<int>(base.weatherLoc)]);
    if (loc < 0) fail("weather.loc", Err::Invalid);
    else if (src >= 0 && !(srcInfo.locMask & locBit(static_cast<WeatherLoc>(loc)))) fail("weather.loc", Err::LocUnsupported);
    else out.weatherLoc = static_cast<WeatherLoc>(loc);
    const char *city = weather["city"] | "";
    if (utf8Chars(city) > 48 || strlen(city) >= sizeof(out.city)) fail("weather.city", Err::City);
    else if (loc == static_cast<int>(WeatherLoc::City) && !city[0]) fail("weather.city", Err::CityRequired);
    else copyStr(out.city, city);
    const bool latNull = weather["lat"].isNull(), lonNull = weather["lon"].isNull();
    if (latNull && lonNull) {
        out.hasLatLon = false;
        if (loc == static_cast<int>(WeatherLoc::LatLon)) {
            fail("weather.lat", Err::LatLonRequired);
            fail("weather.lon", Err::LatLonRequired);
        }
    } else if (latNull != lonNull || !weather["lat"].is<float>() || !weather["lon"].is<float>()) {
        fail("weather.lat", Err::LatLon);
        fail("weather.lon", Err::LatLon);
    } else {
        const float lat = weather["lat"].as<float>(), lon = weather["lon"].as<float>();
        if (fabsf(lat) > 90 || fabsf(lon) > 180 || isnan(lat) || isnan(lon)) {
            fail("weather.lat", Err::LatLon);
            fail("weather.lon", Err::LatLon);
        } else {
            out.hasLatLon = true;
            out.lat = lat;
            out.lon = lon;
        }
    }
    // apiKey 为对象，只包含本次要修改的平台；不出现的平台保持不变，空串表示清除
    JsonObjectConst keys = weather["apiKey"].as<JsonObjectConst>();
    for (JsonPairConst kv : keys) {
        int i = -1;
        for (size_t j = 0; j < kWeatherSourceCount; ++j)
            if (strcmp(kWeatherSources[j].key, kv.key().c_str()) == 0) i = static_cast<int>(j);
        const char *key = kv.value().is<const char *>() ? kv.value().as<const char *>() : nullptr;
        if (i < 0 || !key || strlen(key) >= sizeof(out.apiKeys[0])) fail("weather.apiKey", Err::Invalid);
        else copyStr(out.apiKeys[i], key);
    }
    if (!weather["qweatherHost"].isNull()) {  // 不传表示保持不变
        const char *host = weather["qweatherHost"] | "";
        if (host[0] && !validHost(host)) fail("weather.qweatherHost", Err::QwHost);
        else copyStr(out.qwHost, host);
    }
    if (srcInfo.hostRequired && !out.qwHost[0]) fail("weather.qweatherHost", Err::QwHost);
    const int interval = weather["interval"] | 60;
    if (interval != 15 && interval != 30 && interval != 60) fail("weather.interval", Err::Interval);
    else out.weatherInterval = static_cast<uint8_t>(interval);

    // ---- MQTT（不传整节表示保持不变；未启用时主机、主题可空，主题为空时保持原值）----
    JsonVariantConst mqtt = in["mqtt"];
    if (!mqtt.isNull()) {
        const bool en = mqtt["enabled"] | false;
        out.mqttEnabled = en;
        const char *host = mqtt["host"] | "";
        if (host[0] ? !validHost(host) : en) fail("mqtt.host", Err::MqttHost);
        else copyStr(out.mqttHost, host);
        const long port = mqtt["port"] | -1L;
        if (port < 1 || port > 65535) fail("mqtt.port", Err::MqttPort);
        else out.mqttPort = static_cast<uint16_t>(port);
        const char *topic = mqtt["topic"] | "";
        if (topic[0] ? !validTopic(topic) : en) fail("mqtt.topic", Err::MqttTopic);
        else if (topic[0]) copyStr(out.mqttTopic, topic);
        const long mint = mqtt["interval"] | -1L;
        if (mint < 10 || mint > 3600) fail("mqtt.interval", Err::MqttInterval);
        else out.mqttInterval = static_cast<uint16_t>(mint);
        out.haDiscovery = mqtt["haDiscovery"] | true;
    }

    // ---- 显示 ----
    JsonVariantConst display = in["display"];
    if (strcmp(langStr, "zh") != 0 && strcmp(langStr, "en") != 0) fail("display.lang", Err::Invalid);
    else out.lang = zh ? Lang::Zh : Lang::En;
    const int theme = indexOf(kThemeKeys, display["theme"] | "");
    if (theme < 0) fail("display.theme", Err::Invalid);
    else out.theme = static_cast<ThemeId>(theme);
    const int br = display["brightness"] | -1;
    if (br < 10 || br > 100 || br % 5 != 0) fail("display.brightness", Err::Brightness);
    else out.brightness = static_cast<uint8_t>(br);
    const int spd = indexOf(kSpeedKeys, display["animSpeed"] | "");
    if (spd < 0) fail("display.animSpeed", Err::Invalid);
    else out.animSpeed = static_cast<AnimSpeed>(spd);
    const int page = indexOf(kPageKeys, display["defaultPage"] | "");
    if (page < 0) fail("display.defaultPage", Err::Invalid);
    else out.defaultPage = static_cast<PageId>(page);

    // ---- 雷达 ----
    JsonVariantConst radar = in["radar"];
    const int ld = radar["leaveDelay"] | -1;
    if (ld < 10 || ld > 300) fail("radar.leaveDelay", Err::LeaveDelay);
    else out.leaveDelay = static_cast<uint16_t>(ld);
    const int sens = indexOf(kSensKeys, radar["sensitivity"] | "");
    if (sens < 0) fail("radar.sensitivity", Err::Invalid);
    else out.sensitivity = static_cast<Sensitivity>(sens);
    const float md = radar["maxDistance"] | -1.0f;
    bool mdOk = false;
    for (float v : kMaxDistances) mdOk |= fabsf(v - md) < 0.01f;
    if (!mdOk) fail("radar.maxDistance", Err::Invalid);
    else out.maxDistance = md;

    // ---- 传感器 ----
    JsonVariantConst sensor = in["sensor"];
    const float to = sensor["tempOffset"] | 99.0f;
    if (to < -5.0f - 1e-3f || to > 5.0f + 1e-3f) fail("sensor.tempOffset", Err::TempOffset);
    else out.tempOffset = roundf(to * 10) / 10;
    const int ho = sensor["humOffset"] | 99;
    if (ho < -10 || ho > 10) fail("sensor.humOffset", Err::HumOffset);
    else out.humOffset = static_cast<int8_t>(ho);

    // ---- 设备 ----
    const char *name = in["device"]["name"] | "";
    const size_t nameChars = utf8Chars(name);
    if (nameChars < 1 || nameChars > 24 || strlen(name) >= sizeof(out.deviceName)) fail("device.name", Err::Name);
    else copyStr(out.deviceName, name);

    return errors.size() == 0;
}

}  // namespace af
