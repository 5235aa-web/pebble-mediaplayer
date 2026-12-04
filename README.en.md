<div align="center">
  <img src="assets/pebble.png" alt="Pebble Logo" width="88" />
  <h1>Pebble</h1>
  <p><strong>A lightweight, refined, hardware-accelerated cinema media player for Windows.</strong></p>
  <p>
    <a href="README.md">简体中文</a> · <strong>English</strong>
  </p>
</div>

---

## Screenshots

<table>
  <tr>
    <td align="center">
      <img src="docs/1.png" alt="Day Mode · Green Theme" /><br />
      <sub><b>Day Mode · Emerald Green Theme</b></sub>
    </td>
    <td align="center">
      <img src="docs/2.png" alt="Optical Telemetry HUD" /><br />
      <sub><b>Day Mode · Gold Theme &amp; Optical Telemetry</b></sub>
    </td>
  </tr>
  <tr>
    <td align="center">
      <img src="docs/3.png" alt="Night Mode · English Video Controls" /><br />
      <sub><b>Night Mode · Video Controls (English)</b></sub>
    </td>
    <td align="center">
      <img src="docs/4.png" alt="Night Mode · Chinese Video Controls" /><br />
      <sub><b>Night Mode · Video Controls (简体中文)</b></sub>
    </td>
  </tr>
</table>

---

## Quick Start (Pre-built Release)

No installer or complex setup required:

1. Head over to the **[Releases](../../releases)** page and download the latest compressed archive.
2. Extract the archive to any folder you like.
3. Double-click **`pebblemedia.exe`** to launch!

> **Optional — Add to Windows Context Menu & "Open With":**  
> Press `Ctrl + K` inside Pebble and run **"Add to Windows Context Menu & Open With"** (or run `pebblemedia.exe --register-shell` once). If you move the folder later, simply run it again to update the path.

---

## Key Features

### 1. Ultra-Lightweight Native Architecture
- **Minimal Host Overhead**: Built with modern **C++23**, **Win32**, and **DirectComposition** transparent layered rendering. The main executable (`pebblemedia.exe`) is under **1 MB**, and the UI reuses Windows' built-in Edge **WebView2** instead of bundling a heavy Chromium runtime.
- **Instant Launch & Zero Bloat**: Clean local playback and native network streaming via Windows `WinHTTP` and `MPR` (SMB) with no background indexing daemons.

### 2. Cinema-Grade Aesthetics & Interactive HUD
- **Glassmorphic Floating Islands**: Borderless DWM rounded window with translucent top media pill, kinetic bottom dock, and segmented chapter progress bar.
- **Day / Night & 5 Gem Accents**: Instant Day/Night toggle (`D`) and 5 curated accent themes (`G`: Gold, Green, Rose, Cobalt, Slate), plus bilingual UI switching (`中 / EN`).
- **True Click-Through Overlay**: Precise interactive hit-rect tracking automatically hides the HUD and cursor during playback without blocking video interaction.
- **Command Palette & Optical Telemetry**: Press `Ctrl + K` to search commands, chapters, or paste media URLs; press `Tab` to inspect live decoder, color space, tone-mapping, FPS, and audio telemetry.

### 3. Powerful Video & Audio Engine (`libmpv` + `libplacebo`)
- **Zero-Copy Hardware Decoding**: Powered by `libmpv` with `vo=gpu-next`, `d3d11`, and `d3d11va` / `d3d11va-copy` hardware acceleration.
- **HDR & High-Quality Upscaling**: Built-in `libplacebo` tone-mapping (`spline`, `bt.2390`, `hable`, `mobius`, etc.), DXGI HDR10 passthrough (`target-colorspace-hint`), `ewa_lanczossharp` upscaling, debanding presets, 90° rotation, and real-time color EQ.
- **Smart Subtitles & Audio**: `libass` stylized subtitle rendering, `uchardet` automatic charset detection (prevents garbled encodings), subtitle delay/scale tuning, WASAPI audio output, and dynamic loudness boost (`B`).
- **Precision Playback Tools**: Frame-by-frame stepping (`.` / `,`), A-B loop (`L`), variable speed (`0.25×`–`4.0×`), PNG screenshots (`S`), and persistent playback queue with resume position memory.

### 4. Built-in Network Mount Hub (`Ctrl + U`)
Stream directly from NAS devices, home servers, or cloud drives without downloading files locally:
- **WebDAV**: Full `PROPFIND` directory browsing, Basic/Digest/NTLM authentication, and optional self-signed HTTPS certificate bypass for LAN NAS devices.
- **AList / OpenList**: Native API integration (`/api/auth/login`, `/api/fs/list`, `/api/fs/get`) that resolves direct stream URLs and custom headers (e.g., `User-Agent` / `Referer` required by cloud storage providers).
- **SMB Shares**: Direct `\\host\share` or `smb://host/share` access with optional credentials via Windows UNC paths.
- **HTTP Directory Index & Direct Streams**: Browse Nginx/Caddy/Apache autoindex pages or paste `http(s)://`, `rtsp://`, and `rtmp://` stream URLs directly.
- **Smart Episode Flow**: Auto-matches subtitles in the same remote folder, supports one-click folder queuing for binge watching, and re-resolves fresh stream links when resuming from playlist history.

---

## Keyboard Shortcuts

| Shortcut | Action | Shortcut | Action |
| :--- | :--- | :--- | :--- |
| `Ctrl + O` | Open local video / audio | `Ctrl + U` | Open Network Mount Hub |
| `Ctrl + K` | Open Command Palette | `Space` | Play / Pause |
| `←` / `→` | Seek backward / forward | `↑` / `↓` | Volume up / down |
| `M` / `B` | Mute / Audio boost | `F` / Double-click | Toggle fullscreen |
| `T` / `D` / `G` | Always on top / Day-Night / Accent | `P` / `Tab` | Playlist drawer / Telemetry HUD |
| `C` / `Z` / `X` | Toggle subtitles / Sub delay ±0.1s | `L` / `R` / `S` | A-B loop / Rotate 90° / Screenshot |
| `.` / `,` | Step frame forward / back | `PgUp` / `PgDn` | Previous / Next chapter |

---

## Build from Source

### Prerequisites
- Windows 10 / 11 (x64)
- Visual Studio 2022+ (MSVC C++23 toolchain)
- CMake 3.26+ & Ninja
- [vcpkg](https://github.com/microsoft/vcpkg) (`wil`, `unofficial-webview2`)
- Place `libmpv-2.dll` (matching `third_party/libmpv/libmpv.lib`) into `third_party/libmpv/`

### Compile
```powershell
cmake --preset msvc-release
cmake --build --preset msvc-release
```

The standalone runtime output will be generated under `build/release/` (`pebblemedia.exe`, `libmpv-2.dll`, `WebView2Loader.dll`, and `ui/`).

---

## License

This project is licensed under the [Apache License 2.0](LICENSE).
