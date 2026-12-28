#!/usr/bin/env python3
"""Bake the README artwork (hero lockup + "only Omarchy can do this" badge).

    python3 docs/images/generate.py docs/logo/logo-N-name.svg

Hero: the icon at 48 px + the lowercase wordmark in a pixel-block face
(same idea as flea's lockup), light and dark variants for <picture>.
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
NAME = "omart"

# 5x7 pixel glyphs for the lowercase wordmark (one string per row).
GLYPHS = {
    "o": ["01110", "10001", "10001", "10001", "10001", "10001", "01110"],
    "m": ["00000", "00000", "11011", "10101", "10101", "10101", "10101"],
    "a": ["00000", "00000", "01110", "00001", "01111", "10001", "01111"],
    "r": ["00000", "00000", "11010", "10101", "10000", "10000", "10000"],
    "t": ["00100", "00100", "11111", "00100", "00100", "00100", "00010"],
}

OMARCHY_PATH = ("m1200 1200h-480v-80h400v-1040h-479.996v160h-400v720h720v-720h-80v-80h159.996v880h-400v160"
                "h-640v-1200h1200zm-1120-80h480v-80h-400l.004-400h-80.004zm0-560h80.004v-400h400v-80h-480.004z")


def icon_inner(icon: Path) -> str:
    text = icon.read_text()
    inner = re.sub(r"^\s*<svg[^>]*>", "", text.strip(), flags=re.S)
    inner = re.sub(r"</svg>\s*$", "", inner, flags=re.S)
    inner = re.sub(r"<title>.*?</title>", "", inner, flags=re.S)
    return inner.strip()


def wordmark(x0: float, y0: float, scale: float, fill: str) -> str:
    parts = []
    x = x0
    for ch in NAME:
        rows = GLYPHS[ch]
        for ry, row in enumerate(rows):
            for rx, bit in enumerate(row):
                if bit == "1":
                    parts.append(f'<rect x="{x + rx * scale:.2f}" y="{y0 + ry * scale:.2f}" '
                                 f'width="{scale:.2f}" height="{scale:.2f}"/>')
        x += (len(rows[0]) + 1) * scale
    return f'<g fill="{fill}" shape-rendering="crispEdges">' + "".join(parts) + "</g>"


def hero(icon: Path, fill: str, out: Path) -> None:
    inner = icon_inner(icon)
    # icon is 128x128 -> 48x48; wordmark 7 rows * 4.5 = 31.5 px, baseline roughly centred.
    scale = 4.5
    width = 48 + 14 + (5 + 1) * scale * len(NAME) - scale
    svg = (f'<svg xmlns="http://www.w3.org/2000/svg" width="{width:.0f}" height="48" viewBox="0 0 {width:.0f} 48" '
           f'role="img" aria-label="{NAME}">\n'
           f'  <g transform="scale(0.375)">{inner}</g>\n'
           f'  {wordmark(62, 8.5, scale, fill)}\n'
           f'</svg>\n')
    out.write_text(svg)


def badge(fill: str, accent: str, out: Path) -> None:
    label = "ONLY OMARCHY CAN DO THIS"
    svg = (f'<svg xmlns="http://www.w3.org/2000/svg" width="268" height="22" viewBox="0 0 268 22" role="img" '
           f'aria-label="{"Only Omarchy can do this"}">\n'
           f'  <g transform="translate(0 3) scale(0.01375)"><path d="{OMARCHY_PATH}" fill="{accent}" '
           f'fill-rule="evenodd" clip-rule="evenodd"/></g>\n'
           f'  <text x="25" y="15.5" font-family="ui-monospace, SFMono-Regular, Menlo, Consolas, monospace" '
           f'font-size="11" font-weight="700" letter-spacing="1.3" fill="{fill}">{label}</text>\n'
           f'</svg>\n')
    out.write_text(svg)


def main() -> None:
    icon = Path(sys.argv[1]) if len(sys.argv) > 1 else HERE.parent / "logo" / "logo-1-grid-four.svg"
    hero(icon, "#1f2328", HERE / "hero-lockup-light.svg")
    hero(icon, "#e6e6e9", HERE / "hero-lockup-dark.svg")
    badge("#656d76", "#d4a800", HERE / "only-omarchy-light.svg")
    badge("#8b949e", "#FFD60A", HERE / "only-omarchy-dark.svg")
    print("wrote hero-lockup-{light,dark}.svg, only-omarchy-{light,dark}.svg from", icon)


if __name__ == "__main__":
    main()
