# herdr-tinyasr

Local speech-to-text mod for [Herdr App](https://github.com/herdrdev/herdr-app), powered by [tinyasr](https://github.com/dkaraush/tinyasr) (Apache-2.0).

![herdr-tinyasr demo](demo.gif)

[Watch full demo with audio (`demo.mp4`)](demo.mp4)

Adds a compact `Dictate · live/clip · <lang>` control to the bottom status bar. Clicking `Dictate` (or running `dictate.toggle` from the command palette / `keys.json`) records from your microphone and types the transcript into the focused terminal — no cloud API, no clipboard overwrite, zero `jq`/`ffmpeg` runtime dependencies on Linux, and 0 MB RAM while idle.

## Install with an agent (recommended)

Paste this into any coding agent inside Herdr App:

```text
Read ~/.config/herdr-app/AGENTS.md, then install the herdr-tinyasr mod from https://github.com/mzaki9/herdr-tinyasr for my OS (use scripts/install.sh on Linux/macOS or scripts/install.ps1 on Windows), build native/herdr_tinyasr.c against tinyasr into ~/.local/share/tinyasr/ with the language packs I want, mount the dictate block in my bottom status row, and run `herdr-app check` on the installed mod directory.
```

## Modes

- **clip** (default): streams raw 16 kHz float32 audio straight through a FIFO into `herdr_tinyasr clip` while you speak, applying inline 80 Hz highpass + noise-gated AGC and decoding chunks incrementally (~2–3 MiB audio RAM). Clicking stop sends EOF and types the full result almost immediately.
- **live**: streams raw 16 kHz float32 audio into `herdr_tinyasr stream` (`beam=1`, 40 ms chunks) with in-process JSON parsing and UTF-8 tail truncation, updates a draggable preview overlay via `watchFolder` (zero polling, zero shell spawns), and flushes the final uncommitted sentence on stop.

## Shortcuts

`mod.json` registers two command palette entries that can also be bound in `~/.config/herdr-app/keys.json`:

- `dictate.toggle` — start/stop dictation
- `dictate.mode` — switch between `clip` and `live`

## Languages

Supports **all 75 `tinyasr` languages** automatically. Drop any unpacked `.tzf` model packs from [dkaraush/tinyasr](https://github.com/dkaraush/tinyasr) into `~/.local/share/tinyasr/` (e.g. `en-es-it-pt.tzf`, `id-ms.tzf`, `ja.tzf`, `zh.tzf`). The language chip discovers and cycles through every installed code automatically, or jump directly with:

```sh
herdr-tinyasr set-lang ja
```

`tinyasr` runs one language per session, so there is no mid-sentence code-switching.

## Platform support

| OS | Capture | Typing | Status |
| :--- | :--- | :--- | :--- |
| **Linux (Wayland)** | `pw-record` / `parecord` | `wtype` | Tested (Arch + Hyprland + PipeWire) |
| **Linux (X11)** | `pw-record` / `parecord` / `ffmpeg` | `xdotool` | Untested |
| **macOS** | `ffmpeg` (`avfoundation`, override via `TINYASR_MAC_INPUT`) | `osascript` (`System Events`) | Untested (requires Mic + Accessibility permission) |
| **Windows** | `ffmpeg` (`dshow`, override via `TINYASR_WIN_INPUT`) | PowerShell `SendKeys` | Untested |

## Build native helper

Build `libtinyasr.a` from [dkaraush/tinyasr](https://github.com/dkaraush/tinyasr), then compile the unified wrapper:

```sh
git clone --depth 1 https://github.com/dkaraush/tinyasr.git
cd tinyasr && cargo build --release --features c-api && cd -

mkdir -p ~/.local/share/tinyasr
cc -O3 -I tinyasr/include native/herdr_tinyasr.c tinyasr/target/release/libtinyasr.a -lpthread -lm -ldl -o ~/.local/share/tinyasr/herdr_tinyasr
gzip -dc tinyasr/models/silero_vad.onnx.gz > ~/.local/share/tinyasr/silero_vad.onnx
gzip -dc tinyasr/models/en-es-it-pt.tzf.gz > ~/.local/share/tinyasr/en-es-it-pt.tzf
```

## Manual install

**Linux / macOS:**

```sh
git clone https://github.com/mzaki9/herdr-tinyasr.git
cd herdr-tinyasr
./scripts/install.sh
```

**Windows (PowerShell):**

```powershell
git clone https://github.com/mzaki9/herdr-tinyasr.git
cd herdr-tinyasr
.\scripts\install.ps1
```

Add the block to your Herdr layout's bottom status row:

```json
{
  "id": "dictate-bar",
  "type": "block",
  "size": { "px": 176 },
  "content": { "mod": "dictate" }
}
```

Then validate:

```sh
herdr-app check ~/.config/herdr-app/mods/dictate
```

## Notes

- `wtype` / `xdotool` / `osascript` / `SendKeys` append text directly, so live mode types finalized `commit` segments on pause (plus the final sentence on stop); the floating popup shows uncommitted `partial` words.
- Set `TINYASR_THREADS`, `TINYASR_CLIP_BEAM`, or `TINYASR_LIVE_BEAM` to override defaults.
- On macOS, grant Microphone and Accessibility permissions to Herdr App (or `osascript`).

## License

Apache-2.0
