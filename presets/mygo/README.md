# Anon 与 Rana · 十个演奏预设

搭配公开固件 **0.12.1** 和 [Mac 控制器 1.2.1](https://github.com/yoyouC/pedalboard-controller-mac)。从控制器导入本目录的十份 JSON，优先使用新位置，避免覆盖自己的调节。预设 ID 由板上剩余位置分配。名字和分组分别存储，例如 Acoustic 与 ANON。请先降低监听音量。

**所有 AMP 和 OD1 沿用原演示版学生模型与参数。** 两个 OD 槽都能开关和调节 Soul Food 或 Hizumi。十个预设的 OD2 原本都旁路，公开副本保持旁路并预选同组常用过载。Rana Glass、Rana Slide 原来在旁路的 OD1 中存有 Soul Food，此处也保留这个选择。

| 预设 | 发声的过载 | 箱头 | 原版 CAB 参考 | 公开版可自行开启的合成 CAB |
|---|---|---|---|---|
| [Anon Acoustic](Anon-Acoustic.json) | 旁路 | VC30 Clean | 旁路 | 建议继续旁路 |
| [Anon Clean](Anon-Clean.json) | 旁路 | VC30 Clean | DC30 U87 | Open 2×12 |
| [Anon Edge](Anon-Edge.json) | Soul Food | VC30 Clean | DC30 U87 | Open 2×12 |
| [Anon Palm-Mute](Anon-Palm-Mute.json) | Soul Food | VC30 Drive | Orange V30 | Closed 4×12 |
| [Anon Crunch](Anon-Crunch.json) | Soul Food | VC30 Drive | DC30 U87 | Open 2×12 |
| [Rana Glass](Rana-Glass.json) | 旁路 | VC30 Clean | DC30 R121 | Open 2×12 |
| [Rana Slide](Rana-Slide.json) | 旁路 | Supro Black Magick | Mesa EVM12L | Open 1×12 |
| [Rana Dist](Rana-Dist.json) | Hizumi | Supro Black Magick | Mesa EVM12L | Open 1×12 |
| [Rana Harmony](Rana-Harmony.json) | Hizumi | Supro Black Magick | JTM50 Greenback | Open 2×12 |
| [Rana Lead](Rana-Lead.json) | Hizumi | Supro Black Magick | Mesa EVM12L | Open 1×12 |

## 音色差异

- **全部 CAB 默认关闭。** Tone Factor 名称仅供寻找替代音色。[资源说明](../../docs/替代资源.md)列出了自行替换 IR 的方法。直接接监听音箱或耳机时可以先打开预选的合成 CAB，失真高频会有明显变化。
- Rana Lead 把 Asato Chorus 与 Echo 换成公共算法 Chorus 和 Delay。保留 1.82 Hz、深度 33%、混合 14%，以及 105 ms、反馈 22%、混合 17%。两个算法的频响和动态可能不同。已旁路的压缩槽预选 Optical，继续旁路。
- 没有打包原始 NAM、商业插件、Tone Factor IR、设备存储镜像或录音。详情见[学生模型来源和旋钮范围](https://github.com/yoyouC/pedalboard-dsp-core/tree/main/asato/mygo)。

## 验证

在固件仓根目录执行 `python3 tools/check_preset.py presets/mygo/*.json` 检查完整十槽。`python3 tests/mygo/test_tones.py` 对照原板导出的 OD1 与 AMP 记录摘要，覆盖型号、启用位和浮点参数。`./pedal test` 还会用模拟设备逐份导入、重启、加载和导出。

发布前在同一台 Mac 上以 FP32、每块 128 帧对比原工程与公开版。十组按预设启用的 DRIVE → AMP 和五组单模型测试各处理 192 块，共 368640 帧，PCM 逐位一致。测试信号为确定性噪声、静音和满幅边界，比较范围截至 AMP。整链、模拟输出和板端性能仍需实机复核。
