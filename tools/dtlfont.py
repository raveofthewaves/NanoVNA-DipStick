#!/usr/bin/env python3
"""DipStick Lite fonts: a subset of the H4's fonts (vna_modules/dt_fonts.c).

Lite only uses the small (bold), big and huge fonts, and not every character of them.
This reads the bitmaps tools/dtfont.py made for the H4, keeps:
  smallb every printable ASCII character (USB "msg" can show any text)
  big    the characters Lite's text uses (found in its source strings)
  huge   as it is (digits, '.', '-', H, I)
plus any of the extra glyphs (Ohm, middle dot, minus, degree, en dash) Lite's
text uses, and writes vna_modules/dtl_fonts.c / dtl_fonts.h with 7-byte
character entries (the H4's are padded to 8). The bitmaps are copied
unchanged, so the text looks exactly the same.

    python3 tools/dtlfont.py          # from the repository root

Fails if a character Lite's text uses isn't in a font it is drawn with.
"""
import re
import sys

SRC = 'vna_modules/dt_fonts.c'
OUT_C, OUT_H = 'vna_modules/dtl_fonts.c', 'vna_modules/dtl_fonts.h'
# Lite's text: the screens, and the band names they show
TEXT_SOURCES = ['vna_modules/dtl_ui.c', 'vna_modules/dt_analyzer.c']
# What printf'd numbers and units can add
NUMBERS = set('0123456789.-+% ')
FONTS = ['dt_font_smallb', 'dt_font_big', 'dt_font_huge']
# Fonts stored with 4 shades a pixel (2 bits) instead of 16: half the bytes.
# The huge digits stay 16-shade run-length (their runs are long).
TWO_BIT = {'dt_font_smallb', 'dt_font_big'}
FMT_4BIT, FMT_RLE, FMT_2BIT = 0, 1, 2    # dt_font_t.fmt (dtl_fonts.h)


def shade4(v):
    """16-shade value to 4 shades, rounded: 0-2 -> 0, 3-7 -> 1, 8-12 -> 2, 13-15 -> 3."""
    return (v * 3 + 7) // 15


