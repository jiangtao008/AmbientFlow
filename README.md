# 流境（Ambient Flow）

基于 ESP32-S3 的双屏智能环境艺术摆件固件。两块 2.79 英寸 TFT 横向拼接成 856 × 142 的超宽画布，显示时间、室内温湿度、当日曲线和天气，并通过毫米波雷达感知人体活动：有人时屏幕渐亮，背景动画随人的移动、靠近和远离而变化；无人时自动熄屏。

## 功能

- **环境主页**：时间、日期、室内温湿度、环境状态（舒适 / 潮湿 / 干燥等）、室外天气。
- **当日曲线**：温度、湿度的 24 小时曲线（5 分钟一个点），以及当日最高 / 最低值，每天 00:00 清空。
- **艺术展示**：9 个逐像素渲染的背景主题：Fluid、Aurora、Particle、Wave、Nebula、Blossom、Ink（水墨）、CRT（复古示波器）、Matrix（数字雨）。
- **设备信息**：固件版本、网络、传感器状态等。
- **人体感应**：LD2410D 检测存在、运动能量和距离趋势，驱动唤醒 / 熄屏和动画参数。
- **配置模式**：SoftAP 热点 + Captive Portal + Web 配置页，完成配网、时区、天气位置、主题、亮度、雷达灵敏度、温湿度补偿等设置。
- **Web 固件升级（OTA）**：配置模式下上传固件，双 OTA 分区，新固件 30 秒内异常复位会自动回滚。
- **中英双语**：默认中文，可在 Web 页面切换，即时生效。

## 在线演示

