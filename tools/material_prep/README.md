# ORIGENESIS Material Prep

A small Windows tool that turns a folder of sound / image files into a copy that
ORIGENESIS (Cardputer Zero synth) can use as is. Your original files are never
changed: the tool only reads them and writes a copy to another folder.

日本語: 素材集のフォルダ（例: A）を選んでボタンを押すと、`Samples/A/...` の形で、ORIGENESIS で使える名前・フォルダの深さ・形式に整えたコピーを別のフォルダに作ります。元のファイルは変更しません。画面の言語は、ウィンドウの右上の「Language / 言語 / 语言 / 語言」で切り替えられます（English・日本語・简体中文・繁體中文。最初は英語で、選んだ言語は次回も覚えています）。

### 日本語での要点

- 書き出し先フォルダは、**中身があってもかまいません**。同じ場所（例: `A`）に `A/Samples/<パック名>/` を何回でも追加できます。**すでにあるファイルは上書きも変更もしません。**
- 書き出す前に、書き出し先にあるものと名前を比べます。大文字と小文字だけの違い、NFC / NFD の違い（Mac 由来の日本語名）は同じ名前とみなします。Samples・Tapes・Tables・Images のどれでも同じです。
- 同じ名前のパックのフォルダが書き出し先にあるときは、**1 回だけ**次から選びます。
  1. 別の名前で書き出す（`_2`、`_3` …。127 バイトの上限は守ります。前のものはそのまま）
  2. 足りない分だけ追加する（同じ中身のファイルは飛ばし、同じ名前で中身が違うファイルには番号を付けます。同じ書き出しをもう一度しても何も増えません）
  3. やめる（何も書きません）
- Samples / Tapes / Tables / Images が入った構成のフォルダを選んだときは、それぞれの直下のフォルダを 1 つのパックとして、同じ規則で扱います。Samples などの直下に置かれたファイル（パックのフォルダなし）も上書きせず、同じ中身なら飛ばし、違えば番号を付けます。
- 書き出しは、隠し名の一時ファイルに書いてから正しい名前に変えます。途中で失敗しても、壊れたファイルは残りません。
- 一覧（CSV）は **「一覧（CSV）も書き出し先に保存する」** にチェックを入れたときだけ保存します（最初はオフ。選んだ内容は次回も覚えています）。名前は `material_prep_report_<パック名>.csv` で、前の一覧は上書きしません。
- 書き出せなかったファイルの数は、書き出しが終わった画面に出ます。理由は表の「理由」の列（CSV を保存したときは CSV にも）にあります。
- コマンドライン版: `--on-conflict rename|merge|abort` と `--csv`。

## Language

The window starts in English. Choose **English**, **日本語**, **简体中文** or **繁體中文** at the top right
(**Language / 言語 / 语言 / 語言**); the choice is remembered for the next start (in
`%APPDATA%\ORIGENESIS_MaterialPrep\settings.json`). You can change it at any time: the chosen folders, the
preview table and the names you typed stay, and the reasons and messages on the screen change with it. The CSV
list is written in the language chosen when you press Export. The language never changes the converted files or their names.

The command line is in English unless you add `--lang ja`, `--lang zh-Hans` or `--lang zh-Hant`.

## How to use

1. Start `ORIGENESIS_MaterialPrep.exe`.
2. Choose the **material folder** (your sample collection) and an **output folder**. The output folder may already hold files (for example the
   results of earlier runs): files that are already there are **never replaced** (see below).
3. The name of the chosen folder is kept as the first folder: a collection folder `A` becomes
   `Samples/A/...` (the path ORIGENESIS will see). `A` counts as the first of the 4 folder levels and
   its bytes count toward the 127-byte path limit; if its name is long or has forbidden characters it is
   shortened / replaced like any other folder. Choose where its audio files go (Samples / Tapes / Tables).
   Pictures (`.png .jpg .jpeg .bmp`) always go to `Images`. If the chosen folder already has
   `Samples`, `Tapes`, `Tables` or `Images` folders of its own (it is a data folder), they are used as
   they are and nothing is added.
