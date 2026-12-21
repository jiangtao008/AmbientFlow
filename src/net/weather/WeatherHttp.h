/**
 * @file WeatherHttp.h
 * @brief 天气平台共用的 HTTP(S) GET + JSON 解析：支持自定义请求头、Gzip 自动解压、ArduinoJson Filter
 * @author Ambient Flow
 * @date 2026-12-21
 *
 * - 响应体读入 PSRAM，上限 32 KB；以 1F 8B 开头时按 Gzip 解压（ROM miniz），解压后同样限 32 KB。
 * - HTTPS 不校验证书，仅用于避免 Key 明文传输（与原实现一致）。
 * - 只在 NetworkTask 中调用。
 */
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
namespace af {
namespace weather_http {
// GET url 并按 filter 解析到 doc；HTTP 非 200、超限、解压或解析失败返回 false（记 tag 前缀的英文日志）
bool getJson(const char *tag, const String &url, JsonDocument &filter, JsonDocument &doc,
             const char *headerName = nullptr, const char *headerValue = nullptr);
String urlEncode(const char *s);
// JSON 字段为非空字符串时返回该字符串，否则（数字、空数组、缺失）返回 ""
const char *str(JsonVariantConst v);
}  // namespace weather_http
}  // namespace af
