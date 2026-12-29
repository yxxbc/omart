# updates/

`manifest.json` is the static release manifest [wmlUpdate](https://github.com/yxxbc/wmlUpdate)
reads for omart's self-update (`source.type: "static"` — no GitHub API, no rate limits).
omart's `UpdateService` points `wml-update` at this file by default
(`https://raw.githubusercontent.com/yxxbc/omart/master/updates/manifest.json`).

## Cutting a release

1. Build the app and helper, and stage them as one directory per target:

   ```sh
   qmake6 omart.pro && make -j$(nproc)
   mkdir -p build/omart-linux-amd64 build/omart-linux-arm64
   cp omart omart-catalog build/omart-linux-amd64/   # arm64: build on an arm64 host (or cross)
   ```

2. Publish the manifest and the archives:

   ```sh
   wml-update publish --spec release-spec.json --out updates \
       --base-url https://raw.githubusercontent.com/yxxbc/omart/master/updates
   ```

   with a spec like:

   ```json
   {
     "app_id": "yxxbc.omart",
     "version": "0.5.0",
     "channel": "stable",
     "notes": "What changed.",
     "assets": [
       {"dir": "build/omart-linux-amd64", "url": "omart-0.5.0-linux-amd64.tar.gz", "os": "linux", "arch": "amd64", "format": "tar.gz"},
       {"dir": "build/omart-linux-arm64", "url": "omart-0.5.0-linux-arm64.tar.gz", "os": "linux", "arch": "arm64", "format": "tar.gz"}
     ]
   }
   ```

   Commit `updates/manifest.json` and the `.tar.gz` files (or host them anywhere and set
   `--base-url` to that). `app_id` (`yxxbc.omart`) and `channel` (`stable`) must match
   what omart writes into `updater.json`.

3. Bumping `applicationVersion()` in `src/main.cpp` is what makes `check` see the new
   release; after an external install omart runs `wml-update mark --version … --sha256 …`
   so the state stays in sync.

Signing (`--key` for a detached `manifest.json.sig` + `security.public_key` in the config)
is supported by wml-update; add it before distributing more widely.