- [UI 效果预览](https://jiangtao008.github.io/AmbientFlow/design/ui_preview.html)：在浏览器中查看 856 × 142 双屏界面和 6 个主题动画。
- [Web 配置页演示](https://jiangtao008.github.io/AmbientFlow/web/index.html?mock=1)：使用内置模拟数据，不连接设备。

> 预览页的字体从 Google Fonts 加载，网络无法访问时会退回系统字体，不影响动画演示。

## 硬件

| 部件 | 型号 | 接口 |
|---|---|---|
| 主控 | ESP32-S3 N16R8（16MB QIO Flash + 8MB OPI PSRAM） | — |
| 屏幕 × 2 | 2.79" TFT，142 × 428，驱动 IC NV3007 | 4 线 SPI（带 DC） |
| 温湿度 | DHT20 | I²C |
| 人体感应 | HLK-LD2410D 24GHz 毫米波雷达 | UART |
| 按键 × 2 | 普通轻触按键 | GPIO，低电平有效 |
| 电源 | 5V / 2A 及以上 | — |

左屏旋转 90°、右屏旋转 -90° 安装，两屏顶部边缘相邻。

### 默认引脚

引脚集中定义在 [`src/pins.h`](src/pins.h)，可按实际接线修改。

| 功能 | GPIO | 说明 |
|---|---|---|
| LCD SCLK | 12 | 两屏共用（SPI2） |
| LCD MOSI (SDA) | 11 | 两屏共用 |
| LCD DC | 9 | 两屏共用 |
| LCD RES | 10 | 两屏共用 |
| LCD A CS / BL | 13 / 15 | 左屏片选 / 背光 PWM |
| LCD B CS / BL | 14 / 16 | 右屏片选 / 背光 PWM |
| DHT20 SDA / SCL | 4 / 5 | I²C0，400kHz |
| LD2410D TX → ESP RX | 17 | UART1 |
| LD2410D RX ← ESP TX | 18 | |
| KEY1 / KEY2 | 1 / 2 | 内部上拉 |

## 按键操作

| 操作 | 功能 |
|---|---|
| KEY1 短按 | 切换页面：环境主页 → 当日曲线 → 艺术展示 → 设备信息 → 环境主页 |
| KEY2 短按 | 切换背景主题（最后一次按键 5 秒后保存） |
| KEY1 + KEY2 同时长按 1.5 秒 | 进入 / 退出配置模式 |

## 快速开始

### 环境

- [PlatformIO](https://platformio.org/)（VS Code 插件或 PlatformIO Core）
- 平台 `espressif32@6.2.0`（Arduino-ESP32 2.0.8 / IDF 4.4），首次编译时自动安装
- Python 3（编译前脚本需要）

依赖库由 PlatformIO 自动拉取：`lvgl/lvgl@~9.2.2`、`bblanchon/ArduinoJson@^7.2.1`。

### 编译与烧录

```bash
pio run                 # 编译
pio run -t upload       # USB 烧录
pio device monitor      # 串口日志（115200）
```

> 如果命令行找不到 `pio`，可以使用 `~/.platformio/penv/bin/pio`。

编译前 PlatformIO 会自动运行 `tools/embed_web.py`，把 `web/index.html` 压缩为 `src/assets/web/index_html_gz.h`，不需要手动处理。

首次使用本工程的分区表必须通过 USB 烧录。

### 首次配置

1. 设备首次上电（没有保存过 Wi-Fi）会自动进入配置模式，屏幕显示热点名称 `AmbientFlow-XXXX`、8 位随机密码和两个二维码。
2. 手机扫描左侧二维码连接热点，多数手机会自动弹出配置页；没有弹出时扫描右侧二维码或访问 `http://192.168.4.1`。
3. 在页面中选择 Wi-Fi、填写城市或经纬度等参数后保存，设备连接成功后自动回到正常页面。

之后需要修改配置时，同时长按 KEY1 + KEY2 1.5 秒重新进入配置模式。

### OTA 升级

进入配置模式，打开 `http://192.168.4.1`，在固件升级区域上传编译产物 `.pio/build/ambientflow/firmware.bin`。

- 只接受本工程的固件（固件内含标识字符串校验），上限 7MB。
- 升级成功后设备约 1 秒后重启并退出配置模式，NVS 中的配置保留。
- 新固件需稳定运行满 30 秒才会被标记为有效；在此之前复位或断电，下次启动会回滚到旧固件。

## 目录结构

```
platformio.ini          PlatformIO 工程配置
partitions.csv          分区表（nvs + otadata + 双 7MB OTA 分区）
include/lv_conf.h       LVGL 配置
src/
  main.cpp              入口：模块初始化与 FreeRTOS 任务创建
  pins.h                引脚定义
  AppConstants.h        全局常量与枚举
  AppState.*            跨任务共享的数据快照
  display/              双屏 NV3007 驱动、背光
  sensor/               DHT20 采集与过滤
  radar/                LD2410D 协议解析与趋势判断
  history/              当日温湿度聚合
  net/                  Wi-Fi、NTP、MQTT；weather/ 为多平台天气（高德 / 和风 / 心知 / Open-Meteo）
  anim/                 背景主题渲染
  ui/                   页面、控件、多语言、字体声明
  config/               配置读写（NVS）与 JSON 校验
  provision/            配置模式 HTTP Server、DNS、OTA
  system/               按键、人体状态机、OTA 确认
  assets/               生成的字库与 Web 页面数据
web/
  index.html            Web 配置页面（单文件）
  接口说明.md            配置页 HTTP 接口约定
design/ui_preview.html  UI 效果预览（浏览器打开）
tools/
  gen_fonts.py          生成 LVGL 字库
  embed_web.py          Web 页面 gzip 嵌入（编译前自动执行）
需求文档.md              产品需求
软件设计.md              固件实现设计
```

## 软件架构

固件运行在 FreeRTOS 上，各模块拆成独立任务，共享数据通过 `AppState` 中的快照结构（互斥锁保护）交换，只有 UITask 调用 LVGL。

| 任务 | 核心 | 职责 |
|---|---|---|
| UITask | 1 | LVGL、页面切换、动效 |
| SystemTask | 1 | 按键、人体状态机、背光渐变、配置延迟写入、OTA 确认 |
| AnimationTask | 0 | 背景主题逐帧渲染到 PSRAM（目标 12 FPS） |
| SensorTask | 0 | DHT20 每 10 秒采集一次 |
| RadarTask | 0 | LD2410D 串口解析 |
| NetworkTask | 0 | Wi-Fi 重连、NTP、天气请求 |
| ProvisionTask | 0 | 配置模式下的 HTTP Server 与 DNS |

显示方面，LVGL 使用一个 856 × 142 的逻辑屏，flush 时按 X 坐标拆分到左右两块屏；屏幕旋转由 NV3007 的 MADCTL 硬件完成。背景艺术效果不用 LVGL 控件拼接，由 AnimationTask 逐像素生成后作为底层图片显示，LVGL 只负责文字和二维码。

实现细节见 [软件设计.md](软件设计.md)。

## 开发说明

### 修改中文文案

中文字库只包含 `src/ui/I18n.cpp` 中出现的汉字。新增或修改中文文案后需要重新生成字库：

```bash
python3 tools/gen_fonts.py
```

脚本依赖 node / npx（自动下载 `lv_font_conv@1.5.3`），字体文件会下载到 `tools/cache/`（不入库）。生成的 `src/assets/fonts/*.c` 需要提交，之后编译不需要联网。

### 调试 Web 配置页

直接用浏览器打开 `web/index.html`（`file://`），或在地址后加 `?mock=1`，页面会使用内置模拟数据，不请求设备接口。接口定义见 [web/接口说明.md](web/接口说明.md)：

| 接口 | 说明 |
|---|---|
| `GET` / `POST /api/config` | 读取 / 保存配置 |
| `GET /api/status` | 配置模式状态与 Wi-Fi 连接结果 |
| `GET /api/scan` | 扫描周围 Wi-Fi |
| `GET /api/info` | 设备信息 |
| `POST /api/reboot` | 重启 |
| `POST /api/factory-reset` | 清空全部配置并重启，重启后进入首次配置 |
| `POST /api/ota` | 上传固件升级 |

### 天气数据

天气平台可在 Web 配置页切换，默认高德。每个平台的 Key 单独保存，切换平台不用重填。默认每 60 分钟更新一次。

| 平台 | 需要填写 | 支持的位置方式 |
|---|---|---|
| [高德开放平台](https://lbs.amap.com/) | “Web 服务”类型的 Key | IP 定位 / 地区名 / 经纬度 |
| [和风天气](https://dev.qweather.com/) | API KEY 和 API Host | 地区名 / 经纬度 |
| [心知天气](https://www.seniverse.com/) | 私钥（免费版没有湿度、风力） | IP 定位 / 地区名 / 经纬度 |
| [Open-Meteo](https://open-meteo.com/) | 可不填 Key（免费接口仅限非商业使用） | 地区名 / 经纬度 |

新增平台的步骤见 `aidlc-docs/多天气平台切换方案.md`。

## 待真机确认

以下内容目前只完成了编译，需要在硬件上验证：

- NV3007 的列偏移和 MADCTL 方向组合。
- LD2410D 的波特率与上报帧格式（解析器已兼容二进制帧和 ASCII 输出，波特率在 115200 / 256000 间自动切换）。
- 背景逐像素渲染在 240MHz 下的实际帧率。
- OTA 上传速度、上传期间的动画表现和回滚流程。

## 第三方资源

| 名称 | 用途 | 许可证 |
|---|---|---|
| [LVGL](https://github.com/lvgl/lvgl) | UI 框架 | MIT |
| [ArduinoJson](https://github.com/bblanchon/ArduinoJson) | JSON 解析 | MIT |
| [Arduino-ESP32](https://github.com/espressif/arduino-esp32) | WiFi、WebServer、DNSServer、Preferences、Update | LGPL-2.1 |
| [Arduino_GFX](https://github.com/moononournation/Arduino_GFX) | NV3007 初始化序列参考 | BSD |
| [Inter](https://github.com/rsms/inter) | 西文与数字字体 | SIL OFL 1.1 |
| [Noto Sans SC](https://github.com/notofonts/noto-cjk) | 中文字体 | SIL OFL 1.1 |

## 许可证

[MIT](LICENSE) © 2026 jiangtao
