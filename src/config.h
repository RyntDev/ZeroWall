#pragma once

#include <string>
#include <vector>

struct AppConfig {
    std::wstring videoPath;
    std::vector<std::wstring> libraryPaths;
    bool pauseOnFullscreen = true;
    bool pauseOnBattery = false;
    bool webInteractive = true;
    bool fillScreen = true;
    int scaleMode = 0;      // 0 = Fill (crop), 1 = Fit (letterbox), 2 = Stretch
    int renderHeight = 0;   // 0 = Auto (native monitor), 720, 1080, 1440
    int displayMode = 0;    // 0 = Primary monitor, -1 = Span all monitors, 1..N = Monitor index
    int maxFps = 24;        // 0 = Native FPS, 15 = Ultra Hemat, 24 = 24 FPS, 30 = 30 FPS
    int language = 0;       // 0 = English (default), 1 = Bahasa Indonesia
    bool autoStart = false;
};

class ConfigManager {
public:
    static std::wstring GetExeDirectory();
    static std::wstring GetDataDirectory();
    static std::wstring GetExePath();
    static std::wstring GetIniPath();

    static AppConfig Load();
    static void Save(const AppConfig& cfg);
    static void EnsureInLibrary(AppConfig& cfg, const std::wstring& path);
    static void RemoveFromLibrary(AppConfig& cfg, const std::wstring& path);

    static bool IsAutoStartEnabled();
    static bool SetAutoStartEnabled(bool enable);
};
