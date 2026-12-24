# ZeroWall — Ultra-Low RAM Live Wallpaper, Desktop Pods & Widgets (Windows 10/11)

**ZeroWall** is a native C++17 live wallpaper player, desktop icon organizer (**Desktop Pods**), and **12-Model Desktop Widget Suite** built directly on Win32, Direct3D 11, Media Foundation, DirectWrite, and WASAPI — packed into a single standalone **~740 KB** executable with zero Electron, zero WebView, and zero external runtime dependencies.

Engineered for near-zero resource usage: **~5 MB RAM while actively playing live wallpaper**, **< 1 MB RAM while idle or when the UI is closed**, and **0% CPU/GPU** whenever fullscreen apps run, the desktop is covered, the display sleeps, or on battery.

<p align="center">
  <img src="docs/desktop-pod-hud.jpg" alt="ZeroWall Desktop Pod and Analog Telemetry Widget" width="49%" />
  <img src="docs/desktop-japanese-widget.jpg" alt="ZeroWall Japanese Vertical Widget and Curtain Pod" width="49%" />
</p>

<p align="center">
  <img src="docs/benchmark-footprint.png" alt="ZeroWall ~5 MB Engine Memory Footprint" width="98%" />
</p>

<p align="center">
  <img src="docs/preview-widget.png" alt="ZeroWall Widget Studio" width="49%" />
  <img src="docs/preview-settings.png" alt="ZeroWall Settings" width="49%" />
</p>

---

## Features

### 1. Native Control Center UI (Zero Background RAM)
- **Instant Access:** Open `ZeroWall.exe` or left-click the System Tray icon to access 4 clean tabs (**Wallpaper**, **Pod**, **Widget**, **Settings**).
- **Visual Wallpaper Gallery + Drag & Drop:** Add videos via `+ Add` or drag & drop `.mp4 / .mkv / .mov / .webm` files directly onto the window; click any card to apply immediately.
- **Bilingual (English / Bahasa Indonesia):** English by default; switch live anytime in **Settings → Language** or via the System Tray menu.
- **Zero Overhead When Closed:** Closing the window (`×`) immediately releases all UI bitmaps and trims Working Set RAM back under **1 MB**.

### 2. Ultra-Light Live Wallpaper Engine (D3D11VA + Auto-Proxy)
- **Hardware GPU Decode & Present (`D3D11` `FLIP_DISCARD`)** with *Post-Warmup RAM Trim* and *EcoQoS*.
- **Auto-Proxy GPU Cache:** High-resolution 4K/60fps videos are silently transcoded into a screen-matched H.264 proxy under `%LOCALAPPDATA%\ZeroWall\Cache` to keep GPU & disk usage near 0%.
- **Smart Auto-Pause:** Automatically pauses (0% CPU/GPU) during fullscreen games, maximized windows covering the desktop, screen lock (`Win+L`), sleep, or battery power (optional).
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
