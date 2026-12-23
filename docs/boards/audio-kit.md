# Audio Kit · 公开版候选

目标为配备 ESP32-A1S-ES8388、ESP32 rev 3、8 MB Flash 和 PSRAM 的 Audio Kit 开发板。请确认具体板型和音频芯片。其他引脚版本及 AC101 未验证。

| 连接 | 位置 |
|---|---|
| ST7789 SCL / SDA | GPIO18 / GPIO23 |
| RES / DC / CS | GPIO19 / GPIO22 / GPIO14 |
| 左键 / 右键 | KEY1 GPIO36 / KEY6 GPIO5 |
| 音频 | LINE IN 输入，EARPHONES 监听。按实际接线选输入声道 |
| USB 串口 | 921600，版本 0.12.0-open-kit-usb |

按屏幕模组规格确认电源与背光，竖屏 240 × 320，测试时不插 microSD。仓库分支 `boards/audio-kit`，使用 `./pedal build-lcd-v3`。对应目录 `firmware/build/lcd-v3/`。

## 首次验证

保留原固件、用户数据备份和原始分区信息。仅在确认目标符合接线和分区条件后，使用本目标的 flash_args。正常启动后先保持静音，检查显示、两键和 USB 版本，再调低监听音量试 P01、P02 与 P07。最后在空位置另存、断电、上电回读。此公开候选尚待整套实板复验。
