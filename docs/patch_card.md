# Patch cards (v0.78)

A patch card is a patch as one PNG picture (SPEC 11.3): the spectrogram of its
sound, its name, channels and voices, the material it needs, and the patch data
twice, so the card works both as a file and as a picture posted on a social
site (which may strip PNG chunks or convert the picture to JPEG).

`og_card --patch P.json --out card.png` writes a card; `og_card --read card.png`
reads one (PNG, JPEG or BMP).

## Picture

1200 x 630 RGB. The spectrogram (SPEC 11.2: 128 rows, 50 Hz .. 10 kHz, 64
columns per second, 90 dB range) of one note, C4 for 3 s by default
(`--note`, `--seconds`, `--velocity`) or of a score (`--score`, text or MIDI).
Text is drawn with a 5 x 7 dot font (printable ASCII); other characters are
drawn as `?` (the data keeps the real name). The QR code is at the top right,
black on white with a 4-module quiet zone, at least 4 pixels per module for
the factory patches (versions 17 .. 21).

## 1. iTXt chunk

An `iTXt` chunk before `IEND`: keyword `ORIGENESIS`, compression flag 1
(zlib), empty language tag and translated keyword. The text is the card JSON:

```json
{"format": 1, "kind": "patch_card", "product": "ORIGENESIS", "version": "0.78",
 "patch": { ...the full patch JSON (patch_format.md)... },
 "resources": ["Samples/epiano_c3.wav", "..."]}
```

`format` is the card format; the patch carries its own patch `format`.

## 2. QR code

Byte mode, error correction M, version 25 at most (about 1 KB). Payload:

| bytes | content |
|---|---|
| 0..3 | `OGPC` |
| 4 | card format (1) |
| 5.. | zlib stream of the compact patch JSON |

The compact JSON lists only what differs from the defaults of that card
format: unchanged values are left out, unchanged array elements are `null`,
an envelope that differs is written whole, `{"=": ...}` replaces an object
whole. `format`, `name`, and the `enabled`, `mode` and `type` keys of channels
and slots are always written (they decide which defaults apply). A reader
expands it against the defaults snapshot of the card format (patch defaults,
mode and slot parameter defaults; `app/card_defaults.inc`,
`og_card --dump-defaults`) and reads the result as a normal patch.

A patch whose payload does not fit one QR code gets no QR code; the card shows
"NO QR CODE: SHARE THE FILE".

## Card formats and defaults

Changing an existing default changes how compact data is read, so it needs a
new card format with its own snapshot (old snapshots are never edited; the
test `card.defaults_snapshot` fails when a default changes).

Adding a mode or a parameter (v0.79) keeps the card format: its defaults are
appended to the current format's snapshot with
`og_card --update-defaults` (append only; it refuses when a stored value
differs from the code). The test fails while a default is missing from the
snapshot.

## Cards from a newer version

A card whose data this version cannot reproduce exactly (an unknown card
format, mode, slot type, parameter or key, or a value outside this version's
range) is refused with "This card needs a newer version of ORIGENESIS (made
with vX.Y): vA.B does not know <what>" instead of being read with defaults.

## Reading

1. The `ORIGENESIS` iTXt chunk (PNG only).
2. The QR code (any picture, through ZXing-C++).

Neither found: "not an ORIGENESIS patch card" (the picture can still be used by
Image Synth). A card format newer than the reader is refused.
