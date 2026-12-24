"""Builds a small test collection with every kind of trouble (standard library only).

usage: python make_testset.py OUTPUT_DIR
"""
import os
import struct
import sys
import wave


def wav16(path, rate=44100, ch=1, n=2000):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, "wb") as w:
        w.setnchannels(ch)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(struct.pack("<h", 1000) * (n * ch))


def wav_raw(path, tag, bits, rate=48000, ch=1, n=500):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    data = b"\0" * (n * ch * bits // 8)
    fmt = struct.pack("<HHIIHH", tag, ch, rate, rate * ch * bits // 8, ch * bits // 8, bits)
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 28 + len(data)) + b"WAVEfmt " + struct.pack("<I", 16) + fmt)
        f.write(b"data" + struct.pack("<I", len(data)) + data)


def ext80(rate):
    import math
    m, e = math.frexp(rate)
    mant = int(m * (1 << 64))
    return struct.pack(">HQ", (e - 1 + 16383), mant)


def aiff(path, bits=16, rate=44100, ch=1, n=1000, aifc=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    width = (bits + 7) // 8
    data = b"".join(struct.pack(">h", (i % 200) * 100)[:width] if width <= 2 else b"\x00" * width for i in range(n * ch))
    comm = struct.pack(">HIH", ch, n, bits) + ext80(rate)
    if aifc:
        comm += aifc + b"\x00\x00"
    comm_c = b"COMM" + struct.pack(">I", len(comm)) + comm
    ssnd = b"SSND" + struct.pack(">I", 8 + len(data)) + b"\0" * 8 + data
    body = (b"AIFC" if aifc else b"AIFF") + comm_c + ssnd
    with open(path, "wb") as f:
        f.write(b"FORM" + struct.pack(">I", len(body)) + body)


def blob(path, data=b"x" * 64):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


LONG_EN = "Super Long Drum Collection Producer Edition Deluxe Anniversary Remastered Kicks Snares Hats"
LONG_JA = "ドラム大全集 プロデューサー向け特別編 とても長い名前のシリーズ 保存版 キックとスネアとハイハット"


def build(out):
    if os.name == "nt":  # some names below make the whole path longer than 260 characters
        out = "\\\\?\\" + os.path.abspath(out)
    j = os.path.join
    # Long names (ASCII and Japanese, 3 bytes per character).
    wav16(j(out, "Drums", "Kick", "A_really_long_file_name_" + "x" * 150 + ".wav"))
    wav16(j(out, "Drums", "Kick", "A_really_long_file_name_" + "x" * 140 + "_second.wav"))
    wav16(j(out, "ドラム", "バスドラム", "とても長い日本語のファイル名" * 6 + ".wav"))
    wav16(j(out, "ドラム", "バスドラム", "キック.wav"))
    # Too deep: 7 levels.
    wav16(j(out, "L1", "L2", "L3", "L4", "L5", "L6", "L7", "deep.wav"))
    wav16(j(out, "L1", "L2", "L3", "L4", "L5", "L6", "deep2.wav"))
    # Folder with a long name.
    wav16(j(out, ("A folder name that is much too long to be kept as it is " * 2).strip(), "one.wav"))
    # Names that clash only by letter case, and by shortening.
    wav16(j(out, "Case", "Hit.wav"))
    wav16(j(out, "Case", "Hit .wav"))  # same name after the trailing space is removed
    # Tape-like notes in long names.
    for note in ("C3", "C4", "C5"):
        wav16(j(out, "Flute", "Very_long_instrument_name_" + "y" * 130 + "_" + note + ".wav"))
    # Numbered series with long names (Vol 1 ... Vol 12): the numbers must survive shortening.
    for v in range(1, 13):
        wav16(j(out, "Series", "Super Long Drum Collection Deluxe Edition Vol %d" % v, "Kick.wav"))
        wav16(j(out, "Series", "Super Long Drum Collection Deluxe Edition Vol %d" % v, "Snare.wav"))
        wav16(j(out, "Files", LONG_EN + " Vol %d.wav" % v))
        wav16(j(out, "Files", LONG_EN + " Vol %02d Extra Hits.wav" % v))
        wav16(j(out, "Files", LONG_JA + " 第%d巻.wav" % v))
        for note in ("C3", "C4"):
            wav16(j(out, "Choir", "Epic Long Mellotron Choir Series Extended Deluxe Anniversary Remastered Edition Vol %d_%s.wav" % (v, note)))
    # Formats.
    wav_raw(j(out, "Formats", "float32.wav"), 3, 32)
    wav_raw(j(out, "Formats", "pcm24_96k_stereo.wav"), 1, 24, 96000, 2)
    wav_raw(j(out, "Formats", "pcm8.wav"), 1, 8)
    wav_raw(j(out, "Formats", "adpcm.wav"), 2, 4)
    wav_raw(j(out, "Formats", "rate_384k.wav"), 1, 16, 384000)
    wav_raw(j(out, "Formats", "float64.wav"), 3, 64)
    wav_raw(j(out, "Formats", "rate_4k.wav"), 1, 16, 4000)
    aiff(j(out, "Formats", "aiff16.aif"))
    aiff(j(out, "Formats", "aiff24_stereo.aiff"), 24, 48000, 2)
    aiff(j(out, "Formats", "aiff8.aif"), 8)
    aiff(j(out, "Formats", "aifc_sowt.aifc"), 16, aifc=b"sowt")
    aiff(j(out, "Formats", "aifc_ima4.aifc"), 16, aifc=b"ima4")
    blob(j(out, "Formats", "song.mp3"))
    blob(j(out, "Formats", "song.flac"))
    blob(j(out, "Formats", "song.ogg"))
    blob(j(out, "Formats", "fake.wav"), b"not really a wav file at all")
    blob(j(out, "Formats", "readme.txt"))
    blob(j(out, ".hidden", "x.wav"))
    blob(j(out, "Formats", ".DS_Store"))
    # Images.
    blob(j(out, "Pics", "photo.png"), b"\x89PNG\r\n\x1a\n" + b"\0" * 32)
    blob(j(out, "Pics", "deep", "er", "photo2.JPG"), b"\xff\xd8\xff" + b"\0" * 32)
    blob(j(out, "Pics", "bitmap.bmp"), b"BM" + b"\0" * 32)
    blob(j(out, "Pics", "broken.png"), b"hello")
    blob(j(out, "Pics", "anim.gif"), b"GIF89a")


if __name__ == "__main__":
    build(sys.argv[1])
