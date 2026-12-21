/**
 * @file ArtStore.h
 * @brief 艺术展示页自定义图片：左右两屏各一张 428x142 RGB565 图片，存于 Flash `art` 分区，开机读入 PSRAM
 * @author Ambient Flow
 * @date 2026-12-21
 *
 * 分区布局（见 aidlc-docs/艺术展示自定义图片方案.md）：左屏槽位偏移 0，右屏槽位偏移 0x20000，每槽位 128KB。
 * 槽位 = 16 字节头部（魔数 AFIM、版本、宽、高、像素 CRC32）+ 像素（RGB565 小端，逻辑画布方向，按行存储）。
 * 写入顺序：擦除 -> 写像素 -> 写头部，中途断电时头部无效，等同于未设置。
 *
 * 线程模型：save / clear 在 ProvisionTask 中调用，pixels 在 AnimationTask 中读取；
 * PSRAM 缓冲的修改与渲染读取都在互斥锁内进行。
 */
#pragma once
#include <Arduino.h>
#include <esp_partition.h>
#include <freertos/semphr.h>
#include "AppConstants.h"

namespace af {

class ArtStore {
public:
    static constexpr int kSides = 2;                                        // 0 左屏 / 1 右屏
    static constexpr size_t kPixelBytes = size_t(kPanelW) * kCanvasH * 2;  // 121,528 字节

    static ArtStore &instance();
    void begin();
    bool supported() const { return m_part != nullptr; }
    bool has(int side) const { return side >= 0 && side < kSides && m_has[side]; }

    // ProvisionTask：写入一张图片（data 为 kPixelBytes 字节原始像素），成功后立即生效
    bool save(int side, const uint8_t *data);
    void clear(int side);
    void clearAll();   // 恢复出厂设置

    // AnimationTask：持锁期间 pixels() 返回的缓冲有效；未设置时返回 nullptr
    bool lock();
    void unlock();
    const uint16_t *pixels(int side) const { return has(side) ? m_px[side] : nullptr; }

private:
    ArtStore() = default;
    bool load(int side);
    uint32_t slotOffset(int side) const;

    const esp_partition_t *m_part = nullptr;
    SemaphoreHandle_t m_mutex = nullptr;
    uint16_t *m_px[kSides] = {nullptr, nullptr};   // PSRAM
    volatile bool m_has[kSides] = {false, false};
};

}  // namespace af
