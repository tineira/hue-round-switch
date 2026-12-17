#!/usr/bin/env python3
"""Generate font_figtree.h: Figtree glyph atlases with 4-bit alpha for the Round's text.

Usage (from the repo root):

    python scripts/gen-font.py <dir with Figtree-SemiBold.ttf and Figtree-Medium.ttf> \
        [--commit <figtree source commit>]
    python scripts/gen-font.py --header-only

--header-only rewrites only the comment at the top of the existing font_figtree.h (from the
font versions, commit and Pillow/FreeType versions it already names), leaving the atlases as
they are: for a change to the comment's wording, without the TTFs.

The TTFs are not committed. Get them from https://github.com/erikdkennedy/figtree (fonts/ttf);
--commit names the commit they came from (default: SOURCE_COMMIT.txt in the font folder).

Which atlases to build comes from text_style.h: every atlas name it references, such as
kFigtreeSemiBold30 or kFigtreeSemiBold40Digits, is generated. <Weight> is SemiBold or Medium,
<px> the em size in pixels; "Digits" limits the atlas to 0-9 and %. Without it the atlas holds
printable ASCII plus the circle set (kCircleSet in json_util.h, as CP437 bytes).

Rendering: Pillow's FreeType, basic layout, hinted, one glyph at a time on the baseline,
alpha quantized to 4 bits. Advances are FreeType's, rounded to whole pixels. No kerning:
Figtree keeps its kerning in GPOS, which only a shaping engine applies.

The output depends only on the inputs: the same TTFs, text_style.h and json_util.h give a
byte-identical header (with the same Pillow and FreeType versions, which the header names).
"""
import argparse
import os
import re
import struct
import sys
import textwrap

try:  # not needed for --header-only
    import PIL
    from PIL import Image, ImageDraw, ImageFont, features
except ImportError:
    PIL = None

WEIGHTS = ("SemiBold", "Medium")
ATLAS_RE = re.compile(r"\bkFigtree(SemiBold|Medium)(\d+)(Digits)?\b")
CIRCLE_RE = re.compile(r"\{\s*0x([0-9A-Fa-f]{2})\s*,\s*0x([0-9A-Fa-f]{2})\s*\}")


def font_version(path):
    """Version string (name ID 5, e.g. 'Version 2.000') from the TTF's name table."""
    with open(path, "rb") as f:
        data = f.read()
    num_tables = struct.unpack(">H", data[4:6])[0]
    for i in range(num_tables):
        tag, _, off, _ = struct.unpack(">4sIII", data[12 + 16 * i:28 + 16 * i])
        if tag != b"name":
            continue
        _, count, str_off = struct.unpack(">HHH", data[off:off + 6])
        for j in range(count):
            pid, eid, _, nid, length, soff = struct.unpack(">HHHHHH", data[off + 6 + 12 * j:off + 18 + 12 * j])
            if nid != 5:
                continue
            raw = data[off + str_off + soff:off + str_off + soff + length]
            text = raw.decode("utf-16-be" if pid in (0, 3) else "latin-1")
            return text.split(";")[0].strip()  # "Version 2.001; ttfautohint (...)" -> "Version 2.001"
    return "unknown"


def circle_set(root):
    """(CP437 byte, Unicode char) pairs of the circle set, read from json_util.h."""
    with open(os.path.join(root, "json_util.h"), encoding="utf-8") as f:
        src = f.read()
    start = src.index("kCircleSet[] = {")
    end = src.index("};", start)
    pairs = [(int(b, 16), chr(int(a, 16))) for a, b in CIRCLE_RE.findall(src[start:end])]
    if len(pairs) < 10:
        sys.exit("gen-font: could not read kCircleSet from json_util.h")
    return pairs


def wanted_atlases(root):
    with open(os.path.join(root, "text_style.h"), encoding="utf-8") as f:
        src = f.read()
    found = sorted({(w, int(px), bool(d)) for w, px, d in ATLAS_RE.findall(src)},
                   key=lambda a: (WEIGHTS.index(a[0]), -a[1], a[2]))
    if not found:
        sys.exit("gen-font: text_style.h references no kFigtree<Weight><px> atlas")
    return found


def atlas_name(weight, px, digits):
    return f"kFigtree{weight}{px}{'Digits' if digits else ''}"


