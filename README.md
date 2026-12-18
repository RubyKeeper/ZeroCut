# ZeroCut

Lightweight, fast, portable lossless video & audio cutter and merger written in pure **C** (GTK3 + libmpv + FFmpeg `libavformat`). Designed for **WMV, ASF, WMA, MP4, MKV, AVI, MOV, WebM** and other formats — zero re-encoding, zero quality loss.

![ZeroCut Screenshot](assets/screenshot.png)

## Download (Linux 64-bit Portable)

Targeted at **Ubuntu 24.04+** and **Linux Mint 22+** — system libraries are used first, and missing non-standard shared libraries fall back to the bundled `lib/` directory:

1. Go to the [**Releases page**](https://github.com/RubyKeeper/ZeroCut/releases/latest).
2. Download **`ZeroCut-v<version>-linux-x86_64.tar.gz`**.
3. Extract and run (portable):
   ```bash
   tar -xzf ZeroCut-v<version>-linux-x86_64.tar.gz
   cd ZeroCut-v<version>-linux-x86_64
   ./ZeroCut [video.mp4 | video.mp4.zcut]
   ```
4. Optional — install for the current user (adds desktop menu entry, icon, `.zcut` file association, and `~/.local/bin/zerocut`):
   ```bash
   ./install.sh
   ```
   To uninstall:
   ```bash
   ~/.local/share/zerocut/uninstall.sh
   ```

## Features
- **Lossless Cutting & Merging:** Direct stream-copy via custom 64-bit `zerocut-cli` (`libavformat`) with accurate PTS/DTS recalculation (including B-frames), metadata, and video rotation preservation.
- **Keyframe Navigation:** Frame-by-frame stepping (`←` / `→`) and exact keyframe jumping (`Shift + ←` / `Shift + →`).
- **Smart Segment Workflow:** Automatically creates and edits segments on the timeline with `I` (In) and `O` (Out), reorders segments with `↑` / `↓` (`Alt + ↑` / `Alt + ↓`), previews marked segments strictly in list order (`P`), and jumps to segment boundaries (`[` / `]`).
- **Auto-Saved `.zcut` Projects & Drag-and-Drop:** Segments are automatically saved next to the media file as `<file>.zcut` and restored when reopening either the media file or the `.zcut` file (from CLI, dialog, or drag-and-drop).
- **Layout-Independent Hotkeys:** All keyboard shortcuts work regardless of active keyboard layout (English & Russian).
- **Portable Ready:** Built with system-first + `$ORIGIN/lib` fallback `DT_RPATH` and an embedded SVG application icon (`GResource`).

## Build from Source (Ubuntu / Linux Mint / Debian)

```bash
sudo apt install build-essential pkg-config libgtk-3-dev libmpv-dev libavformat-dev libavcodec-dev libavutil-dev
make
make test
./ZeroCut
```

To create a portable release archive (requires populated `lib/`):
```bash
make dist VERSION=1.0.1
```

## Keyboard & Mouse Shortcuts
- `Space` or **Click video**: Play / Pause
- `P`: Play marked segments only (in list order)
- `←` / `→`: Step backward / forward by 1 frame
- `Shift + ←` / `Shift + →`: Jump to previous / next keyframe
- `I` / `O`: Set segment start / end (auto-creates or edits segment at cursor)
- `N`: Force new segment at cursor
- `Alt + ↑` / `Alt + ↓` (or **↑ / ↓ buttons**): Move selected segment up / down in the list
- `Delete`: Delete selected segment
- `[` / `]`: Jump to active segment start / end
- **Double-click segment**: Jump to segment start
- `↑` / `↓` (outside segment list) or **Mouse Wheel**: Volume control (`M` to mute)
