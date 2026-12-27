[English](README.md) | [日本語](README.ja.md) | **简体中文** | [繁體中文](README.zh-Hant.md)

# ORIGENESIS

一款运行在 [M5Stack Cardputer Zero](https://docs.m5stack.com/zh_CN/CardputerZero) 上的合成器。
直接用设备自带的键盘演奏，不需要其他器材。

| | | |
|---|---|---|
| ![琴弦振动的三角钢琴画面](store/screenshots/01_grand_piano.png) | ![使用步进音序演奏的 PLAY 画面](store/screenshots/02_play_step.png) | ![把图像当作声音播放的画面](store/screenshots/03_image_synth.png) |
| 三角钢琴 | 用步进音序演奏 | 把图像变成声音 |
| ![波表画面](store/screenshots/04_wavetable.png) | ![歌唱人声和歌词的画面](store/screenshots/05_singing_voice.png) | ![循环录音画面](store/screenshots/06_looper.png) |
| 波表 | 唱出您输入的歌词 | 循环录音 |

## 功能

- **64 个即开即用的音色：** 钢琴、风琴、吉他、贝斯、弦乐、合唱、主音、铺底、钟声和打击乐等。
- **14 种音源引擎：** VA、FM、波表、加法、矢量、西海岸、模态、三角钢琴、歌唱人声、声码器、
  采样器、磁带、颗粒和图像合成。一个音色最多可叠加三个引擎，也可以按键盘音区分开。
- **会唱歌。** 用英语或罗马字输入歌词，每按一个琴键就唱出下一个音节。
- **图像变成声音。** 相机拍的照片、自己的图像文件，或在 Web 编辑器里画的图，都可以直接当作声音播放。
- **声音设计：** 滤波器等处理模块、逐点绘制的包络、LFO 和调制矩阵。倾斜设备也能改变声音。
- **演奏：** 琶音器、步进音序、故障效果、磁带停止、58 种音阶，以及可叠加录音的循环录音。
- **效果：** 驱动、降比特、合唱、磁带、梳状、延迟和混响，最后还有限制器。
- **MIDI：** 可连接 USB MIDI 键盘，或接在 Grove 接口上的 M5Stack Unit MIDI。
- **Web 编辑器：** 用同一网络内的手机或电脑的浏览器制作声音。默认关闭，需要自己开启。
- **音色卡：** 把音色保存为带二维码的图像，分享给别人。
- **四种语言：** 英语、日语、简体中文和繁体中文。

## 支持的设备

| | |
|---|---|
| Cardputer Zero | 支持全部功能 |
| Cardputer Zero Lite | 没有相机和倾斜传感器，可以改用图像文件，以及用按键移动屏幕上的 PAD |

ORIGENESIS 可直接在设备出厂的系统（Debian 13，64 位）上运行。
自带的小扬声器是单声道，也发不出低音，建议使用耳机。

## 安装

**从 Store 安装**（最简单）：让设备连上网络，在主屏幕上打开 **Store**，搜索 **ORIGENESIS**，
或输入分享码 **OGEN**，然后安装。以后更新到新版本也用同样的方法，音色、录音和设置都会保留。

**用文件安装：** 只用设备就能安装。让设备连上网络，在启动器的主屏幕上打开 **CLI**（终端），
依次运行下面两条命令：

```
curl -L -o /tmp/origenesis_1.0.0_arm64.deb https://github.com/oldtokage-collab/ORIGENESIS-synth/releases/download/v1.0.0/origenesis_1.0.0_arm64.deb
sudo apt install /tmp/origenesis_1.0.0_arm64.deb
```

有时会要求输入设备用户的密码，输入时屏幕上不会显示任何内容。
要安装其他版本，请把所有的 `1.0.0` 换成 Releases 页面上的版本号：
<https://github.com/oldtokage-collab/ORIGENESIS-synth/releases>

如果启动器的主屏幕上没有出现 ORIGENESIS，请重启设备。

卸载：`sudo apt remove origenesis`。您的音色、录音和设置会保留在主目录的 `ORIGENESIS`
文件夹中；不再需要时，可以删除这个文件夹。

## 弹出第一个音

1. 在启动器的主屏幕上选择 **ORIGENESIS**，PLAY 画面就会打开。
2. 按 `A`，三角钢琴会发出 C（do）。同时按 `A` `D` `G` 是 C 大三和弦。
   `A` 到 `L` 这一排是白键，上面一排是黑键。
3. 按住 `Space`，声音会像踩下钢琴踏板一样延续。
4. `9` 和 `0` 切换到上一个、下一个音色。
5. `fn` + `S` 减小音量，`fn` + `D` 增大音量。
6. `fn` + `H` 显示当前画面可用的按键。
7. 退出时，按住 `ESC` 约 2.5 秒。

切换语言：按 `Shift` + `TAB` 打开 **SET**，选择 **LANGUAGE**。

ORIGENESIS 运行时直接使用声卡，因此听不到其他应用的声音；退出后恢复原状。

## 说明书

- **快速入门指南**（第一次使用请看这本）：[English](docs/manual/QuickStart_en.md) · [日本語](docs/manual/QuickStart_ja.md) · [简体中文](docs/manual/QuickStart_zh-Hans.md) · [繁體中文](docs/manual/QuickStart_zh-Hant.md)
- **参考指南**（所有画面和按键的说明）：[English](docs/manual/Reference_en.md) · [日本語](docs/manual/Reference_ja.md) · [简体中文](docs/manual/Reference_zh-Hans.md) · [繁體中文](docs/manual/Reference_zh-Hant.md)

[Releases](https://github.com/oldtokage-collab/ORIGENESIS-synth/releases) 页面上有相同内容的 PDF，还有 Windows 应用 **ORIGENESIS Material Prep**，
可以把您自己的声音和图片整理成 ORIGENESIS 能使用的形式（[使用方法](tools/material_prep/README.md)，英文）。

在设备上按 `fn` + `H`，可以显示当前画面的按键。另有[所有画面的按键一览](docs/keys/zh-Hans.md)。

## 构建

需要 CMake 3.16 或更高版本，以及支持 C++17 的编译器。

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build
```

这会构建引擎、工具（例如把音色和乐谱变成 WAV 文件的 `og_render`）和测试。
如果有 SDL3，还会构建 `og_sim`，可以在电脑上运行同样的画面和声音。

详细资料为英文：

- [在 Windows 上构建](docs/building_on_windows.md)
- [电脑上的模拟器](docs/simulator.md)
- [设备](docs/device.md)：在电脑上交叉编译后复制到设备。设备内存不足，请不要在设备上构建。

内部结构：[整体架构](docs/architecture.md)、[音色格式](docs/patch_format.md)、
[参数](docs/parameters.md)、[音色卡](docs/patch_card.md)、[添加音源引擎](docs/adding_a_mode.md)。
各版本的变更见[更新日志](CHANGELOG.md)。

## 许可证

ORIGENESIS 采用 [MIT 许可证](LICENSE)，© 2026 Tokagetchi。所用的字体和库有各自的许可证：
[docs/third_party_licenses.md](docs/third_party_licenses.md)

ORIGENESIS 是独立的个人项目，并非 M5Stack 的产品。

## 致谢

感谢 ORIGENESIS 所用的库 nlohmann/json、stb、QR Code generator、ZXing-C++、miniaudio 和 SDL
的作者，感谢 JetBrains Mono、Space Grotesk 和 Noto Sans 字体的制作者，也感谢制作
Cardputer Zero 的 M5Stack。
