/**
 * @file RadarManager.h
 * @brief LD2410D 毫米波雷达：UART 通信、上报解析、存在/运动判断、距离趋势估算（需求 2.4）
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * 兼容两种上报格式（以手里模块实际输出为准，解析器自动识别）：
 * 1. 二进制上报帧：F4 F3 F2 F1 | 长度(2B LE) | 数据 | F8 F7 F6 F5，数据区为 HLK LD2410 系列格式
 *    （类型、0xAA、目标状态、运动距离/能量、静止距离/能量、探测距离 ... 0x55 0x00）。
 * 2. ASCII 上报：`distance:NNN\r\n`（厘米）/ `ON` / `OFF`。此模式没有能量数据，运动能量由距离变化速度估算。
 * 波特率固定 115200（模块实测默认值）。
 */
#pragma once
#include <Arduino.h>

namespace af {

class RadarManager {
public:
    static RadarManager &instance();
    void begin();
    static void task(void *arg);

private:
    RadarManager() = default;
    void openUart();
    void sendEndConfig();
    void sendCommand(uint16_t cmd, const uint8_t *value, uint8_t len);
    void feed(uint8_t b);
    void parseBinary(const uint8_t *d, int len);
    void parseAscii(const char *line);
    void onTarget(bool present, float distanceM, int moveEnergy, int stillEnergy, bool movingFlag);
    void publish();

    // 接收缓冲
    uint8_t  m_buf[96];
    int      m_len = 0;
    bool     m_inBinary = false;
    char     m_line[32];
    int      m_lineLen = 0;

    // 命令应答帧（FD FC FB FA ... 04 03 02 01）解析，用于确认模块收到我们的指令
    uint8_t  m_ack[48];
    int      m_ackLen = 0;
    bool     m_inAck = false;

    // 状态
    uint32_t m_baud = 115200;
    uint32_t m_lastValidMs = 0;
    uint32_t m_openMs = 0;
    bool     m_present = false;
    bool     m_moving = false;
    float    m_distance = 0;
    int      m_moveEnergy = 0;
    int      m_stillEnergy = 0;
    bool     m_asciiMode = false;

    // ASCII 模式估算运动能量
    float    m_lastDist = -1;
    uint32_t m_lastDistMs = 0;
    float    m_speedEma = 0;

    // 距离趋势：最近 2 秒样本做线性回归
    static constexpr int kTrendN = 32;
    float    m_trendT[kTrendN];
    float    m_trendD[kTrendN];
    int      m_trendHead = 0;
    int      m_trendCount = 0;
    int8_t   m_trend = 0;

    // 调试：每次 openUart 后先只听 2 秒（不发任何指令，排除自家 TX 串扰），记录原始字节
    //（rx=0 无字节 -> 接线/供电；乱码 -> 线路质量；干净帧但 ok 仍 false -> 格式解析）
    uint8_t  m_dbg[64];
    int      m_dbgN = 0;
    uint32_t m_dbgUntil = 0;   // 记录窗口截止时间（millis），0 表示窗口已结束
    bool     m_rescueSent = false;  // 是否已发过「结束配置」救援指令（只发一次）
};

}  // namespace af
