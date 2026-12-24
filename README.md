# ZeroWall — Ultra-Low RAM Live Wallpaper, Desktop Pods & Widgets (Windows 10/11)

**ZeroWall** is a native C++17 live wallpaper player (Video & Interactive Web/HTML5), desktop icon organizer (**Desktop Pods**), and **12-Model Desktop Widget Suite** built directly on Win32, Direct3D 11, Media Foundation, DirectWrite, WASAPI, and on-demand Edge WebView2 — packed into a single standalone **~791 KB** executable with zero Electron and zero external DLLs.

Engineered for near-zero resource usage: **~5 MB RAM** while playing native D3D11VA video (**< 1 MB** when idle or UI closed, `0` Chromium processes), and an on-demand Edge WebView2 mode for interactive WebGL/YouTube wallpapers (**~100–160 MB** live, **~16–48 MB** suspended, automatically hibernated to **0 MB WebView2 RAM** after 10 seconds covered or fullscreen).

<p align="center">
  <img src="docs/desktop-pod-hud.jpg" alt="ZeroWall Desktop Pod and Analog Telemetry Widget" width="49%" />
  <img src="docs/desktop-japanese-widget.jpg" alt="ZeroWall Japanese Vertical Widget and Curtain Pod" width="49%" />
</p>

<p align="center">
  <img src="docs/benchmark-footprint.png" alt="ZeroWall Real-World RAM Usage: Video vs Web" width="98%" />
</p>

<p align="center">
  <img src="docs/preview-widget.png" alt="ZeroWall Widget Studio" width="49%" />
  <img src="docs/preview-settings.png" alt="ZeroWall Settings" width="49%" />
</p>

<p align="center">
  <a href="https://sociabuzz.com/rynodev/tribe" target="_blank" rel="noopener noreferrer">
    <img src="docs/support-banner.svg" alt="Buy Me a Coffee — Support ZeroWall Development on SociaBuzz" width="98%" />
  </a>
</p>

---

## Supported Wallpaper Types

| Type | Supported Formats / Sources | Engine | Active RAM (Typical) | Fullscreen / Idle RAM | Interactive |
| :--- | :--- | :--- | :--- | :--- | :---: |
| **Local Video** | `.mp4`, `.mkv`, `.mov`, `.m4v`, `.wmv`, `.avi` | Native Direct3D 11 (`D3D11VA`) + Auto-Proxy | **~5 MB** (`0` WebView2) | **< 1 MB** (`0% GPU/CPU`) | — |
| **Interactive Webpage** | `https://...` (WebGL, Three.js, Canvas, Shaders, CSS) | On-Demand Edge WebView2 (`Memory LOW`) | **~100 – 160 MB** | **0 MB WebView2** (`> 10s`)\* | Mouse, Click, Drag, Scroll |
| **YouTube** | `watch?v=`, `youtu.be/`, `shorts/`, `live/`, `embed/` | Virtual HTTPS Host (`WebView2`) + Auto-Fallback | **~100 – 160 MB** | **0 MB WebView2** (`> 10s`)\* | Auto-Loop / Fullscreen |
| **Local HTML5** | `.html`, `.htm` (offline scenes & custom shaders) | On-Demand Edge WebView2 | **~80 – 140 MB** | **0 MB WebView2** (`> 10s`)\* | Mouse, Click, Drag, Scroll |

> \* When the desktop is covered for `< 10s`, WebView2 drops to **~16 – 48 MB** via `TrySuspend` + EcoQoS. After `10s` covered or fullscreen, WebView2 terminates cleanly (**0 MB** Chromium RAM, `0` processes) and auto-reloads seamlessly when you return to the desktop.

---

## System Requirements & Compatibility

