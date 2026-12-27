[English](README.md) | **日本語** | [简体中文](README.zh-Hans.md) | [繁體中文](README.zh-Hant.md)

# ORIGENESIS

[M5Stack Cardputer Zero](https://docs.m5stack.com/ja/CardputerZero) で動くシンセサイザーです。
本体のキーボードがそのまま鍵盤になります。ほかの機材は要りません。

| | | |
|---|---|---|
| ![弦が動くグランドピアノの画面](store/screenshots/01_grand_piano.png) | ![ステップパターンで演奏中の PLAY 画面](store/screenshots/02_play_step.png) | ![画像を音として鳴らしている画面](store/screenshots/03_image_synth.png) |
| グランドピアノ | ステップパターンで演奏 | 画像を音にする |
| ![ウェーブテーブルの画面](store/screenshots/04_wavetable.png) | ![歌う声と歌詞の画面](store/screenshots/05_singing_voice.png) | ![ルーパーの画面](store/screenshots/06_looper.png) |
| ウェーブテーブル | 入力した歌詞で歌う声 | ルーパー |

## できること

- **すぐに弾ける 64 のパッチ（音色）:** ピアノ、オルガン、ギター、ベース、ストリングス、
  合唱、リード、パッド、ベル、打楽器など。
- **14 種類の音源:** VA、FM、ウェーブテーブル、加算、ベクター、ウエストコースト、モーダル、
  グランドピアノ、歌う声、ボコーダー、サンプラー、テープ、グラニュラー、画像シンセ。
  1 つのパッチに 3 つまで重ねたり、鍵盤の範囲で分けたりできます。
- **歌います。** 英語かローマ字で歌詞を入力すると、鍵盤を押すたびに 1 音節ずつ進みます。
- **画像が音になります。** カメラで撮った写真、手持ちの画像、Web エディターで描いた絵を、
  そのまま音として鳴らせます。
- **音作り:** フィルターなどの処理、点をつないで描くエンベロープ、LFO、モジュレーション
  マトリクス。本体を傾けて音を変えることもできます。
- **演奏:** アルペジエーター、ステップパターン、グリッチ、テープストップ、58 の音階、
  重ね録りできるルーパー。
- **エフェクト:** ドライブ、クラッシュ、コーラス、テープ、コム、ディレイ、リバーブ。
  最後にリミッターが付きます。
- **MIDI:** USB の MIDI キーボードや、Grove 端子の M5Stack Unit MIDI をつなげます。
- **Web エディター:** 同じネットワークにあるスマートフォンやパソコンのブラウザーで
  音を作れます。自分でオンにするまでは動きません。
- **パッチカード:** パッチを QR コード付きの画像として保存し、人に渡せます。
- **4 つの言語:** 英語、日本語、簡体字中国語、繁体字中国語。

## 対応する本体

| | |
|---|---|
| Cardputer Zero | すべての機能が使えます |
| Cardputer Zero Lite | カメラと傾きのセンサーがありません。代わりに、画像ファイルと、キーで動かす画面の PAD を使えます |

買ったときのシステム（Debian 13、64 ビット）のままで動きます。
本体の小さなスピーカーはモノラルで、低い音が出ません。イヤホンをおすすめします。

## 入れ方

**Store から**（いちばん簡単です）: 本体をネットワークにつなぎ、ホーム画面で **Store** を開きます。
**ORIGENESIS** で検索するか、共有コード **OGEN** を入力して、インストールします。新しい版への
更新も、ここからできます。パッチ、録音、設定は残ります。

**ファイルから:** 本体だけで入れられます。本体をネットワークにつなぎ、ランチャーのホーム画面で
**CLI**（ターミナル）を開いて、次の 2 つのコマンドを順に実行します。

```
curl -L -o /tmp/origenesis_1.0.0_arm64.deb https://github.com/oldtokage-collab/ORIGENESIS-synth/releases/download/v1.0.0/origenesis_1.0.0_arm64.deb
sudo apt install /tmp/origenesis_1.0.0_arm64.deb
```

本体のユーザーのパスワードを聞かれることがあります。打った文字は画面に出ません。
別の版を入れるときは、`1.0.0` を全部、Releases のページにある版の番号に替えてください。
<https://github.com/oldtokage-collab/ORIGENESIS-synth/releases>

ランチャーのホーム画面に ORIGENESIS が出ないときは、本体を再起動してください。

削除するときは `sudo apt remove origenesis` です。パッチ、録音、設定は、ホームフォルダの
`ORIGENESIS` フォルダに残ります。要らなければ、このフォルダも消してください。

## 最初の音

1. ランチャーのホーム画面で **ORIGENESIS** を選びます。PLAY 画面が開きます。
2. `A` を押すと、グランドピアノの「ド」が鳴ります。`A` `D` `G` を一緒に押すと
   「ド・ミ・ソ」の和音です。`A` から `L` の列が白い鍵盤、その上の列が黒い鍵盤です。
3. `Space` を押している間は、ピアノのペダルのように音が伸びます。
4. `9` と `0` で、前と次のパッチに移ります。
5. `fn` + `S` で音量を下げ、`fn` + `D` で上げます。
6. `fn` + `H` で、今の画面で使えるキーを表示します。
7. 終わるときは、`ESC` を約 2.5 秒押し続けます。

画面を日本語にするには、`Shift` + `TAB` で **SET** を開き、**LANGUAGE** を選びます。

ORIGENESIS はサウンドカードを直接使うので、動いている間は、ほかのアプリの音が出ません。
終わると元に戻ります。

## マニュアル

- **クイックスタートガイド**（初めての人はこちら）: [English](docs/manual/QuickStart_en.md) · [日本語](docs/manual/QuickStart_ja.md) · [简体中文](docs/manual/QuickStart_zh-Hans.md) · [繁體中文](docs/manual/QuickStart_zh-Hant.md)
- **リファレンスガイド**（すべての画面とキーの説明）: [English](docs/manual/Reference_en.md) · [日本語](docs/manual/Reference_ja.md) · [简体中文](docs/manual/Reference_zh-Hans.md) · [繁體中文](docs/manual/Reference_zh-Hant.md)

同じものの PDF が、[Releases](https://github.com/oldtokage-collab/ORIGENESIS-synth/releases) のページにあります。手持ちの音や画像を
ORIGENESIS で使える形に整える Windows 用のアプリ **ORIGENESIS Material Prep** も、同じページにあります
（[使い方](tools/material_prep/README.md)）。

本体の `fn` + `H` で、今の画面のキーを表示できます。[すべての画面のキーの一覧](docs/keys/ja.md)もあります。

## ビルド

CMake 3.16 以降と、C++17 のコンパイラーが必要です。

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build
```

エンジンと道具（パッチと楽譜を WAV にする `og_render` など）、テストがビルドされます。
SDL3 があれば、同じ画面と音を PC で動かす `og_sim` もできます。

くわしい資料は英語です。

- [Windows でのビルド](docs/building_on_windows.md)
- [PC のシミュレーター](docs/simulator.md)
- [本体](docs/device.md): PC でクロスビルドして転送します。メモリーが足りないので、
  本体ではビルドしないでください。

内部の作り: [全体の構成](docs/architecture.md)、[パッチの形式](docs/patch_format.md)、
[パラメーター](docs/parameters.md)、[パッチカード](docs/patch_card.md)、
[音源の足し方](docs/adding_a_mode.md)。版ごとの変更は[変更履歴](CHANGELOG.md)にあります。

## ライセンス

ORIGENESIS は [MIT ライセンス](LICENSE)です（© 2026 Tokagetchi）。使っているフォントと
ライブラリーには、それぞれのライセンスがあります:
[docs/third_party_licenses.md](docs/third_party_licenses.md)

ORIGENESIS は個人が作っているもので、M5Stack の製品ではありません。

## 謝辞

ORIGENESIS が使っているライブラリー nlohmann/json、stb、QR Code generator、ZXing-C++、
miniaudio、SDL の作者の皆さん、フォント JetBrains Mono、Space Grotesk、Noto Sans を
作った皆さん、そして Cardputer Zero を作った M5Stack に感謝します。
