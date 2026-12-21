/**
 * @file ArtStore.cpp
 * @brief 艺术展示页自定义图片的 Flash 存储与 PSRAM 缓存
 * @author Ambient Flow
 * @date 2026-12-21
 */
#include "art/ArtStore.h"
#include <esp_heap_caps.h>
#include <esp_rom_crc.h>
#include <string.h>
#include <algorithm>

namespace af {

namespace {
constexpr esp_partition_subtype_t kArtSubtype = static_cast<esp_partition_subtype_t>(0x40);
constexpr uint32_t kSlotSize = 0x20000;
constexpr uint32_t kSector = 0x1000;
constexpr uint32_t kMagic = 0x4D494641;   // "AFIM"（小端）
constexpr uint16_t kVersion = 1;
constexpr size_t kHeaderBytes = 16;
constexpr size_t kChunk = 1024;           // 经内部 RAM 中转的读写块大小

struct Header {
    uint32_t magic;
    uint16_t version;
    uint16_t width;
    uint16_t height;
    uint16_t reserved;
    uint32_t crc;
};
static_assert(sizeof(Header) == kHeaderBytes, "header size");

uint32_t eraseLen() { return (kHeaderBytes + ArtStore::kPixelBytes + kSector - 1) / kSector * kSector; }
}  // namespace

ArtStore &ArtStore::instance() {
    static ArtStore s;
    return s;
}

uint32_t ArtStore::slotOffset(int side) const { return static_cast<uint32_t>(side) * kSlotSize; }

void ArtStore::begin() {
    m_mutex = xSemaphoreCreateMutex();
    m_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, kArtSubtype, "art");
    if (!m_part || m_part->size < kSlotSize * kSides) {
        m_part = nullptr;
        log_w("[art] partition not found, custom images disabled");
        return;
    }
    for (int s = 0; s < kSides; ++s) {
        m_px[s] = static_cast<uint16_t *>(heap_caps_malloc(kPixelBytes, MALLOC_CAP_SPIRAM));
        if (!m_px[s]) {
            log_e("[art] psram alloc failed");
            m_part = nullptr;
            return;
        }
        m_has[s] = load(s);
    }
    log_i("[art] ready, left=%d right=%d", m_has[0] ? 1 : 0, m_has[1] ? 1 : 0);
}

// 读取并校验槽位，只在 begin() 中调用（此时渲染任务尚未启动）
bool ArtStore::load(int side) {
    Header h{};
    if (esp_partition_read(m_part, slotOffset(side), &h, sizeof(h)) != ESP_OK) return false;
    if (h.magic != kMagic || h.version != kVersion || h.width != kPanelW || h.height != kCanvasH) return false;
    uint8_t buf[kChunk];
    uint8_t *dst = reinterpret_cast<uint8_t *>(m_px[side]);
    for (size_t off = 0; off < kPixelBytes; off += kChunk) {
        const size_t n = std::min(kChunk, kPixelBytes - off);
        if (esp_partition_read(m_part, slotOffset(side) + kHeaderBytes + off, buf, n) != ESP_OK) return false;
        memcpy(dst + off, buf, n);
    }
    if (esp_rom_crc32_le(0, dst, kPixelBytes) != h.crc) {
        log_w("[art] side %d crc mismatch", side);
        return false;
    }
    return true;
}

bool ArtStore::save(int side, const uint8_t *data) {
    if (!m_part || side < 0 || side >= kSides || !data) return false;
    // 先让渲染侧停用该槽位，再擦写 Flash
    lock();
    m_has[side] = false;
    unlock();
    const uint32_t base = slotOffset(side);
    if (esp_partition_erase_range(m_part, base, eraseLen()) != ESP_OK) return false;
    uint8_t buf[kChunk];
    for (size_t off = 0; off < kPixelBytes; off += kChunk) {
        const size_t n = std::min(kChunk, kPixelBytes - off);
        memcpy(buf, data + off, n);
        if (esp_partition_write(m_part, base + kHeaderBytes + off, buf, n) != ESP_OK) return false;
        if ((off / kChunk) % 16 == 15) vTaskDelay(1);
    }
    Header h{kMagic, kVersion, static_cast<uint16_t>(kPanelW), static_cast<uint16_t>(kCanvasH), 0,
             esp_rom_crc32_le(0, data, kPixelBytes)};
    if (esp_partition_write(m_part, base, &h, sizeof(h)) != ESP_OK) return false;
    lock();
    memcpy(m_px[side], data, kPixelBytes);
    m_has[side] = true;
    unlock();
    log_i("[art] side %d saved", side);
    return true;
}

void ArtStore::clear(int side) {
    if (!m_part || side < 0 || side >= kSides) return;
    lock();
    m_has[side] = false;
    unlock();
    esp_partition_erase_range(m_part, slotOffset(side), kSector);   // 擦掉头部即视为未设置
    log_i("[art] side %d cleared", side);
}

void ArtStore::clearAll() {
    for (int s = 0; s < kSides; ++s) clear(s);
}

bool ArtStore::lock() { return m_mutex && xSemaphoreTake(m_mutex, portMAX_DELAY) == pdTRUE; }

void ArtStore::unlock() {
    if (m_mutex) xSemaphoreGive(m_mutex);
}

}  // namespace af
