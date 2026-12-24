"""Header check and AIFF -> WAV conversion (standard library only).

The accepted formats mirror app/wav.cpp of ORIGENESIS: PCM 8/16/24/32 bit and
float32, 8..192 kHz, WAV and uncompressed AIFF / AIFF-C (NONE, twos, sowt, fl32).
"""
import os
import struct
from dataclasses import dataclass

MIN_RATE = 8000
MAX_RATE = 192000


class AudioError(Exception):
    def __init__(self, code, **args):
        super().__init__(code)
        self.code = code
        self.args_ = args


@dataclass
class AudioInfo:
    container: str = "wav"  # "wav" or "aiff"
    sample_rate: int = 0
    channels: int = 0
    bits: int = 0
    is_float: bool = False
    frames: int = 0
    data_at: int = 0
    data_len: int = 0
    big_endian: bool = False


def _u16(b, o=0):
    return struct.unpack_from("<H", b, o)[0]


def _u32(b, o=0):
    return struct.unpack_from("<I", b, o)[0]


def _ext80(b):
    """An 80-bit IEEE extended float (the AIFF sample rate)."""
    exp = ((b[0] & 0x7F) << 8) | b[1]
    mant = int.from_bytes(b[2:10], "big")
    if exp == 0 and mant == 0:
        return 0.0
    return mant * 2.0 ** (exp - 16383 - 63)


def read_info(path):
    """Reads and checks the header. Raises AudioError when ORIGENESIS could not use the file."""
    with open(path, "rb") as f:
        size = os.fstat(f.fileno()).st_size
        head = f.read(12)
        if len(head) < 12:
            raise AudioError("not_audio")
        if head[:4] == b"FORM" and head[8:12] in (b"AIFF", b"AIFC"):
            return _read_aiff(f, size, head[8:12] == b"AIFC")
        if head[:4] != b"RIFF" or head[8:12] != b"WAVE":
            raise AudioError("not_audio")
        return _read_wav(f, size)


def _read_wav(f, size):
    tag = ch = bits = sr = 0
    have_fmt = False
    data_at = -1
    data_len = 0
    p = 12
    while p + 8 <= size:
        f.seek(p)
        c = f.read(8)
        if len(c) < 8:
            break
        cid = c[:4]
        ln = _u32(c, 4)
        avail = size - (p + 8)
        if cid == b"fmt " and ln >= 16 and avail >= 16:
            body = f.read(min(ln, 26, avail))
            if len(body) < 16:
                break
            tag, ch, sr, bits = _u16(body, 0), _u16(body, 2), _u32(body, 4), _u16(body, 14)
            if tag == 0xFFFE and len(body) >= 26:
                tag = _u16(body, 24)  # WAVE_FORMAT_EXTENSIBLE: the sub-format
            have_fmt = True
        elif cid == b"data":
            data_at = p + 8
            data_len = min(ln, avail)
        p += 8 + ln + (ln & 1)
    if not have_fmt or data_at < 0 or ch == 0 or tag not in (1, 3):
        if have_fmt and tag not in (1, 3) and ch:
            raise AudioError("wav_tag", tag=tag)
        raise AudioError("wav_layout")
    if not (MIN_RATE <= sr <= MAX_RATE):
        raise AudioError("rate", rate=sr)
    if not ((tag == 1 and bits in (8, 16, 24, 32)) or (tag == 3 and bits == 32)):
        raise AudioError("bits", bits=bits, float=(tag == 3))
    frames = data_len // ((bits // 8) * ch)
    if frames == 0:
        raise AudioError("empty")
    return AudioInfo("wav", sr, ch, bits, tag == 3, frames, data_at, data_len, False)


def _read_aiff(f, size, aifc):
    comm = None
    ssnd = None
    p = 12
    while p + 8 <= size:
        f.seek(p)
        c = f.read(8)
        if len(c) < 8:
            break
        cid = c[:4]
        ln = struct.unpack(">I", c[4:8])[0]
        if cid == b"COMM":
            body = f.read(min(ln, 64))
            need = 22 if aifc else 18
            if len(body) < need:
                raise AudioError("aiff_broken")
            ch, frames, ssize = struct.unpack(">HIH", body[:8])
            rate = _ext80(body[8:18])
            comp = body[18:22] if aifc else b"NONE"
            comm = (ch, frames, ssize, rate, comp)
        elif cid == b"SSND":
            body = f.read(8)
            if len(body) < 8:
                raise AudioError("aiff_broken")
            off = struct.unpack(">I", body[:4])[0]
            at = p + 16 + off
            ssnd = (at, max(0, min(ln - 8 - off, size - at)))
        p += 8 + ln + (ln & 1)
    if comm is None or ssnd is None:
        raise AudioError("aiff_broken")
    ch, frames, ssize, rate, comp = comm
    if ch == 0:
        raise AudioError("aiff_broken")
    flt = False
    big = True
    if comp in (b"NONE", b"twos"):
        pass
    elif comp == b"sowt":
        big = False
    elif comp in (b"fl32", b"FL32"):
        flt = True
    else:
        raise AudioError("aiff_comp", comp=comp.decode("latin-1"))
    if flt:
        if ssize != 32:
            raise AudioError("bits", bits=ssize, float=True)
        bits = 32
    else:
        if not 1 <= ssize <= 32:
            raise AudioError("bits", bits=ssize, float=False)
        bits = ((ssize + 7) // 8) * 8
    if not (MIN_RATE <= rate <= MAX_RATE):
        raise AudioError("rate", rate=int(rate))
    frames = min(frames, ssnd[1] // ((bits // 8) * ch))
    if frames == 0:
        raise AudioError("empty")
    return AudioInfo("aiff", int(round(rate)), ch, bits, flt, frames, ssnd[0], ssnd[1], big)


def aiff_to_wav(src, dst, info):
    """Writes the same audio as a WAV file (16/24/32 bit PCM or float32; 8 bit becomes 16 bit)."""
    width = info.bits // 8
    out_bits = 16 if info.bits == 8 else info.bits
    out_width = out_bits // 8
    frame_in = width * info.channels
    total = info.frames * frame_in
    data_bytes = info.frames * out_width * info.channels
    if data_bytes > 0xFFFFFFFF - 64:
        raise AudioError("too_big")
    with open(src, "rb") as fi, open(dst, "wb") as fo:
        tag = 3 if info.is_float else 1
        fo.write(b"RIFF" + struct.pack("<I", 36 + data_bytes) + b"WAVEfmt ")
        fo.write(struct.pack("<IHHIIHH", 16, tag, info.channels, info.sample_rate,
                             info.sample_rate * out_width * info.channels, out_width * info.channels, out_bits))
        fo.write(b"data" + struct.pack("<I", data_bytes))
        fi.seek(info.data_at)
        left = total
        step = frame_in * 65536
        while left > 0:
            chunk = fi.read(min(step, left))
            if not chunk:
                raise AudioError("aiff_broken")
            left -= len(chunk)
            chunk = chunk[: len(chunk) // width * width]
            if width == 1:  # signed 8 bit -> the high byte of a 16 bit sample
                o = bytearray(2 * len(chunk))
                o[1::2] = chunk
                chunk = bytes(o)
            elif info.big_endian:
                o = bytearray(len(chunk))
                for i in range(width):
                    o[i::width] = chunk[width - 1 - i::width]
                chunk = bytes(o)
            fo.write(chunk)
