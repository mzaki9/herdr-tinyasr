# herdr-tinyasr

Offline voice dictation mod for Herdr App powered by [tinyasr](https://github.com/dkaraush/tinyasr) (Apache-2.0).

## What it does

- Adds a compact `Dictate · live/clip · <lang>` control to the bottom status row and registers `dictate.toggle` / `dictate.mode` palette commands.
- **clip** mode: streams 16 kHz float32 audio through a FIFO directly into `herdr_tinyasr clip` with inline 80 Hz highpass + noise-gated AGC, decoding incrementally while you speak so stop flushes and types almost instantly.
- **live** mode: streams 16 kHz float32 audio in 40 ms chunks (`beam=1`) into `herdr_tinyasr stream` with in-process JSON parsing, updates a draggable translucent preview window via `watchFolder` (zero polling), and flushes the final sentence on stop.
- Auto-discovers all installed `*.tzf` language packs (all 75 `tinyasr` languages supported) with a popup language picker.
- Zero `jq`/`ffmpeg` runtime dependencies on Linux, 0 MB RAM and zero polling while idle.

## Install steps

1. Copy `mod.json`, `main.js`, and `mic.svg` into `~/.config/herdr-app/mods/dictate/`.
2. Install the helper script:
   - Linux / macOS: `install -Dm755 scripts/herdr-tinyasr ~/.local/bin/herdr-tinyasr` (or run `./scripts/install.sh`).
   - Windows: run `.\scripts\install.ps1`.
3. Build `libtinyasr.a` from `https://github.com/dkaraush/tinyasr` (`cargo build --release --features c-api`), compile `native/herdr_tinyasr.c` into `~/.local/share/tinyasr/herdr_tinyasr`, and unpack `silero_vad.onnx` plus any desired `*.tzf` language packs.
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
