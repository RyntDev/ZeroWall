@echo off
setlocal
set "DIR=%~dp0"
set "RES=%DIR%src\zerowall.res"

echo [1/2] Compiling Win32 resources (icon, manifest, version info)...
where llvm-windres >nul 2>&1
if %ERRORLEVEL% EQU 0 (
  llvm-windres -i "%DIR%src\zerowall.rc" -o "%RES%" -O coff
) else (
  windres -i "%DIR%src\zerowall.rc" -o "%RES%" -O coff
)
if %ERRORLEVEL% NEQ 0 (
  echo Gagal compile resource zerowall.rc! Pastikan llvm-windres atau windres ada di PATH.
  exit /b %ERRORLEVEL%
)

echo [2/2] Building ZeroWall.exe...
clang++ -std=c++17 -Os -s -DNDEBUG -DUNICODE -D_UNICODE -Wall -Wextra ^
  -ffunction-sections -fdata-sections -mwindows -municode ^
  -static-libgcc -static-libstdc++ -Wl,--gc-sections ^
  "%RES%" ^
  "%DIR%src\config.cpp" ^
  "%DIR%src\desktop_host.cpp" ^
  "%DIR%src\audio_spectrum.cpp" ^
  "%DIR%src\media_controller.cpp" ^
  "%DIR%src\desktop_pods.cpp" ^
  "%DIR%src\video_engine.cpp" ^
  "%DIR%src\web_engine.cpp" ^
  "%DIR%src\power_monitor.cpp" ^
  "%DIR%src\studio_ui.cpp" ^
  "%DIR%src\main.cpp" ^
  -o "%DIR%ZeroWall.exe" ^
  -luser32 -lgdi32 -lgdiplus -ldwrite -lshell32 -lcomdlg32 -ladvapi32 -lole32 -loleaut32 -luuid ^
  -lmmdevapi -lmfplat -lmfreadwrite -lmfuuid -ld3d11 -ldxgi -ldwmapi -lwtsapi32 -lpsapi -lshlwapi

set "BUILD_RC=%ERRORLEVEL%"
if exist "%RES%" del /q "%RES%" >nul 2>&1

if %BUILD_RC% NEQ 0 (
  echo Build gagal!
  exit /b %BUILD_RC%
)
echo Build sukses: "%DIR%ZeroWall.exe"
endlocal
