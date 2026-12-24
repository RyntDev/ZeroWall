$ErrorActionPreference = "Stop"

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$outExe = Join-Path $scriptDir "ZeroWall.exe"
$rcPath = Join-Path $scriptDir "src\zerowall.rc"
$resPath = Join-Path $scriptDir "src\zerowall.res"

function Find-Tool([string[]]$names) {
    foreach ($n in $names) {
        $cmd = Get-Command $n -ErrorAction SilentlyContinue
        if ($cmd) { return $cmd.Source }
    }
    $wingetBase = Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Packages"
    if (Test-Path $wingetBase) {
        foreach ($n in $names) {
            $found = Get-ChildItem -Path $wingetBase -Filter "$n.exe" -Recurse -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($found) { return $found.FullName }
        }
    }
    throw ("Tool tidak ditemukan: " + ($names -join " / "))
}

$windres = Find-Tool @("llvm-windres", "windres")
$clang = Find-Tool @("clang++")

$sources = @(
    (Join-Path $scriptDir "src\config.cpp"),
    (Join-Path $scriptDir "src\desktop_host.cpp"),
    (Join-Path $scriptDir "src\audio_spectrum.cpp"),
    (Join-Path $scriptDir "src\media_controller.cpp"),
    (Join-Path $scriptDir "src\desktop_pods.cpp"),
    (Join-Path $scriptDir "src\video_engine.cpp"),
    (Join-Path $scriptDir "src\web_engine.cpp"),
    (Join-Path $scriptDir "src\power_monitor.cpp"),
    (Join-Path $scriptDir "src\studio_ui.cpp"),
    (Join-Path $scriptDir "src\main.cpp")
)

$flags = @(
    "-std=c++17",
    "-Os",
    "-s",
    "-DNDEBUG",
    "-DUNICODE",
    "-D_UNICODE",
    "-Wall",
    "-Wextra",
    "-ffunction-sections",
    "-fdata-sections",
    "-mwindows",
    "-municode",
    "-static-libgcc",
    "-static-libstdc++",
    "-Wl,--gc-sections"
)

$libs = @(
    "-luser32",
    "-lgdi32",
    "-lgdiplus",
    "-ldwrite",
    "-lshell32",
    "-lcomdlg32",
    "-ladvapi32",
    "-lole32",
    "-loleaut32",
    "-luuid",
    "-lmmdevapi",
    "-lmfplat",
    "-lmfreadwrite",
    "-lmfuuid",
    "-ld3d11",
    "-ldxgi",
    "-ldwmapi",
    "-lwtsapi32",
    "-lpsapi",
    "-lshlwapi"
)

Write-Host "[1/2] Compiling resources (zerowall.rc)..."
& $windres -i $rcPath -o $resPath -O coff
if ($LASTEXITCODE -ne 0) {
    throw "Resource compilation failed with exit code $LASTEXITCODE"
}

try {
    Write-Host "[2/2] Building ZeroWall.exe..."
    & $clang @flags $resPath @sources -o $outExe @libs
    if ($LASTEXITCODE -ne 0) {
        throw "Compilation failed with exit code $LASTEXITCODE"
    }
} finally {
    if (Test-Path $resPath) {
        Remove-Item $resPath -Force -ErrorAction SilentlyContinue
    }
}

$sizeKb = [math]::Round((Get-Item $outExe).Length / 1KB, 1)
$hash = (Get-FileHash $outExe -Algorithm SHA256).Hash
Write-Host "Build sukses: $outExe ($sizeKb KB)"
Write-Host "SHA-256: $hash"
