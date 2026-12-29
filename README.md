<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/hero-lockup-dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="docs/images/hero-lockup-light.svg">
    <img src="docs/images/hero-lockup-light.svg" width="192" height="48" alt="omart">
  </picture>
</p>

<p align="center">
  <strong>The plugin store for Omarchy.</strong>
</p>

<p align="center">
  <a href="#sources">
    <picture>
      <source media="(prefers-color-scheme: dark)" srcset="docs/images/only-omarchy-dark.svg">
      <source media="(prefers-color-scheme: light)" srcset="docs/images/only-omarchy-light.svg">
      <img src="docs/images/only-omarchy-light.svg" width="268" height="22" alt="Only Omarchy can do this">
    </picture>
  </a>
</p>

<p align="center">
  <a href="#install">Install</a> |
  <a href="#sources">Sources</a> |
  <a href="#detail-card-and-zoom">Card &amp; zoom</a> |
  <a href="#settings-and-updates">Settings &amp; updates</a> |
  <a href="#desktop-and-appearance">Desktop</a> |
  <a href="#performance">Performance</a> |
  <a href="#keyboard">Keyboard</a> |
  <a href="#build">Build</a> |
  <a href="docs/logo/README.md">Logo</a> |
  <a href="https://github.com/yxxbc/omart/releases">Releases</a>
</p>

```bash
git clone https://github.com/yxxbc/omart && cd omart/packaging && makepkg -si
```

<p align="center">
  <img src="docs/screenshot-catalog.png" alt="omart listing the 6,291 community plugins in a four-column grid">
</p>

- **Two sources in one window.** The 6,291-plugin community catalog and the official signed plugin registry — browse, search, sort, filter by category or kind, see what's installed.
- **A floating detail card.** Click a plugin or press `Space`: the card slides in over a dimmed window with preview, badges, install/remove/update, notices, capabilities, versions, readme, and the install log. Click outside or `Esc` to close.
- **Zoomable previews.** Wheel to zoom around the pointer, drag to pan, `Fit` / `1:1`, double-click to toggle, `+ − 0 1` from the keyboard.
- **Installs the Omarchy way.** Catalog plugins go through `omarchy plugin add … --enable`; registry plugins go through the signed data plane (Ed25519 over `config.json`, indexes and the revocation kill list, sha256-verified tarballs, `omarchy plugin validate`, rescan, enable).
- **A real index, not a JSON blob.** A 100 KB Fujine helper keeps a 6.8 MB SQLite index of the catalog; the app reads rows on demand and never parses the 17 MB JSON in the UI process.
- **Settings and updates.** Registry URL, forced theme/radius/text size, auto update checks, cache reset, pinned-key reset; plugin updates via `git fetch` comparison; app update check from a configurable feed.
- **Follows the desktop.** The Omarchy theme (palette, light or dark, live), Hyprland's rounding, the Shell's text size, `accentForeground` for text on accents.
- **English only for now.** Every string is `qsTr()`-wrapped, so a translator can follow later.

## Install

### Omarchy

Requires `qt6-base`, `qt6-declarative`, `qt6-imageformats` (WebP previews), `libsodium`, and a C compiler for the index helper.

```sh
git clone https://github.com/yxxbc/omart && cd omart/packaging && makepkg -si
```

Then launch `omart` from the app launcher (`Super + Space`) or a terminal. The package builds the app and the SQLite index helper `omart-catalog` from `tools/omart-catalog.c` (generated from `tools/omart-catalog.fj`), and installs `omart.desktop` and the icon.

### From source

```sh
qmake6 omart.pro && make -j$(nproc)
sudo make install      # or just ./omart
```

### macOS (preview)

There is no `omarchy` CLI on macOS, so the app is browse-only and `omart-catalog` still works.

```sh
brew install qt qtimageformats libsodium
qmake omart.pro && make -j8
./omart
```

Launch flags and env switches are at the bottom.

## Sources

| Source | Data | Install path |
|---|---|---|
| **Community catalog** (default) | `plugins.omarchy.org/catalog.json` — 6,291 plugins with preview images, category, kind, tags, stars, verification state | Omarchy's own CLI: `omarchy plugin add <git-url> --enable --yes`; `omarchy plugin remove <id> --yes`; `omarchy plugin update <id> --yes` |
| **Official registry** | the new registry's read-only Browse API (`/plugins.json`): `plugins.omarchy.org` when it answers there, otherwise the `plugins-2.omarchy.org` deployment | signed install done here (the CLI still only takes git URLs): `config.json` → `index/<pub>/<name>.json` → `revocations.json` — each Ed25519-verified; tarball checked by sha256; `omarchy plugin validate` → `~/.config/omarchy/plugins/` → `rescanPlugins` → `omarchy plugin enable` |

Why "only Omarchy can do this":

