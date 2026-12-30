# herdr-tinyasr

Offline voice dictation mod for Herdr App powered by [tinyasr](https://github.com/dkaraush/tinyasr) (Apache-2.0).

## What it does

- Adds a compact `Dictate · live/clip · <lang>` control to the bottom status row.
- **clip** mode: records with `pw-record` / `parecord` / `ffmpeg`, transcribes on stop (~0.15s on CPU), and types straight into the focused terminal.
- **live** mode: streams 16 kHz float32 audio in 40 ms chunks (`beam=1`), displays uncommitted partial words in a draggable translucent preview window, and commits finalized sentences on pause.
- Auto-discovers all installed `*.tzf` language packs (all 75 `tinyasr` languages supported) with a popup language picker.
- 0 MB RAM and zero polling while idle.

## Install steps

1. Copy `mod.json`, `main.js`, and `mic.svg` into `~/.config/herdr-app/mods/dictate/`.
2. Install the helper script:
   - Linux / macOS: `install -Dm755 scripts/herdr-tinyasr ~/.local/bin/herdr-tinyasr` (or run `./scripts/install.sh`).
   - Windows: run `.\scripts\install.ps1`.
3. Build `libtinyasr.a` from `https://github.com/dkaraush/tinyasr` (`cargo build --release --features c-api`), compile `native/run_tinyasr.c` and `native/stream_tinyasr.c` into `~/.local/share/tinyasr/`, and unpack `silero_vad.onnx` plus any desired `*.tzf` language packs.
4. Add this block to the bottom status row of your active Herdr layout:

```json
{
  "id": "dictate-bar",
  "type": "block",
  "size": { "px": 176 },
  "content": { "mod": "dictate" }
}
```

5. Validate:

```sh
herdr-app check ~/.config/herdr-app/mods/dictate
```
