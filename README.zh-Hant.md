[English](README.md) | [日本語](README.ja.md) | [简体中文](README.zh-Hans.md) | **繁體中文**

# ORIGENESIS

一款在 [M5Stack Cardputer Zero](https://docs.m5stack.com/en/CardputerZero) 上執行的合成器。
直接用裝置內建的鍵盤彈奏，不需要其他器材。

| | | |
|---|---|---|
| ![琴弦振動的平台鋼琴畫面](store/screenshots/01_grand_piano.png) | ![用步進音序彈奏的 PLAY 畫面](store/screenshots/02_play_step.png) | ![把影像當成聲音播放的畫面](store/screenshots/03_image_synth.png) |
| 平台鋼琴 | 用步進音序彈奏 | 把影像變成聲音 |
| ![波表畫面](store/screenshots/04_wavetable.png) | ![歌唱人聲與歌詞的畫面](store/screenshots/05_singing_voice.png) | ![循環錄音畫面](store/screenshots/06_looper.png) |
| 波表 | 唱出你輸入的歌詞 | 循環錄音 |

## 可以做什麼

- **64 個現成的音色：** 鋼琴、風琴、吉他、貝斯、弦樂、合唱、主奏、鋪底、鐘聲、打擊樂等。
- **14 種聲音引擎：** VA、FM、波表、加法、向量、西岸、模態、平台鋼琴、歌唱人聲、聲碼器、
  取樣器、磁帶、顆粒與影像合成。一個音色最多可以疊三個引擎，也可以依鍵盤音域分開。
- **會唱歌。** 用英文或羅馬字輸入歌詞，每按一個琴鍵就唱出下一個音節。
- **影像變成聲音。** 相機拍的照片、自己的影像檔，或是在 Web 編輯器裡畫的圖，都能直接當成聲音播放。
- **聲音設計：** 濾波器等處理單元、可以逐點繪製的包絡、LFO 與調變矩陣。傾斜裝置也能改變聲音。
- **演奏：** 琶音器、步進音序、故障（Glitch）效果、磁帶停止、58 種音階，還有可以疊加錄音的循環錄音。
- **效果：** 驅動、降位元、合唱、磁帶、梳狀、延遲與殘響，最後還有限幅器。
- **MIDI：** 可以接 USB MIDI 鍵盤，或是接在 Grove 連接埠上的 M5Stack Unit MIDI。
- **Web 編輯器：** 用同一個網路裡的手機或電腦瀏覽器製作聲音。預設為關閉，要自己開啟。
- **音色卡：** 把音色存成附 QR 碼的圖片，分享給別人。
- **四種語言：** 英文、日文、簡體中文、繁體中文。

## 支援的裝置

| | |
|---|---|
| Cardputer Zero | 支援所有功能 |
| Cardputer Zero Lite | 沒有相機和傾斜感測器，可以改用影像檔，以及用按鍵移動螢幕上的 PAD |

ORIGENESIS 可以直接在裝置出廠時的系統（Debian 13，64 位元）上執行。
內建的小喇叭是單聲道，也發不出低音，建議使用耳機。

## 安裝

**從 Store 安裝**（最簡單）：讓裝置連上網路，在主畫面上開啟 **Store**，搜尋 **ORIGENESIS**，
或輸入分享碼 **OGEN**，然後安裝。之後更新到新版本也用同樣的方法，音色、錄音和設定都會保留。

**用檔案安裝：** 只用裝置就能安裝。讓裝置連上網路，在啟動器的主畫面上開啟 **CLI**（終端機），
依序執行下面兩個指令：

```
curl -L -o /tmp/origenesis_1.0.0_arm64.deb https://github.com/oldtokage-collab/ORIGENESIS-synth/releases/download/v1.0.0/origenesis_1.0.0_arm64.deb
sudo apt install /tmp/origenesis_1.0.0_arm64.deb
```

有時會要求輸入裝置使用者的密碼，輸入時畫面上不會顯示任何內容。
要安裝其他版本，請把所有的 `1.0.0` 換成 Releases 頁面上的版本號碼：
<https://github.com/oldtokage-collab/ORIGENESIS-synth/releases>

如果啟動器的主畫面上沒有出現 ORIGENESIS，請重新啟動裝置。

解除安裝：`sudo apt remove origenesis`。你的音色、錄音和設定會留在家目錄的 `ORIGENESIS`
資料夾裡；不需要的話，再把這個資料夾刪除即可。

## 彈出第一個音

1. 在啟動器的主畫面選擇 **ORIGENESIS**，PLAY 畫面就會開啟。
2. 按 `A`，平台鋼琴會彈出 C（Do）。同時按 `A` `D` `G` 就是 C 大三和弦。
   `A` 到 `L` 這一排是白鍵，上面那一排是黑鍵。
3. 按住 `Space`，聲音會像踩著鋼琴踏板一樣延續。
4. `9` 和 `0` 切換到上一個、下一個音色。
5. `fn` + `S` 調小音量，`fn` + `D` 調大音量。
6. `fn` + `H` 顯示目前畫面可以用的按鍵。
7. 要結束時，按住 `ESC` 約 2.5 秒。

切換語言：按 `Shift` + `TAB` 開啟 **SET**，選擇 **LANGUAGE**。

ORIGENESIS 執行時會直接使用音效卡，所以聽不到其他應用程式的聲音；結束後就會恢復。

## 使用手冊

- **快速入門指南**（第一次使用請看這本）：[English](docs/manual/QuickStart_en.md) · [日本語](docs/manual/QuickStart_ja.md) · [简体中文](docs/manual/QuickStart_zh-Hans.md) · [繁體中文](docs/manual/QuickStart_zh-Hant.md)
- **參考指南**（所有畫面和按鍵的說明）：[English](docs/manual/Reference_en.md) · [日本語](docs/manual/Reference_ja.md) · [简体中文](docs/manual/Reference_zh-Hans.md) · [繁體中文](docs/manual/Reference_zh-Hant.md)

[Releases](https://github.com/oldtokage-collab/ORIGENESIS-synth/releases) 頁面上有相同內容的 PDF，還有 Windows 應用程式 **ORIGENESIS Material Prep**，
可以把你自己的聲音和圖片整理成 ORIGENESIS 能用的形式（[使用方法](tools/material_prep/README.md)，英文）。

在裝置上按 `fn` + `H`，可以顯示目前畫面的按鍵。另外也有[所有畫面的按鍵一覽](docs/keys/zh-Hant.md)。

## 建置

需要 CMake 3.16 以上的版本，以及支援 C++17 的編譯器。

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build
```

這會建置引擎、工具（例如把音色和樂譜轉成 WAV 檔的 `og_render`）和測試。
如果有 SDL3，還會建置 `og_sim`，可以在電腦上執行同樣的畫面和聲音。

詳細文件為英文：

- [在 Windows 上建置](docs/building_on_windows.md)
- [電腦上的模擬器](docs/simulator.md)
- [裝置](docs/device.md)：在電腦上交叉編譯，再複製到裝置。裝置的記憶體不夠，請不要在裝置上建置。

內部構造：[整體架構](docs/architecture.md)、[音色格式](docs/patch_format.md)、
[參數](docs/parameters.md)、[音色卡](docs/patch_card.md)、[新增聲音引擎](docs/adding_a_mode.md)。
各版本的變更請見[更新紀錄](CHANGELOG.md)。

## 授權

ORIGENESIS 採用 [MIT 授權條款](LICENSE)，© 2026 Tokagetchi。使用的字型和函式庫各有自己的授權：
[docs/third_party_licenses.md](docs/third_party_licenses.md)

ORIGENESIS 是獨立的個人專案，不是 M5Stack 的產品。

## 致謝

感謝 ORIGENESIS 所用函式庫 nlohmann/json、stb、QR Code generator、ZXing-C++、miniaudio 與 SDL
的作者，感謝 JetBrains Mono、Space Grotesk 與 Noto Sans 字型的製作者，也感謝打造
Cardputer Zero 的 M5Stack。