def render_glyph(font, ch, px):
    """(w, h, dx, dy, adv, nibbles) for one character; dy is the top row from the baseline."""
    adv = int(round(font.getlength(ch)))
    pad = px * 2
    im = Image.new("L", (px * 5, px * 5), 0)
    ImageDraw.Draw(im).text((pad, pad), ch, font=font, fill=255, anchor="ls")
    box = im.getbbox()
    if not box:
        return 0, 0, 0, 0, adv, []
    x0, y0, x1, y1 = box
    crop = im.crop(box)
    w, h = x1 - x0, y1 - y0
    vals = [(v * 15 + 127) // 255 for v in crop.tobytes()]
    # Rows that quantized to nothing at the edges are trimmed again.
    while h and not any(vals[(h - 1) * w:h * w]):
        vals = vals[:(h - 1) * w]
        h -= 1
    while h and not any(vals[:w]):
        vals = vals[w:]
        h -= 1
        y0 += 1
    if not h:
        return 0, 0, 0, 0, adv, []
    cols = [any(vals[r * w + c] for r in range(h)) for c in range(w)]
    c0 = cols.index(True)
    c1 = w - cols[::-1].index(True)
    if (c0, c1) != (0, w):
        vals = [vals[r * w + c] for r in range(h) for c in range(c0, c1)]
        x0 += c0
        w = c1 - c0
    return w, h, x0 - pad, y0 - pad, adv, vals


def build_atlas(ttf, weight, px, digits, circle):
    font = ImageFont.truetype(ttf, px, layout_engine=ImageFont.Layout.BASIC)
    if digits:
        chars = [(ord(c), c) for c in "%0123456789"]
    else:
        chars = [(b, chr(b)) for b in range(0x20, 0x7F)] + sorted(circle)
    glyphs, bits = [], bytearray()
    cmap = [0xFF] * 224
    for code, ch in chars:
        w, h, dx, dy, adv, vals = render_glyph(font, ch, px)
        if not (0 <= adv <= 255 and -128 <= dx <= 127 and -128 <= dy <= 127 and w <= 255 and h <= 255):
            sys.exit(f"gen-font: {ch!r} at {px} px does not fit the glyph record")
        cmap[code - 0x20] = len(glyphs)
        glyphs.append((len(bits), w, h, dx, dy, adv, ch))
        if len(vals) % 2:
            vals = vals + [0]
        bits.extend((vals[i] << 4) | vals[i + 1] for i in range(0, len(vals), 2))
    inked = [g for g in glyphs if g[1] and g[2]]
    ref = "0" if digits else "H"
    cap = -next(g for g in glyphs if g[6] == ref)[4]
    above = max(-g[4] for g in inked)
    below = max(0, max(g[4] + g[2] for g in inked))
    avg_set = "0123456789" if digits else "abcdefghijklmnopqrstuvwxyz"
    avg = int(round(sum(g[5] for g in glyphs if g[6] in avg_set) / len(avg_set)))
    return {"glyphs": glyphs, "bits": bytes(bits), "map": cmap, "px": px, "cap": cap,
            "above": above, "below": below, "avg": avg}


def c_char(ch):
    if ch == "\\":
        return "backslash"
    if ch == " ":
        return "space"
    return ch if ord(ch) < 0x80 else f"U+{ord(ch):04X} {ch}"


def emit(out, name, a, weight):
    out.append(f"// {name}: Figtree {weight} {a['px']} px, {len(a['glyphs'])} glyphs, "
               f"{len(a['bits'])} B bitmaps + {len(a['glyphs']) * 12} B records + 224 B map.")
    out.append(f"inline constexpr uint8_t {name}Bits[] = {{")
    data = a["bits"] or b"\0"
    for i in range(0, len(data), 24):
        out.append("    " + ", ".join(f"0x{b:02X}" for b in data[i:i + 24]) + ",")
    out.append("};")
    out.append(f"inline constexpr DispGlyph {name}Glyphs[] = {{")
    for off, w, h, dx, dy, adv, ch in a["glyphs"]:
        out.append(f"    {{{off}, {w}, {h}, {dx}, {dy}, {adv}}},  // {c_char(ch)}")
    out.append("};")
    out.append(f"inline constexpr uint8_t {name}Map[224] = {{")
    for i in range(0, 224, 16):
        out.append("    " + ", ".join(f"0x{v:02X}" for v in a["map"][i:i + 16]) + ",")
    out.append("};")
    out.append(f"inline constexpr DispFont {name} = {{{name}Bits, {name}Glyphs, {name}Map, {a['px']}, "
               f"{a['cap']}, {a['above']}, {a['below']}, {a['avg']}}};")
    out.append("")


HEADER_WIDTH = 100  # the repo's line length


def comment(text):
    """One paragraph as // lines of at most HEADER_WIDTH characters, broken at spaces only."""
    return textwrap.wrap(text, width=HEADER_WIDTH - 3, break_long_words=False, break_on_hyphens=False,
                         initial_indent="// ", subsequent_indent="// ")


def header_lines(versions, commit, pillow, freetype):
    """The comment at the top of font_figtree.h, from #pragma once to the blank line after it."""
    out = ["#pragma once", "", "// Generated by scripts/gen-font.py. Do not edit by hand.", "//"]
    out += comment("Font: Figtree (SemiBold, Medium), "
                   + ", ".join(f"{w} {versions[w]}" for w in WEIGHTS) + ".")
    out.append("// Source: https://github.com/erikdkennedy/figtree (fonts/ttf).")
    out.append(f"// Commit: {commit}.")
    out += comment("License: OFL-1.1 (SIL Open Font License 1.1). Copyright 2022 The Figtree Project "
                   "Authors. These bitmaps are rendered from the font, so they are covered by the same "
                   "license; its text is in licenses/Figtree-OFL.txt.")
    out += comment(f"Rendered with Pillow {pillow} and FreeType {freetype}. Another version may round "
                   "a few pixels differently, which shows up as a diff here.")
    out.append("//")
    out.append("// Regenerate (TTFs from the source above, not committed):")
    # The command stays on one line so it can be copied.
    out.append("//   python scripts/gen-font.py <folder with Figtree-SemiBold.ttf, Figtree-Medium.ttf> \\")
    out.append(f"//       --commit {commit}")
    out += comment("Atlases built: the kFigtree* names text_style.h references. Format: font.h. On the "
                   "ESP32, const data at namespace scope stays in flash (no PROGMEM needed).")
    out.append("")
    return out


def header_only(root):
    """Rewrites the header comment of the existing font_figtree.h; the atlases stay byte for byte."""
    path = os.path.join(root, "font_figtree.h")
    with open(path, encoding="utf-8", newline="") as f:
        text = f.read().replace("\r\n", "\n")
    lines = text.split("\n")
    start = next(i for i, l in enumerate(lines) if l.startswith("// k") or l.startswith("inline constexpr"))
    head = "\n".join(lines[:start])
    m = re.search(r"SemiBold (Version [^,]+), Medium (Version [^.]+(?:\.\d+)*)\.", head)
    c = re.search(r"[Cc]ommit:? ([0-9a-f]{40})", head)
    r = re.search(r"Pillow (\d+(?:\.\d+)*),? (?:and )?FreeType (\d+(?:\.\d+)*)", head)
    if not (m and c and r):
        sys.exit("gen-font: could not read the versions from the current header")
    versions = {"SemiBold": m.group(1), "Medium": m.group(2)}
    new = header_lines(versions, c.group(1), r.group(1), r.group(2))
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(new + lines[start:]))
    print(f"rewrote the header of {os.path.relpath(path, root)}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("fontdir", nargs="?", help="folder with Figtree-SemiBold.ttf and Figtree-Medium.ttf")
    ap.add_argument("--header-only", action="store_true",
                    help="rewrite only the header comment of the existing font_figtree.h")
    ap.add_argument("--commit", help="figtree repository commit the TTFs came from")
    ap.add_argument("--root", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."),
                    help="repo root (default: this script's parent folder)")
    args = ap.parse_args()
    root = os.path.normpath(args.root)
    if args.header_only:
        header_only(root)
        return
    if not args.fontdir:
        ap.error("the font folder is needed (or --header-only)")
    if PIL is None:
        sys.exit("gen-font: Pillow is needed (pip install pillow)")

    commit = args.commit
    if not commit:
        try:
            with open(os.path.join(args.fontdir, "SOURCE_COMMIT.txt"), encoding="utf-8") as f:
                commit = f.read().strip()
        except OSError:
            sys.exit("gen-font: pass --commit (no SOURCE_COMMIT.txt in the font folder)")
    ttfs = {w: os.path.join(args.fontdir, f"Figtree-{w}.ttf") for w in WEIGHTS}
    versions = {w: font_version(p) for w, p in ttfs.items()}
    circle = circle_set(root)

    out = header_lines(versions, commit, PIL.__version__, features.version("freetype2"))
    total = 0
    for weight, px, digits in wanted_atlases(root):
        name = atlas_name(weight, px, digits)
        a = build_atlas(ttfs[weight], weight, px, digits, circle)
        total += len(a["bits"]) + len(a["glyphs"]) * 12 + 224
        emit(out, name, a, weight)
    out.append(f"// Total: {total} B.")
    path = os.path.join(root, "font_figtree.h")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out) + "\n")
    print(f"wrote {os.path.relpath(path, root)}: {total} B of atlas data")


if __name__ == "__main__":
    main()
