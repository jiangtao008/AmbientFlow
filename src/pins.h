/**
 * @file pins.h
 * @brief 硬件引脚定义（ESP32-S3 N16R8 默认引脚表，见 aidlc-docs/流境固件设计.md 第 2 节）
 * @author Ambient Flow
 * @date 2026-11-30
 *
 * 已避开：GPIO26~32（Flash）、33~37（Octal PSRAM）、0/3/45/46（strapping）、19/20（USB）、43/44（UART0 日志）。
 */
#pragma once

// ---------- 双屏 NV3007（共用 SPI2 总线、DC、RES） ----------
constexpr int PIN_LCD_SCLK = 12;
constexpr int PIN_LCD_MOSI = 11;
constexpr int PIN_LCD_DC   = 9;
constexpr int PIN_LCD_RST  = 10;
constexpr int PIN_LCD_A_CS = 13;   // 左屏
constexpr int PIN_LCD_B_CS = 14;   // 右屏
constexpr int PIN_LCD_A_BL = 15;   // 左屏背光 PWM
constexpr int PIN_LCD_B_BL = 16;   // 右屏背光 PWM

// ---------- DHT20（I2C0） ----------
constexpr int PIN_I2C_SDA = 4;
constexpr int PIN_I2C_SCL = 5;

// ---------- LD2410D（UART1） ----------
constexpr int PIN_RADAR_RX = 17;   // ESP32 RX <- 雷达 TX
constexpr int PIN_RADAR_TX = 18;   // ESP32 TX -> 雷达 RX

// ---------- 按键（低电平有效，内部上拉） ----------
constexpr int PIN_KEY1 = 1;
constexpr int PIN_KEY2 = 2;
