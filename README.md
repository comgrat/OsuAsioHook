# osu! ASIO Bridge (for osu!stable)

针对最新正式版 `osu!stable`（`osu!.exe 1.3.3.8` / `bass.dll 2.4.15.2` / `bass_fx.dll 2.4`）编写的**独立原生 32-bit ASIO Hook 引擎与控制面板**，零磁盘修改游戏文件，直接通过 Windows COM `IASIO` 接口与声卡/USB DAC 通信。

## 快速使用

1. 从 [Releases](https://github.com/comgrat/OsuAsioHook/releases) 下载 Windows x86 压缩包，完整解压后运行 `OsuAsioControl.exe`。
2. 在左侧下拉框选择你的 32-bit ASIO 驱动（例如 `TOPPING Pro USB Audio Device` 或 `Realtek ASIO`，留空 `Auto` 则优先自动选择独立 USB DAC ASIO 驱动，失败自动回退）。
3. 可先点击 **Test ASIO Chime / 试音检测** 验证硬件直出声音、采样率、缓冲和延迟，也可点击 **Driver Control Panel** 打开声卡驱动面板调整缓冲大小。
4. 点击 **LAUNCH osu!stable WITH ASIO**：启动器会以 `CREATE_SUSPENDED` 方式启动 `osu!.exe`，在游戏调用 `BASS_Init` 之前完成 `OsuAsioHook.dll` 注入，全程不修改任何游戏磁盘文件（`osu!.exe` / `bass.dll` / `bass_fx.dll` MD5 保持 100% 原样）。
5. 游戏运行期间，右侧混音增益、音乐/音效微调、延迟偏移补偿、柔限幅器和三次插值重采样均可**热生效（无需重启游戏）**。

> 注意：任何通过进程内存 Hook 拦截 `bass.dll` 的工具均属于第三方底层音频插件。建议先在离线模式或本地谱面下验证延迟与音效表现；如需排位联机请自行评估官方第三方插件策略。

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
   - **QPC 亚毫秒时钟插值 + 硬件延迟补偿**：基于每个缓冲帧精确源字节时间戳 + `QueryPerformanceCounter` 插值，消除暂停恢复瞬间跳变与 Seek 残留旧位置；内置虚拟默认设备（`ENABLED | DEFAULT | INIT`）防止 `osu!.exe` 设备轮询器在游戏中误触发 `BASS_Free` 重置。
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
│   ├── OsuAsioSelfTest.exe     # 真实 bass.dll + bass_fx.dll 集成测试程序
│   └── assets\                 # 过渡版 UI 图标与横幅图像
├── src\
│   ├── hook\                   # C++17 核心 Hook / ASIO COM / 无锁混音器源码
│   ├── ui\                     # C# WinForms 控制面板 & 注入器源码
│   └── tests\                  # 自动化集成测试源码
├── assets\                     # 图像源文件
├── .toolchain\                 # 便携式 Zig 0.14.0 C++ 编译链
└── build.ps1                   # 一键重新编译脚本
```

## 开源许可

本项目的原创代码采用 [MIT 许可证](LICENSE)，版权归 comgrat 所有。分发时请保留版权声明和许可全文，Windows 发布包中也附有 `LICENSE`。

osu!stable、BASS、BASS_FX 和 ASIO 驱动由各自的权利人提供，适用各自的许可条款。发布包不包含游戏、`bass.dll`、`bass_fx.dll` 或声卡驱动。