def to_2bit(data, w, h):
    """4-bit packed glyph (2 pixels a byte, high first) to 2-bit (4 a byte, high first)."""
    px = [(data[i >> 1] >> 4) if not i & 1 else (data[i >> 1] & 15) for i in range(w * h)]
    out = bytearray((w * h + 3) // 4)
    for i, v in enumerate(px):
        out[i >> 2] |= shade4(v) << (6 - 2 * (i & 3))
    return bytes(out)


def read_fonts(text):
    fonts = {}
    for name in FONTS:
        g = re.search(r'static const dt_glyph_t %s_g\[\] = \{(.*?)\};' % name, text, re.S).group(1)
        glyphs = [tuple(int(x) for x in m) for m in re.findall(
            r'\{\s*(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*(-?\d+)\}', g)]
        b = re.search(r'static const uint8_t %s_b\[\d+\] = \{(.*?)\};' % name, text, re.S).group(1)
        bits = bytes(int(x, 16) for x in re.findall(r'0x([0-9a-f]{2})', b))
        m = re.search(r'const dt_font_t %s = \{%s_g, %s_b, 0x(\w+), 0x(\w+), (\d+), (\d+), (\d)\};' % (name, name, name), text)
        first, last, height, ascent, rle = int(m.group(1), 16), int(m.group(2), 16), int(m.group(3)), int(m.group(4)), int(m.group(5))
        assert len(glyphs) == last - first + 1, name
        fonts[name] = dict(glyphs=glyphs, bits=bits, first=first, last=last, height=height, ascent=ascent, rle=rle)
    return fonts


def glyph_bytes(font, i):
    """The bitmap bytes of glyph i (raw: (w*h+1)//2 bytes; RLE: runs until w*h pixels)."""
    off, w, h = font['glyphs'][i][:3]
    if not w:
        return b''
    if not font['rle']:
        return font['bits'][off:off + (w * h + 1) // 2]
    n, j = 0, off
    while n < w * h:
        n += (font['bits'][j] & 15) + 1
        j += 1
    return font['bits'][off:j]


def used_chars():
    chars = set(NUMBERS)
    for path in TEXT_SOURCES:
        s = open(path).read()
        s = re.sub(r'//[^\n]*', '', s)
        for lit in re.findall(r'"((?:[^"\\]|\\.)*)"', s):
            lit = re.sub(r'\\x([0-9a-fA-F]{2})', lambda m: chr(int(m.group(1), 16)), lit)
            lit = lit.replace('\\n', '\n').replace('\\"', '"').replace('\\\\', '\\')
            chars |= set(c for c in lit if c != '\n')
    return chars


def subset(font, keep, two_bit=False):
    """Copy of font with only the characters in keep, range trimmed to them."""
    codes = [font['first'] + i for i, g in enumerate(font['glyphs']) if chr(font['first'] + i) in keep and (g[1] or g[5])]
    first, last = min(codes), max(codes)
    glyphs, bits = [], bytearray()
    for code in range(first, last + 1):
        i = code - font['first']
        g = font['glyphs'][i]
        if chr(code) not in keep:
            glyphs.append((0, 0, 0, 0, 0, 0))
            continue
        data = glyph_bytes(font, i)
        if two_bit and g[1]:
            data = to_2bit(data, g[1], g[2])
        glyphs.append((len(bits) if g[1] else 0,) + g[1:])
        bits += data
    fmt = FMT_2BIT if two_bit else FMT_RLE if font['rle'] else FMT_4BIT
    return dict(font, glyphs=glyphs, bits=bytes(bits), first=first, last=last, fmt=fmt)


def main():
    fonts = read_fonts(open(SRC).read())
    used = used_chars()
    extras = set(chr(c) for c in range(0x7f, 0x85)) & used
    ascii_ = set(chr(c) for c in range(0x20, 0x7f))
    keep = {'dt_font_smallb': ascii_ | extras, 'dt_font_big': (used & ascii_) | extras,
            'dt_font_huge': set(chr(c) for c in range(0x20, 0x80))}
    out = {n: subset(fonts[n], keep[n], n in TWO_BIT) for n in FONTS}
    # The 2-bit packing round-trips: unpacking gives each pixel's 4-shade value
    for n in TWO_BIT:
        f, src = out[n], fonts[n]
        for i, g in enumerate(f['glyphs']):
            if not g[1]:
                continue
            code = f['first'] + i
            sd = glyph_bytes(src, code - src['first'])
            for p in range(g[1] * g[2]):
                v4 = (sd[p >> 1] >> 4) if not p & 1 else (sd[p >> 1] & 15)
                v2 = (f['bits'][g[0] + (p >> 2)] >> (6 - 2 * (p & 3))) & 3
                assert v2 == shade4(v4), (n, chr(code), p)

    # Every character Lite's text uses must be in the small and big fonts
    fails = 0
    for n in ('dt_font_smallb', 'dt_font_big'):
        f = out[n]
        for c in sorted(used):
            i = ord(c) - f['first']
            if not (0 <= i < len(f['glyphs'])) or not (f['glyphs'][i][1] or f['glyphs'][i][5]):
                print(f'{n}: missing {c!r} (0x{ord(c):02x})', file=sys.stderr)
                fails += 1
    if fails:
        sys.exit(1)

    h = ['// Generated by tools/dtlfont.py from vna_modules/dt_fonts.c, do not edit.',
         '// DipStick Lite\'s fonts: the H4\'s small bold, big and huge, only the characters',
         '// Lite uses. Licence notes: see dt_fonts.h.',
         '#pragma once', '#include <stdint.h>', '',
         '// 7 bytes a character (packed: the H4\'s dt_glyph_t is padded to 8)',
         'typedef struct __attribute__((packed)) { uint16_t off; uint8_t w, h; int8_t xo, yo; uint8_t adv; } dt_glyph_t;',
         '// Bitmap formats: 16 shades, 2 pixels a byte; 16-shade runs (shade << 4 | length - 1);',
         '// 4 shades, 4 pixels a byte. Pixels row by row, high bits first; each character byte-aligned.',
         'enum { DT_FONT_4BIT, DT_FONT_RLE, DT_FONT_2BIT };',
         'typedef struct { const dt_glyph_t *g; const uint8_t *bits; uint8_t first, last, height, ascent, fmt; } dt_font_t;', '']
    c = ['// Generated by tools/dtlfont.py from vna_modules/dt_fonts.c, do not edit.',
         '#include "dtl_fonts.h"', '']
    total = 0
    for n in FONTS:
        f = out[n]
        h.append(f'extern const dt_font_t {n};')
        c.append(f'static const dt_glyph_t {n}_g[] = {{')
        for i, (off, w, hh, xo, yo, adv) in enumerate(f['glyphs']):
            code = f['first'] + i
            label = chr(code) if 0x20 < code < 0x7F and chr(code) != '\\' else hex(code)
            c.append(f'  {{{off:5d},{w:3d},{hh:3d},{xo:3d},{yo:3d},{adv:3d}}}, // {label}')
        c.append('};')
        c.append(f'static const uint8_t {n}_b[{len(f["bits"])}] = {{')
        for i in range(0, len(f['bits']), 24):
            c.append('  ' + ','.join(f'0x{b:02x}' for b in f['bits'][i:i + 24]) + ',')
        c.append('};')
        c.append(f'const dt_font_t {n} = {{{n}_g, {n}_b, 0x{f["first"]:02x}, 0x{f["last"]:02x}, {f["height"]}, {f["ascent"]}, {("DT_FONT_4BIT", "DT_FONT_RLE", "DT_FONT_2BIT")[f["fmt"]]}}};')
        c.append('')
        size = len(f['bits']) + 7 * len(f['glyphs'])
        was = len(fonts[n]['bits']) + 8 * len(fonts[n]['glyphs'])
        total += size
        print(f'{n:14s} {len(f["glyphs"]):3d} characters  {size:5d} bytes (H4 font {was})', file=sys.stderr)
    print(f'total {total} bytes', file=sys.stderr)
    open(OUT_C, 'w').write('\n'.join(c) + '\n')
    open(OUT_H, 'w').write('\n'.join(h) + '\n')


if __name__ == '__main__':
    main()