| Category | Support / Requirement |
| :--- | :--- |
| **Operating System** | Windows 10 (1903+) & Windows 11 (64-bit) |
| **Architecture** | `x64` — single standalone native binary (`~791 KB`) |
| **Graphics / Video** | Direct3D 11 GPU (`D3D11VA` hardware video decoding) |
| **Runtime Dependencies** | **None** for Video, Pods & Widgets (zero Electron / .NET); uses built-in Windows **Edge WebView2 Runtime** only when Web/YouTube mode is active |
| **Multi-Monitor & DPI** | Primary monitor, specific monitor, or span all displays; Per-Monitor DPI v2 aware |
| **Power & Game Safety** | Auto-pause on fullscreen apps, covered desktop, display sleep, or battery (`0% GPU/CPU`) |
| **Audio & Media Sync** | **AIMP** Shared Memory IPC, **Windows SMTC** (Spotify, Chrome, Edge, VLC, Media Player), **WASAPI** Loopback FFT |
| **Languages** | English (default) & Bahasa Indonesia (live switchable) |

---

## Try Interactive Web Wallpapers

Enable **Settings → Interactive Web** and paste any URL below into **Wallpaper → `+ Add ▾` → Add Website / YouTube URL**:

| Wallpaper | Visual / Desktop Interaction | URL |
| :--- | :--- | :--- |
| **WebGL Fluid Simulation** | Colorful fluid dynamics reacting live to mouse drag & motion | `https://paveldogreat.github.io/WebGL-Fluid-Simulation/` |
| **25th Hour** | Minimalist interactive WebGL twilight clock & skyline | `https://louie.co.nz/25th_hour/` |
| **Particles.js** | Geometric particle web responding to hover & click bursts | `https://vincentgarreau.com/particles.js/` |
| **Weavesilk** | Symmetrical generative silk ribbons drawn on the desktop | `https://weavesilk.com/` |
| **Three.js GPGPU Birds** | 3D bird flock steering smoothly away from your cursor | `https://threejs.org/examples/webgl_gpgpu_birds.html` |
| **Three.js Particle Waves** | 3D particle ocean shifting perspective with cursor movement | `https://threejs.org/examples/webgl_points_waves.html` |
| **Matrix Digital Rain 3D** | 3D WebGL Matrix code rain with subtle depth parallax | `https://rezmason.github.io/matrix/` |
| **100,000 Stars** | Interactive 3D Milky Way starfield (drag & scroll zoom) | `https://stars.chromeexperiments.com/` |

---

## Features

### 1. Native Control Center UI (Zero Background RAM)
- **Instant Access:** Open `ZeroWall.exe` or left-click the System Tray icon to access 4 clean tabs (**Wallpaper**, **Pod**, **Widget**, **Settings**).
- **Visual Wallpaper Gallery + Drag & Drop:** Add video files, website URLs (e.g. WebGL/Three.js pages like `25th_hour`, YouTube), or local `.html` files via `+ Add ▾` or drag & drop; click any card to apply immediately.
- **Bilingual (English / Bahasa Indonesia):** English by default; switch live anytime in **Settings → Language** or via the System Tray menu.
- **Zero Overhead When Closed:** Closing the window (`×`) immediately releases all UI bitmaps and trims Working Set RAM back under **1 MB**.

### 2. Hybrid Live Wallpaper Engine (D3D11VA Video + On-Demand Web/HTML5)
- **Hardware GPU Video (`D3D11` `FLIP_DISCARD`)** with *Post-Warmup RAM Trim*, *EcoQoS*, and **Auto-Proxy GPU Cache** (`~5 MB` active RAM, `< 1 MB` idle).
- **Interactive Web & HTML5 Wallpapers (Zero-Bloat On-Demand WebView2):** Load any website URL, interactive WebGL/Three.js scene (like `WebGL Fluid Simulation`, `25th_hour`), YouTube link, or local `.html` file behind the desktop — complete with event-driven **Desktop Mouse Interaction** (move, click, drag, and scroll on empty desktop without stealing focus from icons, Pods, or Widgets) and automatic live 16:9 thumbnail capture. Zero `WebView2Loader.dll` bundled and zero WebView2 loaded when playing video wallpapers!
- **Smart Auto-Pause & 10s Zero-MB Web Hibernation:** Video pauses immediately at **0% CPU/GPU**. Web wallpapers run with Chromium `MemoryUsageTargetLevel = LOW`, V8 compact heap, batched `requestAnimationFrame` FPS limiting, and dual-stage working-set trimming — then **hibernate completely (`0 MB` WebView2 RAM, 0 Chromium processes)** after 10 seconds covered/fullscreen and seamlessly auto-reload when you return to the desktop!
- **Multi-Monitor & Quality Controls:** Primary monitor, specific monitor, or span all displays; FPS limits (`15 / 24 / 30 / Native`), resolution cap (`Auto / 720p / 1080p / 1440p`), and scale modes (`Fill / Fit / Stretch`).

