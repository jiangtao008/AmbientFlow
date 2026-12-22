/**
 * @file WeatherHttp.cpp
 * @brief 天气平台共用 HTTP 请求实现
 * @author Ambient Flow
 * @date 2026-12-21
 */
#include "net/weather/WeatherHttp.h"
#include <HTTPClient.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include <memory>
#include "rom/miniz.h"
namespace af {
namespace weather_http {
namespace {
constexpr uint32_t kHttpTimeoutMs = 8000;
constexpr size_t   kMaxBody = 32 * 1024;
struct CapsFree {
    void operator()(void *p) const { heap_caps_free(p); }
};
using Buf = std::unique_ptr<uint8_t, CapsFree>;
Buf allocBuf(size_t n) {
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_malloc(n, MALLOC_CAP_8BIT);
    return Buf(static_cast<uint8_t *>(p));
}
// 解压 Gzip（RFC 1952）到 out，返回解压后长度；失败返回 0
size_t gunzip(const uint8_t *in, size_t n, uint8_t *out, size_t outCap, const char *tag) {
    if (n < 18 || in[2] != 8) return 0;
    const uint8_t flags = in[3];
    size_t pos = 10;
    if (flags & 0x04) pos += 2 + (in[10] | (in[11] << 8));        // FEXTRA（n >= 18，可安全读取）
    if (flags & 0x08) while (pos < n && in[pos++]) {}             // FNAME
    if (flags & 0x10) while (pos < n && in[pos++]) {}             // FCOMMENT
    if (flags & 0x02) pos += 2;                                   // FHCRC
    if (pos + 8 > n) return 0;
    // 解压器约 11 KB，放堆上，避免占用 NetworkTask 栈
    std::unique_ptr<tinfl_decompressor, CapsFree> d(
        static_cast<tinfl_decompressor *>(heap_caps_malloc(sizeof(tinfl_decompressor), MALLOC_CAP_8BIT)));
    if (!d) return 0;
    tinfl_init(d.get());
    size_t inLen = n - 8 - pos, outLen = outCap;
    const tinfl_status st = tinfl_decompress(d.get(), in + pos, &inLen, out, out, &outLen,
                                             TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    if (st != TINFL_STATUS_DONE) {
        log_w("[%s] gunzip failed: %d", tag, static_cast<int>(st));
        return 0;
    }
    return outLen;
}
}  // namespace
String urlEncode(const char *s) {
    static const char *hex = "0123456789ABCDEF";
    String out;
    for (; *s; ++s) {
        const uint8_t c = static_cast<uint8_t>(*s);
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0x0F];
        }
    }
    return out;
}
const char *str(JsonVariantConst v) {
    const char *s = v.is<const char *>() ? v.as<const char *>() : nullptr;
    return s ? s : "";
}
bool getJson(const char *tag, const String &url, JsonDocument &filter, JsonDocument &doc, const char *headerName,
             const char *headerValue) {
    const bool https = url.startsWith("https://");
    WiFiClient plain;
    WiFiClientSecure secure;
    if (https) secure.setInsecure();
    HTTPClient http;
    http.setTimeout(kHttpTimeoutMs);
    http.setConnectTimeout(kHttpTimeoutMs);
    http.useHTTP10(true);  // 避免 chunked 编码，响应体按原样读取
    if (!http.begin(https ? static_cast<WiFiClient &>(secure) : plain, url)) return false;
    if (headerName) http.addHeader(headerName, headerValue);
    const int code = http.GET();
    if (code != HTTP_CODE_OK) {
        log_w("[%s] http %d, internal free %u largest %u", tag, code, heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
              heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        http.end();
        return false;
    }
    // 按字节读取响应体：Gzip 数据可能含 0 字节，不能用 getString()
    Buf body = allocBuf(kMaxBody);
    if (!body) {
        http.end();
        return false; 
    }
    const int total = http.getSize();
    WiFiClient *st = http.getStreamPtr();
    size_t n = 0;
    uint32_t last = millis();
    while (n < kMaxBody && (total < 0 || n < static_cast<size_t>(total))) {
        const int avail = st->available();
        if (avail > 0) {
            n += st->readBytes(body.get() + n, std::min(static_cast<size_t>(avail), kMaxBody - n));
            last = millis();
        } else if (!st->connected()) {
            break;
        } else if (millis() - last > kHttpTimeoutMs) {
            log_w("[%s] read timeout", tag);
            break;
        } else {
            delay(5);
        }
    }
    const bool more = n == kMaxBody && (total < 0 ? st->available() > 0 : static_cast<size_t>(total) > n);
    http.end();
    if (n == 0 || more || (total >= 0 && n < static_cast<size_t>(total))) {
        log_w("[%s] body invalid: %u bytes, total %d", tag, static_cast<unsigned>(n), total);
        return false;
    }
    const uint8_t *json = body.get();
    size_t jsonLen = n;
    Buf plainBuf;
    if (n >= 2 && body.get()[0] == 0x1F && body.get()[1] == 0x8B) {
        plainBuf = allocBuf(kMaxBody);
        if (!plainBuf) return false;
        jsonLen = gunzip(body.get(), n, plainBuf.get(), kMaxBody, tag);
        if (!jsonLen) return false;
        json = plainBuf.get();
    }
    const auto err = deserializeJson(doc, reinterpret_cast<const char *>(json), jsonLen,
                                     DeserializationOption::Filter(filter));
    if (err != DeserializationError::Ok) {
        log_w("[%s] parse failed: %s", tag, err.c_str());
        return false;
    }
    return true;
}
}  // namespace weather_http
}  // namespace af
