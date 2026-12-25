"""ダッシュボード用の日本語ビットマップフォント (jpfont.h) を生成する。

使う文字だけを BIZ UDPゴシック (Windows 標準搭載) から 1bit のビットマップにして
C のヘッダに書き出す。表示したい文字を増やしたら CHARS に足して再実行する。

    python tools/make_font.py
    python tools/make_font.py --preview preview.png   # 見た目の確認用画像も出す
"""

import argparse
import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

FONT_DIR = Path("C:/Windows/Fonts")
REGULAR = FONT_DIR / "BIZ-UDGothicR.ttc"
BOLD = FONT_DIR / "BIZ-UDGothicB.ttc"
PROPORTIONAL = 1  # .ttc の中の BIZ UDPゴシック

ASCII = "".join(chr(c) for c in range(0x20, 0x7F))

# 画面に出す日本語の文字。子供向けにひらがなだけで表示するので、ひらがな全部を収録する
# (漢字やカタカナを出したくなったら、その文字をここに足して再実行する)
HIRAGANA = "".join(chr(c) for c in range(0x3041, 0x3094))
CHARS = "°ー" + HIRAGANA

# (名前, フォントファイル, ピクセルサイズ, 収録する文字)
FONTS = [
    ("FONT_S", REGULAR, 20, ASCII + CHARS),
    ("FONT_M", BOLD, 32, ASCII + CHARS),
    ("FONT_L", BOLD, 72, "0123456789.-"),
]

OUT = Path(__file__).resolve().parent.parent / "weather_dashboard" / "jpfont.h"


def render(font, ch):
    """1 文字を (幅, 高さ, 1bit の PIL 画像) にする。"""
    ascent, descent = font.getmetrics()
    w = max(1, math.ceil(font.getlength(ch)))
    h = ascent + descent
    img = Image.new("L", (w, h), 0)
    ImageDraw.Draw(img).text((0, 0), ch, font=font, fill=255)
    return w, h, img.point(lambda v: 255 if v >= 112 else 0).convert("1")


def build(name, path, size, chars):
    font = ImageFont.truetype(str(path), size, index=PROPORTIONAL)
    glyphs = []
    blob = bytearray()
    height = 0
    for ch in sorted(set(chars)):
        w, height, img = render(font, ch)
        glyphs.append((ord(ch), w, len(blob), img))
        blob += img.tobytes()  # 行ごとにバイト境界へ詰めた MSB ファーストのビット列

    lines = [f"// {name}: {path.name} {size}px, {len(glyphs)} 文字"]
    lines.append(f"static const uint8_t {name}_BITMAP[] PROGMEM = {{")
    for i in range(0, len(blob), 16):
        lines.append("  " + ",".join(f"0x{b:02X}" for b in blob[i:i + 16]) + ",")
    lines.append("};")
    lines.append(f"static const JpGlyph {name}_GLYPHS[] PROGMEM = {{")
    for code, w, offset, _ in glyphs:
        lines.append(f"  {{0x{code:04X}, {w}, {offset}}},")
    lines.append("};")
    lines.append(
        f"static const JpFont {name} = {{{height}, {len(glyphs)}, {name}_GLYPHS, {name}_BITMAP}};"
    )
    return "\n".join(lines), {chr(g[0]): g for g in glyphs}, height


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--preview", help="確認用の PNG の出力先")
    args = parser.parse_args()

    parts = [
        "// tools/make_font.py が生成したファイル。直接編集しない",
        "#pragma once",
        "#include <Arduino.h>",
        "",
        "struct JpGlyph { uint16_t code; uint8_t width; uint32_t offset; };",
        "struct JpFont { uint8_t height; uint16_t count; const JpGlyph* glyphs; const uint8_t* bitmap; };",
        "",
    ]
    tables = []
    for name, path, size, chars in FONTS:
        text, table, height = build(name, path, size, chars)
        parts += [text, ""]
        tables.append((name, table, height))
    OUT.write_text("\n".join(parts), encoding="utf-8")
    print(f"wrote {OUT} ({OUT.stat().st_size // 1024} KB)")

    if args.preview:
        samples = ["12がつ25にち(きん) 14:30 さいこう 9ど さいてい 5ど あめのかくりつ 10%",
                   "はれ くもり あめ ゆき のち ときどき いちじ 15じ Wi-Fiに つながりません",
                   "-0123456789.5"]
        canvas = Image.new("1", (1100, 400), 1)
        y = 4
        for name, table, height in tables:
            for sample in samples:
                x = 4
                for ch in sample:
                    if ch not in table:
                        continue
                    _, w, _, img = table[ch]
                    canvas.paste(0, (x, y), img)
                    x += w
                y += height + 4
        canvas.save(args.preview)
        print(f"wrote {args.preview}")


if __name__ == "__main__":
    main()
