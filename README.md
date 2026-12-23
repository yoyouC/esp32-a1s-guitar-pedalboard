# MYGO Pedalboard · ESP32 开源版

用 ESP32-A1S-ES8388、240 × 320 竖装 ST7789 屏幕和两颗按键运行十槽吉他效果链。可独立调音和保存，也能接入配套 Mac 串口控制器。Wi-Fi 关闭，默认上电静音。

**0.12.1-rc1 为公开版候选。** 两块板共用同一套逻辑和目录，按构建目标选择不同接线与串口。两条板型分支保留各自的候选基线，目前指向同一代码提交。候选固件待实板验证。视频版的五款过载与箱头学生模型均已收录，Tone Factor 箱体保留占位。

## 先试视频里的音色

**[十份 Anon / Rana 预设与音色表](presets/mygo/README.md)** · [下载预设 ZIP](https://github.com/yoyouC/esp32-a1s-guitar-pedalboard/releases/download/v0.12.1-rc1/MYGO-Ten-Presets.zip) · [没有开发板时用自己的干声试听](https://github.com/yoyouC/esp32-lstm-audio-creator#readme)

- Anon 的典型组合为 EHX Soul Food → Laney VC30 Clean 或 Drive。Rana 的失真与主音使用 Hizumi → Supro Black Magick。两种过载都能在 OD1、OD2 独立选择。
- 公开副本保留十份原预设的 OD1 和 AMP 型号、开关与参数。OD2 继续旁路，预选本组过载。CAB 默认旁路，可手动开启预选的合成 IR。Rana Lead 的 Chorus 和 Delay 换用公共算法。整链音色会有差异。
- 配套 [Mac 串口控制器](https://github.com/yoyouC/pedalboard-controller-mac) 用于连接开发板后导入、调音和另存。本组预设与下方九份出厂示例分开，刷入固件不会覆盖你的音色库。

| 配套仓库 | 内容 |
|---|---|
| [pedalboard-dsp-core](https://github.com/yoyouC/pedalboard-dsp-core) | 十槽 DSP、[五个学生模型与来源](https://github.com/yoyouC/pedalboard-dsp-core/tree/main/asato/mygo)、合成 IR |
| [pedalboard-controller-mac](https://github.com/yoyouC/pedalboard-controller-mac) | Mac USB 调音和预设管理 |
| [esp32-lstm-audio-creator](https://github.com/yoyouC/esp32-lstm-audio-creator) | 合成信号训练示例、C99 导出与离线音色测试 |
| [pedalboard-y4-hardware](https://github.com/yoyouC/pedalboard-y4-hardware) | 自制 Y4 原理图、PCB、Gerber 与贴装资料 |

## 两种硬件

| 选择板型 | 对应分支 | 在本仓根目录构建 | 串口 | 版本 |
|---|---|---|---|---|
| [Audio Kit 开发板](docs/boards/audio-kit.md) | `boards/audio-kit` | `./pedal build-lcd-v3` | 921600 | 0.12.1-open-kit-usb |
| [Y4 自制板](docs/boards/y4.md) | `boards/y4` | `./pedal build-y4-v3` | 115200 | 0.12.1-open-y4-usb |

## 从音色开始

Gate → Comp → OD1 → OD2 → Amp → Cab → EQ → Chorus → Delay → Reverb。48 kHz 单声道，每块 128 帧。两个 OD 可独立设置。完整的 31 种可选效果、单位和参数范围见 [控制目录](docs/controls/catalog.json)。

1. P01 Init 为只读旁路预设。P02 Soft OD、P03 Hard Clip、P07 SVF 可分别试听三种独立过载。P06 Twin OD 示范两个过载串联。P02–P10 的出厂文件见 [示例预设](presets)，P11–P32 可继续新建。输入、输出和静音独立于音色。
2. 在演奏页短按左右键切换预设，短按双键切换静音，长按右键进入链条。链条页短按左右键选槽，长按右键开关该槽，短按双键编辑参数，长按双键进入保存。第一次试听请先调低外接音箱音量。
3. 若已有演示版预设，先读 [资源占位说明](placeholders/README.md) 和 [替代步骤](docs/替代资源.md)。新模型使用独立编号，缺失型号不会被自动替换成别的音色。

## 从源码构建

开发环境使用 macOS、Python 3.12、C17 编译器、CMake、Git、已安装 ESP32 工具链的 ESP-IDF 5.5.6。将本仓和 `pedalboard-dsp-core` 两个 Git 仓库放在同一父目录。确保内核为 [指定提交](core.lock) 且没有本地修改。首次安装需要连接软件包源。默认 IDF 目录为 `~/esp/esp-idf-v5.5.6`，其他位置请设置 `PEDAL_IDF_PATH`。内核目录由 `PEDAL_CORE_DIR` 指定。

```sh
./pedal setup
./pedal test
.venv-host/bin/python tools/catalog.py --check
./pedal build-lcd-v3
# 使用 Y4 时改为 ./pedal build-y4-v3
```

各目标产物在 `firmware/build/lcd-v3/` 或 `firmware/build/y4-v3/`。测试覆盖预设、按键、页面、启动数值自检和模拟 NVS。部署前逐一确认板型、模组版本、Flash 容量、PSRAM、分区和接线。请先通过旧版导出预设，保留可恢复的整片备份。刷机使用对应目录的 `flash_args`。不要混刷、整片擦除或直接将本包当作旧版的无损升级。

分区表将 NVS 放在 0x9000，大小 0x6000，应用位于 0x10000，上限 2 MiB。公开版以 `mygo_open_v1` 独立保存预设，与旧库共享物理 NVS 空间。旧库不会自动迁移，剩余空间不足时可能无法保存。0x210000 的可选循环音频分区不包含示例录音，刷入已有板时也不会清空该区域。

## 串口和配套仓库

Mac 应用见 `pedalboard-controller-mac` 的公开版 1.2.1。关闭其他串口应用后，也可用以下命令读取目录和导出。将 `PORT` 替换为实际端口，Audio Kit 改用 921600。

```sh
./pedal preset --port PORT --baud 115200 list
./pedal preset --port PORT --baud 115200 export 2 soft-od.json
./pedal preset --help
```

训练与导出示例在 `esp32-lstm-audio-creator`，共用内核在 `pedalboard-dsp-core`，Y4 生产文件在 `pedalboard-y4-hardware`。发布清单记录同一轮的五个仓库版本。

自有软件采用 [Apache-2.0](LICENSE)。另见 [NOTICE](NOTICE) 的合成 IR 署名和 [字体许可](tools/mygo/FONT-LICENSES.txt)。本项目是独立制作的吉他效果器。
