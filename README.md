# osu! ASIO Bridge (for osu!stable)

适用于 Windows 上的 `osu!stable`（`osu!.exe 1.3.3.8` / `bass.dll 2.4.15.2` / `bass_fx.dll 2.4`）。32 位原生音频引擎通过 Windows COM `IASIO` 接口与声卡或 USB DAC 通信，无需改写游戏文件。

> **旧版用户请升级到 v1.1.1。** v1.1.0 在连续播放时可能把当前位置误报为曲首或上次定位点。v1.1.1 修复了这一时钟错误。升级前请先关闭控制面板，再完全退出 osu!，确保游戏卸载旧版 DLL。
>
> 自动化测试覆盖了音频时钟和混音器，无法验证游戏中的血量、判定或成绩。请遵守 [osu! 公平游玩规则](https://osu.ppy.sh/wiki/zh/Rules)，建议仅离线使用。遇到时间或血量异常时，请停用插件，关闭面板后重启游戏，避免提交受影响的成绩。

## 下载与使用

1. 从 [GitHub Releases](https://github.com/comgrat/OsuAsioHook/releases/latest) 下载 Windows x86 压缩包，完整解压到新目录，再运行 `OsuAsioControl.exe`。请让控制面板和 `OsuAsioHook.dll` 保持同一版本。
2. 在右侧 **ASIO 设备** 中选择 32 位驱动。自动选择会优先尝试独立 USB 声卡。选择采样率和缓冲大小，点击 **应用设置**。缓冲大小也可手动输入 4 到 4096 之间的采样数。
3. 点击 **试音** 确认所选设备能正常出声。需要调整声卡参数时，点击 **驱动面板**。
4. v1.1.1 发布包随附的 `config.ini` 默认关闭 **自动连接 osu!**，可用左侧按钮手动启动或连接。自行编译、删除配置或沿用旧设置时，自动连接可能已开启，请先检查右侧开关。
5. 在 osu! 内调整音量和全局偏移。面板忽略旧配置中的额外增益和手动时钟偏移，保留自动延迟补偿、柔限幅器与重采样的原有设置。
6. 点击右上角的月亮切换到深色模式，点击太阳恢复浅色。面板会记住选择。切换主题不会重启音频流或应用正在编辑的设备设置。

![浅色模式预览，设备信息为模拟值](docs/control-panel.png)
![深色模式预览，设备信息为模拟值](docs/control-panel-dark.png)

## 架构设计：为什么解决了常见社区 ASIO Hook 的音效 Bug？

本工具采用 **「保留原版 BASS 解码 + 原生无锁 Float32 混音 + 直连 COM ASIO」** 混合架构，彻底消除社区工具（如 `AsioHookForOsu` / `bassmix` 魔改 / 外部 Hitsound 播放器）的典型缺陷：

1. **保留原版 `bass.dll` (No-Sound 设备 0) & `bass_fx.dll` 解码器**
   - 完整保留 `BASS_CONFIG_MP3_OLDGAPS = 1` 与 `BASS_CONFIG_MF_DISABLE = 1`，保证新老谱面的 MP3 帧头偏移与原版 `osu!stable` 逐采样一致。
   - 原生透传 `BASS_SampleGetInfo` / `BASS_SampleGetData`，完美兼容 `osu!.exe` 的音效前导静音自动裁剪逻辑。
   - 严格还原 `< 1024B` 静音自定义音效调用 `BASS_SampleCreate(0, ...)` 返回 `0` 的行为，不会误回退到默认皮肤音效。
   - 保留原生 `BASS_FX_TempoCreate`（DT/HT 变速不变调）与 `BASS_FX_ReverseCreate`（倒放）及所有 `BASS_ChannelGetTags` 标签解析。
2. **音乐 + 音效单流无锁 32-bit Float 实时混音器（`mixer_engine.cpp`）**
   - 音乐与全部 Hitsound / UI / 滑条 / 转盘音效在**同一个 ASIO 输出流**内混音，无需 ASIO4ALL 双设备分流。
   - 实时音频回调（`bufferSwitch`）在变更播放位置时跳过正在重置的流，全程无需等待控制线程、零堆分配、**永不跨入 .NET CLR**（音乐解码运行在独立高优先级 C++ 解码线程 + SPSC 环形缓冲），彻底避免 .NET GC 停顿导致的爆音。
   - **4 点三次 Hermite 重采样**：支持任意 DAC 硬件采样率（44.1k / 48k / 88.2k / 96k / 192kHz）与动态频率变化（Nightcore 1.5x、失败渐慢至 101 Hz、转盘 `spinnerspin` 20kHz → 100kHz 顺滑变频、循环接缝无咔哒声）。
   - **正确返回音效通道长度（`BASS_ChannelGetLength`）**：修复社区 Hook 忽略 Sample 通道长度导致 `osu!.exe` 跳过转盘升调的 Bug。
   - **完整复音抢占与防爆音包络**：支持 256 路全局音效池、按 `max` 与 `BASS_SAMPLE_OVER_POS` / `BASS_SAMPLE_OVER_VOL` 抢占、代际句柄防误杀、`BASS_ATTRIB_PAN` 左右声像、`BASS_ATTRIB_NORAMP` 零攻击延迟及滑条/暂停 0.5ms 微淡出消爆音。
   - **无破坏 FFT2048 & 电平采集**：主菜单跳动 Logo 与频谱可视化从独立已渲染播放 tap 缓冲计算，绝不消耗解码流导致音乐快进或卡顿。
   - **播放时钟与硬件延迟补偿**。每次音频回调按当前缓冲区的有效时长限制 `QueryPerformanceCounter` 插值。读取快照发生冲突时返回最近的播放位置。连续正向播放时保持位置单调，显式定位、重新播放、循环和倒放可改变播放方向或位置。
   - **透明零延迟柔限幅器**：多轨高音量音效叠加时自动在 `-0.5 dBFS` 以上平滑柔限幅，防止 DAC 整型削波刺耳爆音。

## 构建与回归测试

源码构建需要 Windows、.NET Framework 的 32 位 C# 编译器，以及 Zig 0.14.0。将 Windows x86_64 版 Zig 解压到项目的 `.toolchain\zig-windows-x86_64-0.14.0\`，确保该目录内有 `zig.exe` 和 `lib\`。

在项目目录运行 `.\build.ps1 -RunTest` 会重新编译 DLL、控制面板和测试程序，再依次运行原生边界测试、三种模拟时钟、真实 ASIO 设备和自测进程内的热挂载测试。真实设备测试会播放短测试音。编译或测试失败时，脚本会报告失败步骤并返回错误。

测试程序默认在输出目录、输出目录的上两级目录和当前目录查找一对 32 位 `bass.dll` 与 `bass_fx.dll`。如果游戏装在其他位置，使用 `-BassDirectory` 指定目录。可以用 `-OutputDirectory` 指向新的空目录验证干净构建。

```powershell
.\build.ps1 -RunTest -BassDirectory 'D:\Games\osu!' -OutputDirectory '.\build-check'
```

## 目录结构

```
OsuAsioHook\
├── bin\
│   ├── OsuAsioControl.exe      # 独立控制面板 & 启动注入器 (32-bit)
│   ├── OsuAsioHook.dll         # 原生 C++ ASIO Hook 引擎 (32-bit, 无外部依赖)
│   └── OsuAsioSelfTest.exe     # 真实 bass.dll + bass_fx.dll 集成测试程序
├── src\
│   ├── hook\                   # C++17 核心 Hook / ASIO COM / 无锁混音器源码
│   ├── ui\                     # C# WinForms 控制面板 & 注入器源码
│   └── tests\                  # 自动化集成测试源码
├── assets\                     # 构建时嵌入控制面板的图标与角色插画
├── .toolchain\                 # 便携式 Zig 0.14.0 C++ 编译链
└── build.ps1                   # 一键重新编译脚本
```

## 开源许可

本项目的原创代码采用 [MIT 许可证](LICENSE)，版权归 comgrat 所有。分发时请保留版权声明和许可全文，Windows 发布包中也附有 `LICENSE`。

osu!stable、BASS、BASS_FX 和 ASIO 驱动由各自的权利人提供，适用各自的许可条款。发布包不包含游戏、`bass.dll`、`bass_fx.dll` 或声卡驱动。
