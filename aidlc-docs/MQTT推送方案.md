# MQTT 推送方案

> 状态：已实现，待编译与真机验证
> 范围：设备定时把室内温湿度和天气数据以 JSON 推送到 MQTT 服务器，并支持 Home Assistant 自动发现；服务器地址、端口、主题、推送间隔在 Web 配置页设置。

## 1. 已确定的决策

| # | 决策 |
|---|---|
| D1 | MQTT 客户端用 Arduino 核心自带的 ESP-IDF `esp-mqtt`（`mqtt_client.h`，Apache-2.0，arduino-esp32 2.0.8 已编入），`platformio.ini` 不加依赖。它有自己的任务，断线自动重连 |
| D2 | 新建 `src/net/MqttManager.h/.cpp`，`NetworkManager::loopOnce()` 每秒调用 `MqttManager::tick()` |
| D3 | 推送数据从 `AppState::sensor()`、`AppState::weather()` 快照读取 |
| D4 | 主机、端口、主题、自动发现开关、设备名任一变化时销毁旧客户端并按新参数重建；只改推送间隔不重连 |
| D5 | 配置模式期间 MQTT 照常运行（STA 仍连着原网络时），Web 页“设备信息”显示的是实时连接状态 |
| D6 | 单主题、JSON 格式；QoS 0、不保留，页面不可配 |
| D7 | 无认证、无 TLS，只用 `mqtt://`。服务器地址分“主机”“端口”两个输入框 |
| D8 | Client ID 固定为 `AmbientFlow-XXXX`（MAC 后 4 位，与热点名一致），页面不可改 |
| D9 | 推送间隔 3～3600 秒自由填写，默认 60 秒。传感器每 10 秒采样一次，间隔小于 10 秒时连续几次的数值相同 |
| D10 | Home Assistant 自动发现可在页面开关，默认开启；发现前缀固定为 `homeassistant` |
| D11 | 连接状态只在 Web 页“设备信息”中显示，设备屏幕不显示，不新增字库字形 |

## 2. 配置对象（`/api/config` 的 `mqtt` 节）

```json
"mqtt": { "enabled": false, "host": "192.168.1.10", "port": 1883, "topic": "ambientflow/a1b2/state", "interval": 60, "haDiscovery": true }
```

| 字段 | 类型 | 取值 / 范围 | 默认值 |
|---|---|---|---|
| `mqtt.enabled` | bool | 是否启用推送 | false |
| `mqtt.host` | string | 主机名或 IPv4，≤ 63 字符（字母、数字、`.`、`-`）；启用时必填 | 空 |
| `mqtt.port` | int | 1～65535 | 1883 |
| `mqtt.topic` | string | 1～127 字节，不含 `+`、`#`；启用时必填；未启用时提交空串保持原值 | `ambientflow/<MAC 后 4 位小写>/state` |
| `mqtt.interval` | int | 3～3600（秒） | 60 |
| `mqtt.haDiscovery` | bool | Home Assistant 自动发现 | true |

- NVS 键：`mqen`、`mqhost`、`mqport`、`mqtopic`、`mqint`、`mqha`。`kConfigVersion` 不变，缺失的键按默认值补齐，老设备升级后 MQTT 默认关闭。
- POST 不带 `mqtt` 节时保持原配置不变。

## 3. 推送内容

发布到 `mqtt.topic`：

```json
{
  "device": "AmbientFlow",
  "ts": 1764489600,
  "indoor":  { "temp": 23.4, "hum": 45.2 },
  "weather": { "cond": "cloudy", "temp": 18.0, "hi": 21.0, "lo": 12.0, "hum": 60, "windPower": "<=3", "updatedAt": 1764486000 }
}
```

- `device`：设备名称；`ts`：推送时的 Unix 时间戳，NTP 未同步时为 `null`。
- `indoor`：已补偿的室内温湿度，一位小数；传感器无有效数据或异常时为 `null`。
- `weather`：天气未配置或从未成功获取时为 `null`；室外湿度无数据时 `hum` 为 `null`。`cond` 取值：`sunny` / `cloudy` / `overcast` / `lightRain` / `rain` / `heavyRain` / `storm` / `snow` / `fog`。
- `indoor`、`weather` 都为 `null` 时本次不推送。
- 连上服务器后立即推送一次，之后按间隔推送。

## 4. Home Assistant 自动发现

