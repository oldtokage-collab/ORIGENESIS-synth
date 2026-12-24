"""Draws the ORIGENESIS icons from the logo's zero.

    python store/icon/make_icons.py

Writes next to this file:
    icon_256.png          the Store's icon (app-builder.json)
    launcher_100.png      the launcher's icon
    origenesis.ico        Windows (16 .. 256 px)
    preview.png           every size, as it is and enlarged

The shapes are those of origenesis_mark.svg. The lines are drawn a little
thicker the smaller the icon is, so that the stripe does not close up; at
24 px and below there is no room for a stripe and the zero is one line.

Needs Python with Playwright and its WebKit.
"""
import base64
import struct
import zlib
from pathlib import Path

from playwright.sync_api import sync_playwright

HERE = Path(__file__).resolve().parent
BG, RED, WHITE = "#0E1117", "#E8343A", "#F2F2F2"
ICO_SIZES = (16, 20, 24, 32, 40, 48, 64, 128, 256)

# from this size up: (ring, gap, orbit, planet radius, side of the square in logo units)
LINES = (
    (128, (5.4, 1.9, 1.15, 2.9, 70.0)),  # the logo as it is
    (64, (6.0, 2.1, 1.5, 3.2, 66.0)),
    (40, (7.0, 2.4, 2.0, 3.8, 63.0)),
    (32, (7.6, 2.4, 2.4, 4.2, 62.0)),
    (0, (6.0, 0.0, 3.0, 4.8, 60.0)),
)


def svg(size, rounded=False, lines=None):
    ring, gap, orbit, planet, side = lines or next(v for least, v in LINES if size >= least)
    x, y = 18.35 - side / 2, 23.7 - side / 2
    radius = side * 0.18 if rounded else 0
    stripe = f'<ellipse cx="18" cy="24" rx="16.5" ry="23" stroke="{BG}" stroke-width="{gap}"/>' if gap else ""
    return (
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{x} {y} {side} {side}" width="{size}" height="{size}">'
        f'<rect x="{x}" y="{y}" width="{side}" height="{side}" rx="{radius}" fill="{BG}"/><g fill="none">'
        f'<ellipse cx="18" cy="24" rx="16.5" ry="23" stroke="{RED}" stroke-width="{ring}"/>{stripe}'
        f'<ellipse cx="18" cy="24" rx="31" ry="8" stroke="{WHITE}" stroke-width="{orbit}" transform="rotate(-58 18 24)"/>'
        f'<circle cx="35" cy="-1" r="{planet}" fill="{WHITE}"/></g></svg>')


def pixels(png):
    """(width, rows of RGBA) of an 8 bit RGB / RGBA PNG without interlace."""
    pos, data, w, h, ch = 8, b"", 0, 0, 4
    while pos < len(png):
        n, kind = struct.unpack(">I4s", png[pos:pos + 8])
        body = png[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, depth, colour, _, _, lace = struct.unpack(">IIBBBBB", body)
            assert depth == 8 and colour in (2, 6) and lace == 0
            ch = 4 if colour == 6 else 3
        elif kind == b"IDAT":
            data += body
        pos += 12 + n
    raw, stride, rows, prev = zlib.decompress(data), w * ch, [], bytes(w * ch)
    for y in range(h):
        kind = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - ch] if i >= ch else 0
            b = prev[i]
            c = prev[i - ch] if i >= ch else 0
            if kind == 4:
                p = a + b - c
                d = (abs(p - a), abs(p - b), abs(p - c))
                add = a if d[0] <= d[1] and d[0] <= d[2] else b if d[1] <= d[2] else c
            else:
                add = (0, a, b, (a + b) // 2)[kind]
            line[i] = (line[i] + add) & 255
        prev = bytes(line)
        rows.append(b"".join(prev[i:i + ch] + (b"\xff" if ch == 3 else b"") for i in range(0, stride, ch)))
    return w, rows


def ico_image(png):
    """An entry of an .ico: PNG at 256 px, else a 32 bit bitmap with its mask."""
    w, rows = pixels(png)
    if w >= 256:
        return png
    head = struct.pack("<IiiHHIIiiII", 40, w, w * 2, 1, 32, 0, 0, 0, 0, 0, 0)
    body = b"".join(bytes((r[i + 2], r[i + 1], r[i], r[i + 3])) for r in reversed(rows) for i in range(0, w * 4, 4))
    return head + body + bytes(((w + 31) // 32) * 4 * w)


def write_ico(path, pngs):
    images = [(size, ico_image(png)) for size, png in pngs]
    out, at = struct.pack("<HHH", 0, 1, len(images)), 6 + 16 * len(images)
    for size, data in images:
        out += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(data), at)
        at += len(data)
    path.write_bytes(out + b"".join(data for _, data in images))


def main():
    with sync_playwright() as p:
        browser = p.webkit.launch()
        page = browser.new_page()

        def shot(html, w, h, clear=False):
            page.set_viewport_size({"width": w, "height": h})
            page.set_content(f"<style>*{{margin:0;padding:0}}svg{{display:block}}</style>{html}")
            return page.screenshot(omit_background=clear)

        store = shot(svg(256), 256, 256)
        launcher = shot(svg(100), 100, 100)
        (HERE / "icon_256.png").write_bytes(store)
        (HERE / "launcher_100.png").write_bytes(launcher)
        windows = [(s, shot(svg(s, rounded=True), s, s, clear=True)) for s in ICO_SIZES]
        write_ico(HERE / "origenesis.ico", windows)

        def img(png, size, zoom=1):
            return (f'<img src="data:image/png;base64,{base64.b64encode(png).decode()}" width="{size * zoom}" '
                    f'height="{size * zoom}" style="image-rendering:pixelated;margin:0 14px 0 0;vertical-align:bottom">')

        plain = shot(svg(100, lines=LINES[0][1]), 100, 100)
        rows = [("Store 256 / launcher 100 / the logo's own lines at 100",
                 img(store, 256) + img(launcher, 100) + img(plain, 100)),
                ("Launcher 100, enlarged x3: adjusted lines / the logo's own lines", img(launcher, 100, 3) + img(plain, 100, 3)),
                ("Windows, as they are: 16 20 24 32 40 48 64 128", "".join(img(d, s) for s, d in windows[:-1])),
                ("Windows, enlarged: 16 x6 / 24 x5 / 32 x4 / 48 x3",
                 "".join(img(d, s, {16: 6, 24: 5, 32: 4, 48: 3}[s]) for s, d in windows if s in (16, 24, 32, 48)))]
        half = "".join(f'<p style="font:13px sans-serif;padding:12px 0 6px">{t}</p><div>{r}</div>' for t, r in rows)
        sheet = "".join(f'<div style="background:{b};color:{f};padding:14px 20px 22px;width:660px;float:left">{half}</div>'
                        for b, f in (("#ffffff", "#222"), ("#20242c", "#ddd")))
        (HERE / "preview.png").write_bytes(shot(sheet, 1400, 1060))
        browser.close()


if __name__ == "__main__":
    main()
