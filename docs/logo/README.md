# Omarchy Plugin Store — logo / app-icon variants

Eight standalone app-icon candidates for **omarchy-plugin-store**, plus three monochrome
tray variants. Nothing else in the repo was touched; the current icon in
`packaging/omarchy-plugin-store.svg` is left as-is until a replacement is picked.

Every icon:

- is a vector-only SVG, `viewBox="0 0 128 128"` with `width="128" height="128"`, no `<text>`,
  no fonts, no scripts, no external references, no `<style>`;
- is built on a solid rounded-square plate (`rx 28`) that fills the canvas, so the SVG has
  **transparent outer corners** and reads as an app icon directly on a dark *or* a light wallpaper;
- keeps to 2–3 shapes/colours beyond the plate so it stays legible at 16–32 px.

Palette is restrained to the brief: near-black plate `#101114` (rim `#2a2c33`), foreground
`#e6e6e9`, accent yellow `#FFD60A`, accent blue `#7aa2f7` — plus one yellow-plate variant.

## Contact sheets

| File | What |
| --- | --- |
| `index.html` | Self-contained contact sheet: every variant at 128/64/32/16 px on `#0e0e10` (dark) and `#f4f4f5` (light), labelled with number + slug + concept + accent chips, plus the mono tray variants. |
| `sheet-dark.png` | 1400×985 rasterised contact sheet on `#0e0e10` (same content, at-a-glance). |
| `sheet-light.png` | 1400×985 rasterised contact sheet on `#f4f4f5`. |
| `logo-N-<slug>-128.png` (+ `-64`, `-32`, `-16`) | Per-variant raster previews (all four sizes). |
| `logo-N-<slug>-mono-128.png` (+ `-64`, `-32`, `-16`) | Raster previews of the mono tray variants. |
| `variants.json` | Machine-readable metadata (slug, name, concept, accent, swatches, pros/cons/use). |

## The variants

| # | File | Name | Concept | Accent colour | Strengths | Weaknesses | Suggested use |
| - | ---- | ---- | ------- | ------------- | --------- | ---------- | ------------- |
| 1 | `logo-1-grid-four.svg` | **Store grid** | 2×2 grid of rounded plugin tiles; top-right tile is the accent, the other three are blue. | blue `#7aa2f7` tiles + yellow `#FFD60A` highlight on near-black plate | Reads instantly as "grid of plugins"; closest in lineage to the current icon; both brand colours, clear hierarchy; sits well at 32 px | 4 tiles shrink to ~4 px each at 16 px (still legible, but the gaps get thin); two accents make it the busiest *palette* of the dark-plate set | **Primary app icon candidate**; mono variant for tray |
| 2 | `logo-2-storefront.svg` | **Storefront** | Four-stripe awning (yellow/off-white) over a shop window holding one yellow product tile. | yellow `#FFD60A` + foreground `#e6e6e9` on near-black plate | Unmistakably a *store*; the awning stripes stay crisp when small; warm and friendly | Most detailed variant — window frame stroke is ~0.75 px at 16 px; busiest at 24 px | App icon alternative; README/hero or empty-state art |
| 3 | `logo-3-diamond-gem.svg` | **Diamond gem** | Omarchy-style diamond on a yellow plate, with nested ink → yellow → ink diamond cut-outs. | yellow `#FFD60A` plate, near-black `#101114` glyph | Boldest silhouette; excellent at 16–32 px; obviously ties to Omarchy's diamond/geometric feel; stands out on dark and light | Doesn't literally say "store/plugins"; bright yellow plate is loud next to the dark app UI; the innermost diamond disappears below ~24 px | **App icon (brand-forward / accent-forward option)**; mono variant for tray |
| 4 | `logo-4-download.svg` | **Download slot** | Bold down arrow dropping into a horizontal slot — "install" as an action. | yellow `#FFD60A` arrow, foreground `#e6e6e9` slot on near-black plate | Action-forward (install); single strong silhouette — the most legible at 16 px; symmetric | Says "download" more than "store"; no browsable-catalogue cue | **App icon alternative** (strongest small-size read); mono variant for tray; install-button glyph |
| 5 | `logo-5-constellation.svg` | **Constellation** | Yellow diamond centre with six orbiting dots (blue + foreground): community plugins around the store. | yellow centre, blue `#7aa2f7` + foreground `#e6e6e9` dots on near-black plate | Suggests a lively ecosystem of 6000+ plugins; airy and modern; lovely at 64–128 px | 6 dots + centre turn to confetti at 16–24 px; busiest geometry at small sizes | App icon for the "community" narrative; splash / hero art |
| 6 | `logo-6-ring-tiles.svg` | **Ring of tiles** | Circle "O" (for Omarchy) built from eight rounded tile segments, top-right one yellow. | foreground `#e6e6e9` segments + one yellow `#FFD60A` segment on near-black plate | Ties brand "O" to tiles; a ring is a strong shape at all sizes; one-accent palette | Could be read as a loading spinner; eight segments get tight at 16 px | App icon alternative; doubles as busy/spinner animation for the store |
| 7 | `logo-7-shelf.svg` | **Shelf list** | Three stacked rounded bars — a plugin catalogue list with the top entry highlighted in yellow. | yellow `#FFD60A` highlight + foreground `#e6e6e9` bars on near-black plate | Reads as a store listing / browse view; calm and clean; simple at 16 px | Also reads as a generic list/hamburger; least "app-like" silhouette | App icon alternative; could double as the list-mode glyph in-app |
| 8 | `logo-8-plug.svg` | **Plug** | Two yellow prongs seated in a blue socket body with a dark pin hole — "plugin" made literal. | blue `#7aa2f7` body + yellow `#FFD60A` prongs on near-black plate | Literal "plug-in"; the blue body differentiates it from the yellow-heavy set; readable at 32 px | Prongs thin out at 16 px (~1.75 px); could be mistaken for USB/battery | App icon (blue-accent family) |

