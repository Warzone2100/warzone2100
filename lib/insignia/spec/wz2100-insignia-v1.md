# wz2100-insignia-v1

This version is frozen. Changing anything here would change players' marks, so any change is a new mark version.

An identity mark is a small badge drawn from a player's ID. Two implementations exist: the
game's C++ code and the JavaScript reference library in `../js/`. Both load the same data file,
`../data/insignia-v1.json` (called "the data" below), and must produce the same output, features, fingerprint and
SVG text, byte for byte, for every input. `../test/vectors-v1.json` holds the test vectors.

Everything here is normative unless marked as a note.

## 1. Inputs

- `id`: 33 bytes, the player's ID (as `Identity::id()` gives it: SHA-256 of the identity's public keys, then a
  format byte). The mark treats it as opaque bytes.

## 2. Derivation

The mark input is `id`.

```
output = Argon2id(password = mark input,
                  salt     = "wz2100-mark-v001" (16 bytes, ASCII, no terminator),
                  version  = 0x13, memory = 98304 KiB (96 MiB), passes = 3, lanes = 1,
                  no secret, no associated data, tag length = 32 bytes)
```

This is libsodium's `crypto_pwhash(out, 32, input, len, salt, 3, 96 * 1024 * 1024, crypto_pwhash_ALG_ARGON2ID13)`.
The parameters are in the data under `argon2id`.

## 3. Fingerprint

Take the first 6 bytes of the output. Write each byte as two letters, the high 4 bits first, each 4-bit value
indexing the alphabet `BCDFGJLMPQRVWXYZ` (data: `fingerprint.alphabet`). Split the 12 letters into groups of 4, 4
and 4, joined by single spaces: `JVLW BBYM DJXQ`.

The game draws the fingerprint in DejaVu Sans Mono.

## 4. Streams

Each feature reads from its own stream of bits, named by a layer name (an ASCII string).
For layer `name`, block `i` (from 0) is

```
SHA-256(output || "wz2100-insignia-v1:" || name || i as 4 bytes, big-endian)
```

and the stream is blocks 0, 1, 2, ... concatenated, read from the most significant bit of each byte.
`"wz2100-insignia-v1:"` is the data's `streamTag`.

`pick(n)` on a stream returns a whole number from 0 to n - 1:

- n = 1: returns 0 and reads nothing.
- Otherwise: let k be the smallest whole number with 2^k >= n. Read k bits as a number, most significant first.
  If it is below n, return it. Otherwise read k more bits and try again.

Every pick is exactly even. Successive picks on one stream carry on where the last one stopped.

## 5. Features

Write `P` for the data's `palette` (12 colors, indexed from 0), `C[i][j]` for `contrast[i][j]` (WCAG contrast
ratio between colors i and j, times 1000, rounded down) and `R` for `rules`. "Crimson" and "Star" below are found by
name in `palette` and `charges`.

**Color schemes.** The list of schemes is built in this order:

```
for t1 in 0..11:
  for t2 in 0..11, ascending, where t2 != t1 and C[t2][t1] >= R.secondColor.minContrastField (1600):
    for t3 in 0..11, ascending, where t3 != t1, t3 != t2,
                                       C[t3][t1] >= R.chargeColor.minContrastField (1700) and
                                       C[t3][t2] >= R.chargeColor.minContrastSecond (1250):
      append (t1, t2, t3)
```

v1's data gives 468 schemes, 382 of them without Crimson.

**Reading.** Each line reads from the stream named in quotes. Lists are in ascending color index.

1. `shape = pick(6)` from "shape", an index into `shapes`.
2. `division = pick(8)` from "division", an index into `divisions`.
3. `charge = pick(18)` from "charge", an index into `charges`.
4. `(fieldColor, secondColor, chargeColor) = schemes[pick(468)]` from "colors".
   If `charge` is Star, pick again from "colors" while the scheme contains Crimson.
5. While the features match a rule in `R.blocked`, `charge = pick(18)` again from "charge":
   - a Star with Crimson as the field, second or charge color
   - a Ring on the Quarterly or Per saltire division
6. `count = pick(4)` from "count", an index into `arrangements` (one to four charges).
7. Eight times, `notches[i] = pick(2)` from "notches", for i = 0 to 7 in turn.
8. `band = pick(9)` from "band". 0 means no band, otherwise `bands[band - 1]`.
9. If there is a band: `bandColor = list[pick(len)]` from "band color", where `list` is every color other than the
   field, second and charge colors with `C[i][fieldColor] >= R.bandColor.minContrastField` (1500), and not Crimson
   when `charge` is Star. Without a band, `bandColor` is -1.