### 3. Desktop Pods (Desktop App & Folder Organizer)
- **4 Monochrome Styles:** *Minimal HUD*, *Obsidian*, *Chamfer*, and *Ghost*.
- **Auto-Categories & Smooth Swipe:** Automatically organizes items (*Games, Browser, Video, Audio, Design, Code, Office, Tools, Folders*) with spring-physics horizontal swipe.
- **Curtain Roll-Up:** Drag the top or side handle to roll up a Pod out of the way.
- **Native Shell OLE Drag & Drop + Safe Vault:**
  - Drag Desktop icons into a Pod to move them cleanly into `%LOCALAPPDATA%\ZeroWall\Vault`.
  - Drag items directly back out to any spot on the Desktop or File Explorer.
  - **Open With & Folder Drop:** Drop files directly onto any app icon inside a Pod to open with that app, or onto folders / Recycle Bin.
  - **One-Click Restore:** Restore all vaulted items back to the Desktop via **Settings → Restore to Desktop**, Tray menu (`Pod → Restore All to Desktop`), or `--restore-vault`.

### 4. 12 Desktop Widgets + Live Audio Visualizer
- **Clocks & Editorial:** *HUD Telemetry*, *Mond Editorial*, *Flip Clock*, *Analog Clock*, *Calendar*, *System Monitor*, *Compact*.
- **Japanese Editorial:** *Japanese Modern* & *Japanese Vertical* (bold Kanji).
- **Live Music & Audio:** *Music Player*, *Clock + Music* (synced natively with **AIMP** Shared Memory IPC and **Windows SMTC** — Spotify, Chrome, Edge, VLC, Media Player), and 36-band **WASAPI Loopback FFT Audio Visualizer** (sleeps at 0% CPU when silent).

---

## Shortcuts

| Action | Function |
| :--- | :--- |
| **Left-Click Tray Icon** | Open ZeroWall Control Center |
| **Right-Click Tray Icon** | Quick System Tray menu |
| **`Alt + Drag`** | Move Pod or Widget freely (even when locked) |
| **`Ctrl + Scroll`** (on Widget) | Resize Widget (`75%` – `200%`) |
| **Horizontal Swipe / Touchpad** (on Pod) | Switch app category |

---

## Portable vs Installed Mode & CLI Flags

- **Portable Mode (ZIP):** Extract to any writable folder and run `ZeroWall.exe`. Config files (`ZeroWall.ini`, `ZeroWall_Pods.ini`) are stored next to the executable.
- **Installed Mode (`Program Files`):** When placed in a read-only directory, configs automatically fall back to `%LOCALAPPDATA%\ZeroWall\` with zero Administrator privileges required.
- **CLI Arguments:**
  - `ZeroWall.exe "C:\path\video.mp4"` — Switch active wallpaper immediately.
  - `ZeroWall.exe --autostart` — Silent startup at Windows logon.
  - `ZeroWall.exe --restore-vault` — Restore all Pod Vault files to the Desktop and exit.
  - `ZeroWall.exe --uninstall-cleanup` — Restore Vault files, restore Desktop icons, and remove Auto-Start entries (called automatically by the Uninstaller).

---

## SmartScreen & SHA-256 Verification

Because ZeroWall is an unsigned open-source release, Windows SmartScreen may show a warning on first launch. Verify binary integrity against `SHA256SUMS.txt`:
```powershell
Get-FileHash .\ZeroWall.exe -Algorithm SHA256
```

---

## Building from Source

Requires **LLVM-MinGW (UCRT x86_64)** (`clang++` + `llvm-windres`):
```cmd
build.bat
```
or in PowerShell:
```powershell
.\build.ps1
```
To build the Windows installer, compile `installer\ZeroWall.iss` with **Inno Setup 6**.

---

## License

Released under the **MIT License** — see [LICENSE](LICENSE).