| 项目 | 内容 |
|---|---|
| 设备 ID | `af_<MAC 12 位小写十六进制>`，作为 HA 设备标识和各传感器 `unique_id` 前缀 |
| 发现主题 | `homeassistant/sensor/<设备ID>/<传感器>/config`，QoS 1、保留 |
| 可用性主题 | `ambientflow/<MAC 12 位>/availability`：连上后发布 `online`（保留）；遗嘱消息 `offline`（保留）；主动断开前先发布 `offline` |
| 设备信息 | 名称取设备名称，厂商 `Ambient Flow`，型号 `AmbientFlow`，软件版本取固件版本 |

| 传感器 | 名称 | 取值字段 | 单位 / 类型 |
|---|---|---|---|
| `indoor_temp` | Indoor Temperature | `indoor.temp` | °C，temperature |
| `indoor_hum` | Indoor Humidity | `indoor.hum` | %，humidity |
| `outdoor_temp` | Outdoor Temperature | `weather.temp` | °C，temperature |
| `outdoor_hum` | Outdoor Humidity | `weather.hum` | %，humidity |
| `temp_high` | Today High | `weather.hi` | °C，temperature |
| `temp_low` | Today Low | `weather.lo` | °C，temperature |
| `weather` | Weather | `weather.cond` | 文本 |
| `wind_power` | Wind Power | `weather.windPower` | 文本 |

- 对应节为 `null` 时值模板返回 `none`，HA 显示“未知”。
- 关闭自动发现后，设备每次连上服务器都向上述 8 个发现主题发布空的保留消息，HA 会删除这些传感器。
- 已知限制：直接关闭整个 MQTT 推送，或换了服务器地址时，旧服务器上的发现消息不会被清除，需要在 HA 中手动删除设备。

## 5. 验收标准（EARS）

1. 当 `mqtt.enabled` 为 true 且设备已连上 Wi-Fi 时，设备应连接 `mqtt.host:mqtt.port`，并每隔 `mqtt.interval` 秒向 `mqtt.topic` 推送一次第 3 节格式的数据。
2. 当 MQTT 连接建立时，设备应立即推送一次，然后按间隔继续推送。
3. 当 `mqtt.enabled` 为 false 时，设备不应建立 MQTT 连接。
4. 如果 MQTT 服务器不可达，设备应在后台重连，且 UI 刷新、传感器采集、天气更新不受影响。
5. 当用户在 Web 配置页修改 MQTT 参数并保存后，设备应按新参数重新连接，无需重启。
6. 当 `mqtt.enabled` 为 true 而主机、端口或主题为空或格式不符，或推送间隔超出 3～3600 时，页面应在对应字段提示；绕过页面直接提交时 `POST /api/config` 返回 400 和对应字段的中 / 英文提示。
7. 当 `mqtt.haDiscovery` 为 true 且 MQTT 连接建立时，设备应发布第 4 节的 8 条发现消息和 `online` 可用性消息，HA 中应自动出现该设备及其传感器。
8. 当 `mqtt.haDiscovery` 为 false 且 MQTT 连接建立时，设备应清除这 8 条发现消息。
9. 当设备断电或掉线超过约 45 秒（keepalive 30 秒 × 1.5）时，HA 中该设备应显示为不可用。
10. `GET /api/info` 应返回 `mqtt` 状态：`disabled` / `connecting` / `connected` / `error`。

## 6. 文件改动

| 文件 | 改动 |
|---|---|
| `src/net/MqttManager.h/.cpp` | 新增：客户端创建 / 重建、定时推送、HA 发现、连接状态 |
| `src/config/ConfigManager.h/.cpp` | `AppConfig` 增加 MQTT 字段；默认主题；NVS 读写；`toJson` / `fromJson` 与校验提示 |
| `src/net/NetworkManager.cpp` | 每秒调用 `MqttManager::tick()`（在配置模式暂停判断之前） |
| `src/provision/ProvisionManager.cpp` | `/api/info` 增加 `mqtt` 状态 |
| `src/main.cpp` | 任务表注释补充 MQTT |
| `web/index.html` | 新增“MQTT 推送”卡片、表单读写与校验、中英文文案、设备信息 MQTT 状态、演示数据 |
| `web/接口说明.md` | 补充 `mqtt` 配置节和 `/api/info` 的 `mqtt` 字段 |

## 7. 待验证

- 编译通过（`esp_mqtt_client_config_t` 为 IDF 4.4 的扁平结构）。
- 真机：连 Mosquitto 用 `mosquitto_sub -t 'ambientflow/#' -v` 观察推送与可用性消息；接入 HA 检查设备与 8 个传感器、断电后显示不可用、关闭自动发现后传感器被删除。