4. Press **Preview**. The table shows every file: the original name, the new name, what changed,
   and for skipped files the reason. Nothing is written yet.
   - If the name of the chosen folder is too long (or has forbidden characters), a box appears
     above the table. It shows how many bytes the name may use, with a recommended short name already
     typed in. Edit it if you like: while you type it shows the bytes left and warns about characters
     that cannot be used. Press **Use this name** (or just Export).
   - To change any other new name, **double-click its row**: a window shows every folder and the
     file name of that row. Type the names you want; each one is checked for length, forbidden
     characters and clashes with other names in the same folder before it is accepted.
5. Press **Export**. The files are copied. If the output already has a pack of the same name, you are
   asked once what to do (see "Adding to a folder that already has files").
   Tick **Also save the list (CSV)** if you want the table as a file; it is off at first and the
   window remembers your choice. The CSV is saved in the output folder as
   `material_prep_report_<pack name>.csv` (UTF-8 with BOM, opens in Excel); an older list is never
   overwritten (a number is added when the name is taken).
   When it is done the window says how many files were **not** written. Their reasons are always in
   the Reason column of the table (and in the CSV, if you chose to save one).
6. Put the result into ORIGENESIS (see below). The CSV can be deleted.

### Adding to a folder that already has files

You can use one output folder again and again, for example `A`, and add `A/Samples/<pack name>/` with
every run. **Nothing that is already in the output is ever replaced or changed.** Before writing, the
tool compares the new names with what the output holds. Names that differ only in upper / lower case,
or only in NFC / NFD form (macOS style Japanese), count as the same name. This is checked for
Samples, Tapes, Tables and Images alike.

- A *pack* is the first folder below `Samples` / `Tapes` / `Tables` / `Images` (`Samples/<pack>/...`).
  If the output already has a folder with the pack's name, you choose **once** (for all such packs):
  1. **Write under another name**: `<pack>_2`, `_3`, ... (kept within the 127-byte limit). The old pack stays as it is.
  2. **Add only what is missing**: a file that is already there with identical content is skipped
     (shown as "Already there"); a file with the same name but different content is written with a
     number (`kick_2.wav`; for Tapes the note stays last, `flute_2_C4.wav`). Folders that exist are
     used with the spelling they already have. Running the same export again therefore adds nothing.
  3. **Cancel**: nothing is written.
- Files that sit directly in `Samples` / `Tapes` / ... (no pack folder) are never replaced either:
  identical ones are skipped, different ones get a number.
- If the material folder already has `Samples`, `Tapes`, `Tables` or `Images` folders of its own
  (the data-folder shape), every folder directly below them is a pack, and the same rules apply to each.
  Pictures found in an audio folder go to `Images`, as before.
- Every file is first written under a hidden temporary name (`.matprep-....tmp`) and renamed when it
  is complete, so an error (disk full, ...) never leaves a half-written file under a real name. If
  the name was taken in the meantime the file is not written and is reported as an error.

Command line: `--on-conflict rename|merge|abort` answers the question (without it the tool stops and
asks you to choose when a same-name pack exists); `--csv` saves the list.

### Where the output goes

The output has the shape of the ORIGENESIS data folder. Copy the **contents** of each of its
`Samples`, `Tapes`, `Tables`, `Images` folders into the same folder of the data folder
(`~/ORIGENESIS/Samples` etc. on the device, or the same folders over USB / SFTP / the Web editor):

```
output\Samples\A\kick.wav     ->     ~/ORIGENESIS/Samples/A/kick.wav
output\Images\A\photo.png     ->     ~/ORIGENESIS/Images/A/photo.png
```

The **New** column of the preview (and the CSV, if saved) is exactly that path inside the data folder.

Command line (for testing, or scripts): `ORIGENESIS_MaterialPrep.exe INPUT OUTPUT --kind Tapes --lang ja`
(`--dry-run` only lists). `--root-name "Short Name"` sets the name of the top folder instead of the
automatic short name (it is refused with the reason if it is too long or has forbidden characters). With Python: `python material_prep.py INPUT OUTPUT`.

## What it fixes

The limits come from the ORIGENESIS source (`app/material_path.*`, `app/wav.cpp`, `app/material.cpp`).