10. `chiefColor = list[pick(len)]` from "chief color", where `list` is every color other than the field color with
    `C[i][fieldColor] >= R.chiefColor.minContrastField` (1500).
11. `chiefCharge = pick(18)` from "chief charge", an index into `charges`.
    If `chiefCharge` is Star and `chiefColor` is Crimson, pick again from "chief charge" until it isn't Star.

No list above is ever empty with v1's data. An implementation should treat an empty list as invalid data.

Note: a band never takes the charge's color, because a band and a charge of one color fuse into a new shape.

## 6. Drawing

The mark is this SVG text, with no line breaks or other white space between elements. `ID` is a plain XML name
chosen by the caller (default `wzi`), and `S` is the size in pixels (default 64); the test vectors use both defaults.
Every other value comes from the features and the data, copied as text. Write `D` for `drawing`, `SH` for
`shapes[shape].path`, `c1`, `c2`, `c3` for the `hex` of the field, second and charge colors.

```
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64" width="S" height="S">
<defs><clipPath id="ID"><path d="SH"/></clipPath>
<linearGradient id="IDg" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff" stop-opacity=".16"/>
<stop offset=".5" stop-color="#fff" stop-opacity="0"/><stop offset="1" stop-color="#000" stop-opacity=".22"/></linearGradient></defs>
for each notch i, in order (n = notches[i] in the data):
  <line x1="n.x1" y1="n.y1" x2="n.x2" y2="n.y2" stroke="ON ? D.notchOn : D.notchOff" stroke-width="ON ? D.notchOnWidth : D.notchOffWidth"/>
<g transform="D.outer"><path d="SH" fill="D.bezel"/>
<g transform="D.inner"><path d="SH" fill="c1" stroke="D.outline" stroke-width="1.4"/>
if divisions[division].path is not empty:
  <path d="divisions[division].path" fill="c2" clip-path="url(#ID)" stroke="D.outline" stroke-width="1.6" stroke-linejoin="miter"/>
if band > 0:
  <path d="bands[band - 1].path" fill="palette[bandColor].hex" stroke="D.outline" stroke-width="1.6" clip-path="url(#ID)"/>
<path d="D.chief" fill="palette[chiefColor].hex" stroke="D.outline" stroke-width="1.6" stroke-linejoin="miter" clip-path="url(#ID)"/>
<path d="charges[chiefCharge].path" transform="D.chiefCharge" fill="palette[chiefColor].ink"/>
<path d="SH" fill="url(#IDg)"/>
for each a in arrangements[count].charges, in order (CH = charges[charge].path):
  <path d="CH" transform="a.shadow" fill="#000" fill-opacity=".45"/>
  <path d="CH" transform="a.transform" fill="c3" stroke="D.outline" stroke-width="a.strokeWidth" stroke-linejoin="round" paint-order="stroke"/>
</g><path d="SH" fill="none" stroke="#fff" stroke-opacity=".5" stroke-width="1.1"/></g></svg>
```

The line breaks above are for reading only. `ON` is `notches[i] == 1`.

Note: the drawing uses only what ThorVG's SVG loader supports (clip paths, a linear gradient, `paint-order`,
`fill-opacity` and `stroke-opacity`). The game rasterizes this text with ThorVG at the size it shows the mark.
The Classic skin draws the same SVG.

## 7. Test vectors

`../test/vectors-v1.json` has two lists:

- `marks`: 100 IDs (32 zero bytes, 32 0xff bytes, the Argon2id benchmark's key 0, and SHA-256 of
  `"wz2100-insignia-v1 test id " + i`, each followed by the format byte 0x01). Each entry gives the mark input, the
  Argon2id output, the fingerprint, the features and the SVG text.
- `features`: 308 Argon2id outputs (SHA-256 of `"wz2100-insignia-v1 feature test " + i`), chosen so that every rule
  fires and every feature value appears. Each gives the features and SHA-256 of the SVG text.

`node ../test/check-vectors.js` checks the JavaScript library, and the game's `insignia_test` checks the C++ code
(including Argon2id through libsodium).

## 8. Versioning

The salt, the stream tag and the data's `version` all name this version. Any change to the derivation, the reading
or the data is a new mark version, with its own salt and tag. Saved marks are keyed by mark version, so old ones are
derived again.
