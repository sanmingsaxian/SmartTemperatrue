# SmartTemperature — ESP32-C3 PT100 温度监测与报警

[![Build ESP32-C3 Firmware](IMG_6195.dng
)

> 仓库地址：https://github.com/sanmingsaxian/SmartTemperatrue

## 项目简介

基于 **Xminc3 (ESP32-C3)** 开发板，使用 **ESP-IDF** 框架。通过 ADC 采集 **PT100** 铂电阻温度，SSD1306 OLED（I2C）实时显示，并支持 WiFi 联网、JSON 格式报警上报。项目支持 3D 打印外壳，适合小型化温度监测节点部署。
>⚠️如果pt100直接用adc的pin连接测量需要串联一个1000欧姆的电阻

## 功能特性

- **温度采集**：GPIO1 / GPIO2 双 ADC 通道读取 PT100 信号
- **本地显示**：SSD1306 OLED 0.96″，128×64，I2C 接口
- **网络报警**：WiFi 连接后，超温通过 HTTP/MQTT 发送 JSON 报警
- **CI 自动构建**：GitHub Actions 自动编译 ESP32-C3 固件，产物可下载
- **Tag 自动发布**：打 `v*` tag 自动创建 Release，附带 `merged-binary.bin`
- **可 3D 打印外壳**：模型链接见下文

## 硬件清单

| 硬件 | 规格 | 数量 |
| :--- | :--- | :--- |
| 主控板 | Xminc3 (ESP32-C3) | 1 |
| 温度传感器 | PT100 | 1 |
| 显示屏 | SSD1306 OLED 0.96″ I2C | 1 |
| 供电/烧录 | Type-C 数据线 | 1 |
| 外壳 | 3D 打印件（自行设计） | 1 |

## 引脚接线

| 模块 | 信号 | ESP32-C3 引脚 |
| :--- | :--- | :--- |
| OLED | SDA | **GPIO3** |
| OLED | SCL | **GPIO4** |
| OLED | VCC / GND | 3.3V / GND |
| PT100 | ADC 测量点 1 | **GPIO1** |
| PT100 | ADC 测量点 2 | **GPIO2** |
| PT100 | 激励 / 地 | 按分压或恒流电路连接 |

> ⚠️ PT100 在 0℃ 时约 100Ω，变化量很小。直接使用 ESP32-C3 内部 ADC 精度有限，建议采用恒流源或运放电路；若使用分压电阻方案，请确保节点电压不超过 3.3V。

##⚠️ 一定要在main.c里配置自己的引脚还有wifi_cfg

## 软件环境 ！！！编译失败后要在ssd1306依赖的.c和.h文件加上“#include <string.h>”

- **框架**：ESP-IDF v5.4（CI 中使用 `release-v5.4`）
- **第三方依赖**：仅 `ssd1306` 驱动（I2C OLED）
- **WiFi / HTTP / JSON**：ESP-IDF 原生组件（`esp_wifi`、`esp_http_client`、`cJSON`）
- **ADC**：`esp_adc/adc_oneshot`

板子的doc：https://oshwhub.com/tenclass01/xmini_c3

## 本地编译

```bash
git clone https://github.com/sanmingsaxian/SmartTemperatrue.git
cd SmartTemperatrue
. $HOME/esp/esp-idf/export.sh
idf.py set-target esp32c3
idf.py menuconfig   # 配置 WiFi / 报警阈值
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor


by ChenhaoZhang
2262881823@qq.com