- The store reads the desktop's **own theme file** and repaints live when the theme changes — no GTK theme, no portals, no restarts.
- Corner radius comes from **Hyprland's effective `decoration:rounding`**, asked only when Hyprland announces `configreloaded` on its event socket.
- Text size follows `omarchy display text size` (`~/.config/omarchy/shell.toml` `[font] base-size`).
- Installs run through **`omarchy plugin add/remove/update`**, so validation, rescan and bar placement stay in one place.
- The registry trust chain is Omarchy's: pinned Ed25519 key per registry host, expiring signed files, a monotonic `generation` per file, a fail-closed revocation list, and a kill-bit for already-installed plugins.

## Detail card and zoom

Click a card, or select with the arrows and press `Space` / `Enter`, and the plugin's card floats over the window — the grid stays at full width behind it.

<p align="center">
  <img src="docs/screenshot-card.png" width="49%" alt="Floating detail card with a zoomable preview and Fit / 1:1 controls">
  <img src="docs/screenshot-zoom.png" width="49%" alt="Preview zoomed to 120% and panned">
</p>

The preview image zooms around the pointer with the wheel, pans when it overflows, and toggles `Fit` ↔ `1:1` on double-click. Zoom is a pure scene-graph transform on the one decoded texture (`scale` / `x` / `y`, `smooth`, `mipmap`), never a re-decode; the card and scrim fade in with scene-graph animators (`OpacityAnimator`, `ScaleAnimator`).

<p align="center">
  <img src="docs/screenshot-card-install.png" width="72%" alt="Detail card with the Install button enabled">
</p>

## Settings and updates

Settings (`Ctrl+,`) and Updates (`Ctrl+U`) are floating overlays in the same style.

<p align="center">
  <img src="docs/screenshot-settings.png" width="49%" alt="Settings: registry, appearance, updates, data, about">
  <img src="docs/screenshot-updates.png" width="49%" alt="Updates: plugin updates and app version check">
</p>

**Settings** covers: custom registry base URL (empty = auto-detect), forced theme (auto / dark / light), corner radius override (or follow Hyprland), text size override (or follow the shell), auto update check and app update feed, catalog index info (count, build time, ETag, DB size), HTTP cache size and reset, pinned signing keys reset, and the paths involved. Everything is stored in a JSON file under the app config directory — never in `~/.config/omarchy`.

**Updates** checks every git-managed plugin in `~/.config/omarchy/plugins` with `git fetch` and compares `HEAD` with `FETCH_HEAD` (the same test `omarchy plugin update` makes before a fast-forward), lists what's behind, and updates one or all through the CLI. Non-git plugins are shown as *Not tracked*.

