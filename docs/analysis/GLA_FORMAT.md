# The `.gla` container (N.O.V.A. 2 HD data files)

Everything the engine reads at run time lives in 14 files named `*.gla` under
`gameloft/games/GloftN2HP/`. This note documents the container, as it was
reversed from the shipped data and confirmed against every file in the set
(`tools/check_data.py` parses the header of each one).

## Container

Big-endian. A 16-byte header, then a fixed-size record table, then an
obfuscated name blob, then the file data:

```
offset  size  content
0x00     4    h0            (per-file; not needed to read the archive)
0x04     4    data_start    absolute offset of the first entry's data
0x08     4    table_end     16 + 16 * count
0x0C     4    count         number of entries

0x10     16*count  records, in data order

table_end .. data_start      the name blob (see below)

data_start .. EOF            entry payloads, back to back, no padding
```

### A record

```
offset  size  content
+0x00    4    data offset (absolute, from the start of the .gla)
+0x04    4    size in bytes
+0x08    4    name offset (into the name blob)
+0x0C    4    flags: 0 = plain, 1 = obfuscated/encoded payload
```

The records are contiguous from the first one on: `record[i].offset +
record[i].size == record[i+1].offset`, and the last one ends exactly at the
end of the file. That is what makes the format checkable -- a truncated copy
breaks it, which is what `tools/check_data.py` tests.

Observed counts and sizes:

| file | entries | bytes |
|---|---|---|
| `strings.gla` | 305 | 632 616 |
| `menus.gla` | 34 | 11 442 674 |
| `levels.gla` | 56 | 11 764 484 |
| `particlesystems.gla` | 45 | 2 362 299 |
| `effects.gla` | 172 | 3 146 743 |
| `weapons.gla` | 292 | 16 548 927 |
| `actors.gla` | 398 | 38 866 066 |
| `sprites.gla` | 437 | 56 017 515 |
| `location_sandbox.gla` | 179 | 19 931 542 |
| `location_003_winter.gla` | 333 | 45 114 010 |
| `location_004_ship.gla` | 279 | 43 055 488 |
| `location_001_DesertPlanet.gla` | 590 | 89 499 273 |
| `location_005_SpaceCity.gla` | 613 | 87 093 279 |
| `location_002_Jungle.gla` | 1754 | 222 396 280 |

## The name blob

The names are not stored in the clear: each is terminated by a NUL and XORed
with a stream that repeats with a short period, so a naive `strings` run over
the blob finds the same short run over and over (in `strings.gla`, a 12-byte
prefix repeated for every one of the 305 entries, followed by the varying tail
and the NUL). The port does not need the names -- the engine opens its
archives and looks entries up itself -- so they are documented here as are,
not decoded.

## What is inside

Four payload shapes show up, all by their first bytes:

### 1. ZIP archives (`effects.gla`, and some entries of every `location_*.gla`)

A plain ZIP, `PK\x03\x04`. The contents say what they are: Gameloft's effects
authoring pipeline, not runtime art --

```
source.dae                       the Collada source (17 KB)
big_endian_not_quantized.bdae    the baked binary, four variants
big_endian_quantized.bdae
little_endian_not_quantized.bdae
little_endian_quantized.bdae
dependancies.txt
version.nfo
```

`.bdae` starts `BRES` and holds the effect's textures/vertex data. The engine
picks the variant that matches the device's endianness and whether it can take
quantized attributes -- both are little-endian and unquantized on the console,
which is the `little_endian_not_quantized` member.

### 2. Texture pages

```
u16 width       little-endian
u16 height      little-endian
u32 format      0x00018c92 or 0x00018c93
...             payload
```

The pair `0x8c92` / `0x8c93` differs in one bit and is the only thing that
changes between entries of the same size, which reads as a pixel-format code
(an RGB and an RGBA variant).

The payload size is a reliable check on the compression: for every entry
tested (32x32 up to 1024x1024) it is

```
width * height * 2 / 3 + 25        bytes, total, header included
```

i.e. **4 bits per pixel with a full mip chain** (`W*H/2 * 4/3`) plus 25 bytes
of header -- the arithmetic of a block-compressed format, PVRTC 4bpp or ATC,
both of which Gameloft's Adreno-era data sets used. Which of the two it is has
to be settled on hardware: it is the same question as the
`getTextureCompression()` answer the engine asks the Java side for, and the
port answers `"raw"` for now (see `source/port_config.h`,
`NOVA2_TEX_COMPRESSION`).

Texture pages appear at the sizes the engine's device profiles use:
`0x0001`=256, `0x0002`=512, `0x0004`=1024, `0x0080`=128, `0x0040`=64,
`0x0020`=32.

### 3. `.bsprite` sprites

`d1 a9 00 20` then two `u16` (equal), then a count. The engine's own sprite
descriptor: `.bsprite` and its `.tga` companion are the names it asks its
resource loader for (`interface.bsprite`, `hud3d.bsprite`,
`menu_font_big.bsprite`, `font_chinese_big.bsprite`, ...). This is the 2D UI
layer: text, fonts, HUD frames.

### 4. Obfuscated payloads (`levels.gla`, `particlesystems.gla`, `strings.gla`)

Flag 1 in the record, and the bytes look like noise. `strings.gla`'s payloads
contain the localised text (the engine has nine languages and asks for
`font_chinese_*`/`font_korean_*` sprites, so the Chinese and Korean text is in
there too), `levels.gla`'s the level scripts and `particlesystems.gla`'s the
particle definitions. The decode is in the engine, not in the data, and the
port never touches it: it hands the engine the same bytes the Android build
would have got.

## Reproducing this

`tools/check_data.py` parses the header and the record table of every archive
and reports the entry counts above; the analysis scripts that produced this
note are in `tools/` (`04_data_headers.py` .. `08_dump_entries.py`).