| Problem | What the tool does |
|---|---|
| Path longer than 127 UTF-8 bytes (`Samples/...` counted too) | Shortens the file name and, if needed, the folder names **by cutting out the middle**, so the start and the end stay: `Super Long Drum Collection Vol 12` becomes `Super Long Dr~Vol 12`. A series number at the end (`Vol 12`, `_03`, `第12巻`) is always kept, and numbers inside the cut part are put back when there is room. The extension is kept; for Tapes the note at the end of the name (`_C4`) is kept too. If it still does not fit, the file is skipped. |
| Name clash after shortening (or names that differ only in upper/lower case) | Adds `_2`, `_3` ... Because the end of a name is kept, `Vol 1` ... `Vol 12` do not meet each other; if shortened names still clash, the Changes column says so. |
| Characters `/ \ : ? * " < > \|`, control characters, a leading `.`, a trailing `.` or space, Windows device names (`CON`, `NUL`, ...) | Replaced by `_` (a leading `.` / trailing `.` or space is removed; `CON` becomes `_CON`). |
| Japanese (UTF-8) names | Kept. Names are cut by bytes but never in the middle of a character. |
| More than 4 folder levels under Samples / Tapes / Tables (the chosen folder `A` is level 1) | The 4th folder and everything below are merged into one folder: `Samples/A/B/C/D/E/x.wav` becomes `Samples/A/B/C/D_E/x.wav`. |
| Images deeper than one folder (the Web editor handles `Images/<folder>/<file>`) | Merged the same way into one folder: `A/Pics/x.png` becomes `Images/A_Pics/x.png`. |
| `.aif` / `.aiff` in `Tables` (Tables take WAV only) | Converted to WAV (same bit depth, 8 bit becomes 16 bit). A loop stored in the AIFF is not carried over. |
| Not usable: MP3, FLAC, OGG, AAC, compressed WAV (ADPCM ...), 64 bit float, sample rate outside 8-192 kHz, broken files, other files | Skipped; the reason is shown in the table (and in the CSV, if saved). (Converting MP3 / FLAC is not supported in this version.) |

Hidden files and folders (names starting with `.`) are ignored.

Accepted audio: WAV and AIFF / AIFF-C (uncompressed, `sowt`, `fl32`), PCM 8 / 16 / 24 / 32 bit or
float 32, 8000-192000 Hz, any number of channels (ORIGENESIS uses the first two).

The output folder must not be inside the material folder (or the other way around). The material
folder itself is only read.

## Files that are not written

Files that are broken or that ORIGENESIS cannot use are **not written** to the output: unsupported or
broken audio (MP3, FLAC, compressed WAV, bad sample rate, a damaged file, ...), pictures that are
not really PNG / JPEG / BMP, files that are neither audio nor pictures, and files whose path
cannot be shortened to 127 bytes. They are never changed or removed in your material folder. The
preview marks them "Skipped" with the reason; after the export the window shows
"N files were not written", and each reason is in the table's Reason column (and in the CSV, if you
saved one).

## Windows warning (SmartScreen)

The `.exe` is not code-signed. When you start it, Windows may show **"Windows protected your PC"**
(Microsoft Defender SmartScreen). This is normal for unsigned programs. If you downloaded the file
from the official ORIGENESIS release page: click **More info**, then **Run anyway**. If the file
was downloaded in a zip and will not start at all, right-click the `.exe` (or the zip before
extracting) -> **Properties** -> tick **Unblock** -> OK. You can also run the tool from source with
Python (below), which needs no `.exe`.

## Build

Needs Python 3.10 or later for Windows (python.org installer, with tcl/tk, which is the default).

```powershell
cd tools\material_prep
.\build_exe.ps1        # makes dist\ORIGENESIS_MaterialPrep.exe
python -m unittest discover -s tests
python tests\make_testset.py C:\temp\matprep_testset   # a collection full of trouble, for trying
```

The tests open the window out of sight to check that nothing is lost, cut or overlapping in any language (about a
minute and a half in all; `tests.test_material_prep` and the classes of `tests.test_lang` can run side by side).

The words of the window are in `matprep/i18n.py`. A new text needs all four languages, with the same `{...}`
fields: the tests fail when one is missing. Use the words of ORIGENESIS itself (`lang/*.json`), and write Traditional
Chinese as it is said in Taiwan instead of converting the Simplified text.

No third-party Python packages are used at run time (PyInstaller is only needed to build the `.exe`).