**omart updates itself through [wmlUpdate](https://github.com/yxxbc/wmlUpdate).** The engine (download, SHA-256 verification, resume, state, rollback) stays in the `wml-update` sidecar, which omart drives over the NDJSON protocol (`wml-update --config updater.json --json check|update`) — the same config/manifest format any other app can reuse. No GitHub API is involved: the source is a static manifest published as a release asset (`https://github.com/yxxbc/omart/releases/latest/download/manifest.json`, mirrored at `updates/manifest.json`). How the update is applied depends on how omart was installed:

| Install | How it's detected | Check | Apply |
| --- | --- | --- | --- |
| **Package** (pacman) | `pacman -Qqo <exe>` | `wml-update check` (`install.update_policy: managed`, manager `omarchy`) | Launches `omarchy-launch-floating-terminal-with-presentation omarchy-update` — Omarchy owns the upgrade |
| **Git checkout** | `.git` beside the binary | `git fetch origin`, `HEAD` ≠ `FETCH_HEAD` | `git merge --ff-only`, `qmake` + `make`, relaunch |
| **Standalone binary** | neither | `wml-update check` (`install.type: external`) | `wml-update update` downloads + verifies the artifact → omart unpacks, smoke-tests `--version`, atomically replaces `omart` and `omart-catalog`, records `wml-update mark`, relaunches |

Cutting a release is a `wml-update publish` run against the built binaries; see [`updates/README.md`](updates/README.md). Set `OMART_WML_UPDATE=/path/to/wml-update` if the sidecar is not in `PATH` or next to the app.

## Desktop and appearance

Light and dark themes both come from Omarchy's `colors.toml`; radii follow Hyprland; text scales from the shell's font size.

<p align="center">
  <img src="docs/screenshot-light.png" width="49%" alt="Light theme">
  <img src="docs/screenshot-rounded.png" width="49%" alt="Rounded corners with radius 8">
</p>

<p align="center">
  <img src="docs/screenshot-search.png" width="49%" alt="Search: weather → 107 results">
  <img src="docs/screenshot-empty.png" width="49%" alt="Empty state with Clear filters">
</p>

## Performance

Measured on Apple Silicon (Qt 6.12, offscreen, `--bench` reproduces it):

| Metric | Value |
| --- | ---: |
| Cold start → catalog on screen | **~0.46–0.55 s** (QML engine load ~0.29 s is the floor; the model is ready ~25 ms in) |
| Catalog rows in RAM | none — 4×120-row block cache (~a few hundred KB) |
| First index build (no DB) | 17 MB download + **137 ms** `omart-catalog index` → 6.8 MB SQLite |
| Warm start | `serve` + meta/facets + first page: **~5 ms**; JSON parsed only when the ETag changes |
| Query round trip | **1–7 ms** (substring search over 6,291 rows in SQLite) |
| Search incl. QML list reset | ~15–20 ms, debounced 130 ms on input |
| On-demand block fetch | 4–7 ms |
| RSS | ~100 MB at ready, ~135 MB after use, ~160 MB idle with cards decoded |
| Idle CPU | ~0 % |

CPU/GPU split: search, HTTP, JSON→SQLite and `git fetch` run off the GUI thread (worker thread, `omart-catalog` subprocess, async `QProcess`); rendering, scrolling, zoom/pan transforms and every animation that can (`OpacityAnimator`, `ScaleAnimator`, `RotationAnimator`) run on the scene graph's render thread instead of the GUI thread.

## Keyboard

| Keys | Action |
| --- | --- |
| `/` `Ctrl+F` | Focus search (select all) |
| `↑ ↓ ← →` `Home` `End` `PgUp` `PgDn` | Move the selected card |
| `Enter` `Space` | Open the selected plugin's card |
| `Space` `Enter` (card focused) | Install / update the shown plugin |
| `Tab` | In the card: move focus to the preview image and back |
| `+` `−` `0` `1` (preview focused) | Zoom in / out / fit / 100 % |
| `Esc` | Clear search → back to the grid → close the card |
| `Ctrl+R` | Refresh the list |
| `Ctrl+1` `Ctrl+2` | Community catalog / official registry |
| `Ctrl+,` | Settings |
| `Ctrl+U` | Updates |
| `?` | Shortcut sheet |
| `Q` (`Ctrl+Q` while typing) | Quit |

Single-key shortcuts stand down while the search field or a dialog has the keyboard. `Remove` needs a second confirmation click (3 s).

## Build

```sh
qmake6 omart.pro && make -j$(nproc)     # app + omart-catalog
make install                            # /usr/bin/omart and /usr/bin/omart-catalog
```

Layout:

```text
omart.pro                  qmake project (also builds omart-catalog from tools/omart-catalog.c)
src/settings.*             persistent settings (registry base, theme/radius/text overrides, data actions)
src/updateservice.*        plugin update detection (git fetch) + app update feed
src/cataloghelper.*        QProcess client for the omart-catalog helper (line-JSON over pipes)
src/catalogmodel.*         catalog model: SQLite rows by block + filter/sort state
src/registry*              Browse API model, detail cache, signed data plane (Ed25519, revocations, tarball)
src/installed.* installer.* `omarchy plugin list/add/remove/update` wrappers (async processes, shared log)
src/theme.*                theme palette, light/dark, Hyprland radius, shell text size
qml/                       Main.qml, Card.qml, DetailPane.qml, ImageViewer.qml,
                           SettingsDialog.qml, UpdatesDialog.qml, SlimScrollBar.qml, Spinner.qml
tools/omart-catalog.fj     Fujine source for the index helper; .c is the generated C99
updates/manifest.json      static wmlUpdate release manifest (the self-update source; not the GitHub API)
docs/logo/                 eight icon concepts (logo-1 grid-four is the chosen one) + contact sheets
docs/images/               README artwork (generate.py bakes the hero lockup and the badge)
```

CLI:

```sh
omart                                    # GUI
omart --source registry                  # open on the official registry
omart --query weather                    # start with a search
omart --shot out.png [--shot-delay 4000] [--row 3] [--dialog settings|updates]
omart --verify                           # headless correctness self-test
omart --bench                            # performance numbers
omart --check-registry omarchy-demo/hello-bar     # verify the registry trust chain
omart --install-registry omarchy-demo/hello-bar   # headless signed install
omart --app-update-info / --apply-app-update      # headless self-update check / apply (wml-update)
```

Environment:

| Variable | Meaning |
| --- | --- |
| `OMART_REGISTRY` | override the registry base URL |
| `OMART_SIGNING_KEY` | override the pinned signing key (base64, 32 bytes) |
| `OMART_CATALOG_HELPER` | path to `omart-catalog` (default: next to the app, then `PATH`) |
| `OMART_THEME_DIR` | point at another theme directory (preview) |
| `OMART_RADIUS` | force a corner radius (preview) |
| `OMART_FORCE_CLI` | pretend `omarchy` exists (macOS previews) |
| `OMART_WML_UPDATE` | path to the `wml-update` sidecar (default: next to the app, then `PATH`) |

## Known trade-offs

- The catalog search folds ASCII case only (SQLite `lower()`); relevance ties break on raw stars.
- Registry installs don't use the CLI yet (it has no `publisher/name` form); the signed pipeline lives here and can move to the CLI when it does.
- The catalog "built" time is the index build time; freshness comes from ETag revalidation, not live data.
- The registry is still served from the staging host `plugins-2.omarchy.org`; the app probes `plugins.omarchy.org` first and switches when it answers.
- No translation catalogs yet — English-only UI, every string wrapped in `qsTr()`.
- The package is in this repo's `packaging/`; Omarchy's official app recipe would live in `omacom/omarchy-pkgs`.

## License

MIT. The theme-watching pattern follows Omacut (MIT, David Heinemeier Hansson). The banner mark is Omarchy's.