### Monochrome tray / bar variants (single colour `#e6e6e9`, transparent background)

| File | Based on | Shape | Note |
| ---- | -------- | ----- | ---- |
| `logo-1-grid-four-mono.svg` | #1 | 4 rounded tiles; the same corner tile is full `#e6e6e9`, the other three are `#e6e6e9` at `fill-opacity="0.45"` | One hex only; opacity keeps the "one highlighted plugin" idea. If a strictly opaque icon is required, drop the opacities (it becomes a plain 2×2 grid — still fine). |
| `logo-3-diamond-gem-mono.svg` | #3 | Diamond outline with knocked-out centre (single compound path, `fill-rule="evenodd"`) | Cleanest silhouette for a bar/tray; works on any bar colour. |
| `logo-4-download-mono.svg` | #4 | Down arrow + slot, solid `#e6e6e9` | Simplest, most legible at 16 px in a tray. |

The mono files are glyph-only (no plate) and intentionally do **not** add any second colour.

## Recommendation

1. **#1 `logo-1-grid-four` — recommended primary app icon.** It says "store of plugins" without
   needing text, keeps the lineage of the current four-tile icon but fixes its weak points
   (louder single accent, two-tone blue/yellow hierarchy), and still reads at 32 px. It is the
   most balanced of the set on both dark and light wallpapers.
2. **#4 `logo-4-download` — best alternative** if the icon should be a single strong glyph that
   survives 16 px (install is the app's core action).
3. **#3 `logo-3-diamond-gem` — pick this if brand tie-in matters more than "store".** It's the
   boldest, most "Omarchy" of the set, and its mono twin is the cleanest tray icon.

If the user prefers a one-accent system, swap #1's three blue tiles to `#e6e6e9` (or `#3a4254`);
if a blue-only system is preferred, change #1's yellow tile to `#7aa2f7` — both are one-line edits.

## How the previews were rasterised

- `qlmanage -t -s 256` was tried first but **flattens transparent corners to white** (checked pixel
  alpha: corners came back `(255,255,255,255)`), which would have put white wedges around every
  rounded plate; so it was rejected.
- Used a throwaway Swift/AppKit script (`/tmp/oplogo/render.swift`, not committed): loads the SVG
  with `NSImage` (CoreSVG), draws it into an RGBA `NSBitmapImageRep` at the requested size with a
  clear background (alpha preserved → corners stay transparent), writes PNG. Verified CoreSVG
  handles gradients/clip/transforms/opacity/round joins/even-odd before relying on it.
- Each SVG was rendered at 256, 128, 64, 32 and 16 px directly (no downscaling) — so the small
  sizes show what CoreSVG actually produces.
- `sheet-dark.png` / `sheet-light.png` were composed with `python3` + `PIL` (1400×985), with
  labels rendered using the system SF font, then verified numerically: content bounding box inside
  the canvas, rounded-corner alpha = 0, accent-coloured pixels present in every icon cell, no
  blank cells. The 16 px renders were also dumped as ASCII colour maps to sanity-check
  legibility ("pixel-peeping" instead of a visual review, since the authoring model cannot view images).
- SVG files themselves were validated as XML, with `viewBox="0 0 128 128"`, `width/height=128`,
  and no `<text>`, `<style>`, `<image>`, `<script>`, `<foreignObject>`, `href`/`xlink` or `url(...)`.

Regenerating: the SVGs are plain, hand-tuned files in this directory; the generator, renderer and
sheet builder are throwaway scripts in `/tmp/oplogo/` (`gen.py`, `render.swift`, `build_assets.py`)
and were deliberately not added to the repo.
