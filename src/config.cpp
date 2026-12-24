#include "config.h"
#include "i18n.h"

#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <iterator>
#include <vector>

static constexpr wchar_t kRunRegPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static constexpr wchar_t kRunValueName[] = L"ZeroWall";
static constexpr wchar_t kLegacyRunValueName[] = L"LiteWall";
static constexpr wchar_t kTaskName[] = L"ZeroWall_AutoStart";
static constexpr wchar_t kLegacyTaskName[] = L"LiteWall_AutoStart";
static constexpr wchar_t kIniSection[] = L"ZeroWall";
static constexpr wchar_t kLibrarySection[] = L"Library";

namespace {

std::wstring EscapeXml(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 16);
    for (wchar_t c : s) {
        switch (c) {
            case L'&': out += L"&amp;"; break;
            case L'<': out += L"&lt;"; break;
            case L'>': out += L"&gt;"; break;
            case L'"': out += L"&quot;"; break;
            case L'\'': out += L"&apos;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

bool RunHiddenProcess(const std::wstring& cmdLine, DWORD* outExitCode = nullptr) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutableCmd(cmdLine.begin(), cmdLine.end());
    mutableCmd.push_back(L'\0');

    if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, 8000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (outExitCode) *outExitCode = exitCode;
    return exitCode == 0;
}

bool IsScheduledTaskEnabled() {
    wchar_t winDir[MAX_PATH]{};
    if (GetWindowsDirectoryW(winDir, static_cast<DWORD>(std::size(winDir))) > 0) {
        std::wstring taskFile = std::wstring(winDir) + L"\\System32\\Tasks\\" + kTaskName;
        if (GetFileAttributesW(taskFile.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return true;
        }
    }
    DWORD ec = 1;
    return RunHiddenProcess(std::wstring(L"schtasks.exe /Query /TN \"") + kTaskName + L"\"", &ec) && ec == 0;
}

bool DeleteScheduledTaskByName(const wchar_t* taskName) {
    DWORD ec = 0;
    RunHiddenProcess(std::wstring(L"schtasks.exe /Delete /TN \"") + taskName + L"\" /F", &ec);
    return true;
}

bool DeleteScheduledTask() {
    DeleteScheduledTaskByName(kTaskName);
    DeleteScheduledTaskByName(kLegacyTaskName);
    return true;
}

bool CreateZeroDelayLogonTask(const std::wstring& exePath, const std::wstring& workDir) {
    wchar_t userName[256]{};
    DWORD userLen = static_cast<DWORD>(std::size(userName));
    if (!GetUserNameW(userName, &userLen) || userName[0] == L'\0') {
        return false;
    }
    wchar_t compName[256]{};
    DWORD compLen = static_cast<DWORD>(std::size(compName));
    std::wstring qualifiedUser = userName;
    if (GetComputerNameW(compName, &compLen) && compName[0] != L'\0') {
        qualifiedUser = std::wstring(compName) + L"\\" + userName;
    }

    wchar_t tempDir[MAX_PATH]{};
    if (GetTempPathW(static_cast<DWORD>(std::size(tempDir)), tempDir) == 0) {
        return false;
    }
    std::wstring xmlPath = std::wstring(tempDir) + L"ZeroWall_AutoStart_Task.xml";

    std::wstring xml =
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
        L"<Task version=\"1.3\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
        L"  <RegistrationInfo>\r\n"
        L"    <Description>ZeroWall Native Desktop Live Wallpaper, Pods &amp; Widgets</Description>\r\n"
        L"  </RegistrationInfo>\r\n"
        L"  <Triggers>\r\n"
        L"    <LogonTrigger>\r\n"
        L"      <Enabled>true</Enabled>\r\n"
        L"      <UserId>" + EscapeXml(qualifiedUser) + L"</UserId>\r\n"
        L"    </LogonTrigger>\r\n"
        L"  </Triggers>\r\n"
        L"  <Principals>\r\n"
        L"    <Principal id=\"Author\">\r\n"
        L"      <UserId>" + EscapeXml(qualifiedUser) + L"</UserId>\r\n"
        L"      <LogonType>InteractiveToken</LogonType>\r\n"
        L"      <RunLevel>LeastPrivilege</RunLevel>\r\n"
        L"    </Principal>\r\n"
        L"  </Principals>\r\n"
        L"  <Settings>\r\n"
        L"    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\r\n"
        L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
        L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
        L"    <AllowHardTerminate>true</AllowHardTerminate>\r\n"
        L"    <StartWhenAvailable>true</StartWhenAvailable>\r\n"
        L"    <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>\r\n"
        L"    <IdleSettings>\r\n"
        L"      <StopOnIdleEnd>false</StopOnIdleEnd>\r\n"
        L"      <RestartOnIdle>false</RestartOnIdle>\r\n"
        L"    </IdleSettings>\r\n"
        L"    <AllowStartOnDemand>true</AllowStartOnDemand>\r\n"
        L"    <Enabled>true</Enabled>\r\n"
        L"    <Hidden>false</Hidden>\r\n"
        L"    <RunOnlyIfIdle>false</RunOnlyIfIdle>\r\n"
        L"    <WakeToRun>false</WakeToRun>\r\n"
        L"    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>\r\n"
        L"    <Priority>5</Priority>\r\n"
        L"  </Settings>\r\n"
        L"  <Actions Context=\"Author\">\r\n"
        L"    <Exec>\r\n"
        L"      <Command>" + EscapeXml(exePath) + L"</Command>\r\n"
        L"      <Arguments>--autostart</Arguments>\r\n"
        L"      <WorkingDirectory>" + EscapeXml(workDir) + L"</WorkingDirectory>\r\n"
        L"    </Exec>\r\n"
        L"  </Actions>\r\n"
        L"</Task>\r\n";

    HANDLE hFile = CreateFileW(xmlPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }
    WORD bom = 0xFEFF;
    DWORD written = 0;
    WriteFile(hFile, &bom, sizeof(bom), &written, nullptr);
    WriteFile(hFile, xml.data(), static_cast<DWORD>(xml.size() * sizeof(wchar_t)), &written, nullptr);
    CloseHandle(hFile);

    DWORD ec = 1;
    bool ok = RunHiddenProcess(
        std::wstring(L"schtasks.exe /Create /TN \"") + kTaskName + L"\" /XML \"" + xmlPath + L"\" /F", &ec) &&
        (ec == 0);
    DeleteFileW(xmlPath.c_str());
    return ok;
}

bool IsRegistryRunEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    LONG res = RegQueryValueExW(hKey, kRunValueName, nullptr, &type, nullptr, &size);
    RegCloseKey(hKey);
    return (res == ERROR_SUCCESS && type == REG_SZ && size > sizeof(wchar_t));
}

bool SetRegistryRunEnabled(bool enable, const std::wstring& exePath) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_WRITE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    // Always remove legacy LiteWall startup value if present
    RegDeleteValueW(hKey, kLegacyRunValueName);
    LONG res = ERROR_SUCCESS;
    if (enable) {
        std::wstring cmd = L"\"" + exePath + L"\" --autostart";
        res = RegSetValueExW(hKey, kRunValueName, 0, REG_SZ,
                             reinterpret_cast<const BYTE*>(cmd.c_str()),
                             static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        res = RegDeleteValueW(hKey, kRunValueName);
        if (res == ERROR_FILE_NOT_FOUND) res = ERROR_SUCCESS;
    }
    RegCloseKey(hKey);
    return res == ERROR_SUCCESS;
}

bool IsDirectoryWritable(const std::wstring& dir) {
    if (dir.empty()) return false;
    std::wstring probe = dir + L"\\.zw_write_probe_" + std::to_wstring(GetCurrentProcessId());
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    CloseHandle(h);
    return true;
}

}  // namespace

std::wstring ConfigManager::GetExePath() {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, len);
}

std::wstring ConfigManager::GetExeDirectory() {
    std::wstring path = GetExePath();
    size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) {
        return L".";
    }
    return path.substr(0, pos);
}

std::wstring ConfigManager::GetDataDirectory() {
    static std::wstring cachedDir;
    if (!cachedDir.empty()) {
        return cachedDir;
    }

    std::wstring exeDir = GetExeDirectory();
    if (IsDirectoryWritable(exeDir)) {
        cachedDir = exeDir;
        return cachedDir;
    }

    // Read-only install directory (e.g. Program Files): store configs in %LOCALAPPDATA%\ZeroWall
    PWSTR localApp = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localApp)) && localApp) {
        std::wstring base = std::wstring(localApp) + L"\\ZeroWall";
        CoTaskMemFree(localApp);
        CreateDirectoryW(base.c_str(), nullptr);
        cachedDir = base;
        return cachedDir;
    }
    cachedDir = exeDir;
    return cachedDir;
}

std::wstring ConfigManager::GetIniPath() {
    return GetDataDirectory() + L"\\ZeroWall.ini";
}

AppConfig ConfigManager::Load() {
    AppConfig cfg;
    std::wstring ini = GetIniPath();

    wchar_t videoBuf[32768]{};
    GetPrivateProfileStringW(kIniSection, L"VideoPath", L"", videoBuf,
                             static_cast<DWORD>(std::size(videoBuf)), ini.c_str());
    cfg.videoPath = videoBuf;

    cfg.pauseOnFullscreen = GetPrivateProfileIntW(kIniSection, L"PauseOnFullscreen", 1, ini.c_str()) != 0;
    cfg.pauseOnBattery = GetPrivateProfileIntW(kIniSection, L"PauseOnBattery", 0, ini.c_str()) != 0;
    cfg.webInteractive = GetPrivateProfileIntW(kIniSection, L"WebInteractive", 1, ini.c_str()) != 0;
    cfg.fillScreen = GetPrivateProfileIntW(kIniSection, L"FillScreen", 1, ini.c_str()) != 0;
    int savedScale = static_cast<int>(GetPrivateProfileIntW(kIniSection, L"ScaleMode", -1, ini.c_str()));
    if (savedScale >= 0 && savedScale <= 2) {
        cfg.scaleMode = savedScale;
        cfg.fillScreen = (savedScale == 0);
    } else {
        cfg.scaleMode = cfg.fillScreen ? 0 : 1;
    }
    cfg.renderHeight = static_cast<int>(GetPrivateProfileIntW(kIniSection, L"RenderHeight", 0, ini.c_str()));
    if (cfg.renderHeight != 0 && cfg.renderHeight != 720 && cfg.renderHeight != 1080 && cfg.renderHeight != 1440) {
        cfg.renderHeight = 0;
    }
    cfg.displayMode = static_cast<int>(GetPrivateProfileIntW(kIniSection, L"DisplayMode", 0, ini.c_str()));
    if (cfg.displayMode < -1 || cfg.displayMode > 16) {
        cfg.displayMode = 0;
    }
    cfg.maxFps = static_cast<int>(GetPrivateProfileIntW(kIniSection, L"MaxFps", 24, ini.c_str()));
    if (cfg.maxFps != 0 && cfg.maxFps != 15 && cfg.maxFps != 24 && cfg.maxFps != 30) {
        cfg.maxFps = 24;
    }
    cfg.language = static_cast<int>(GetPrivateProfileIntW(kIniSection, L"Language", 0, ini.c_str()));
    if (cfg.language != 0 && cfg.language != 1) {
        cfg.language = 0;
    }
    SetAppLanguage(cfg.language);
    cfg.autoStart = IsAutoStartEnabled();

    int libCount = static_cast<int>(GetPrivateProfileIntW(kLibrarySection, L"Count", 0, ini.c_str()));
    if (libCount > 0 && libCount <= 256) {
        cfg.libraryPaths.reserve(static_cast<size_t>(libCount));
        for (int i = 0; i < libCount; ++i) {
            std::wstring key = L"Path" + std::to_wstring(i);
            wchar_t pbuf[32768]{};
            GetPrivateProfileStringW(kLibrarySection, key.c_str(), L"", pbuf,
                                     static_cast<DWORD>(std::size(pbuf)), ini.c_str());
            if (pbuf[0] != L'\0') {
                EnsureInLibrary(cfg, pbuf);
            }
        }
    }
    if (!cfg.videoPath.empty()) {
        EnsureInLibrary(cfg, cfg.videoPath);
    }

    return cfg;
}

void ConfigManager::EnsureInLibrary(AppConfig& cfg, const std::wstring& path) {
    if (path.empty()) return;
    for (const auto& existing : cfg.libraryPaths) {
        if (_wcsicmp(existing.c_str(), path.c_str()) == 0) {
            return;
        }
    }
    cfg.libraryPaths.push_back(path);
}

void ConfigManager::RemoveFromLibrary(AppConfig& cfg, const std::wstring& path) {
    for (auto it = cfg.libraryPaths.begin(); it != cfg.libraryPaths.end(); ++it) {
        if (_wcsicmp(it->c_str(), path.c_str()) == 0) {
            cfg.libraryPaths.erase(it);
            return;
        }
    }
}

void ConfigManager::Save(const AppConfig& cfg) {
    std::wstring ini = GetIniPath();
    WritePrivateProfileStringW(kIniSection, L"VideoPath", cfg.videoPath.c_str(), ini.c_str());
    WritePrivateProfileStringW(kIniSection, L"PauseOnFullscreen", cfg.pauseOnFullscreen ? L"1" : L"0", ini.c_str());
    WritePrivateProfileStringW(kIniSection, L"PauseOnBattery", cfg.pauseOnBattery ? L"1" : L"0", ini.c_str());
    WritePrivateProfileStringW(kIniSection, L"WebInteractive", cfg.webInteractive ? L"1" : L"0", ini.c_str());
    WritePrivateProfileStringW(kIniSection, L"FillScreen", (cfg.scaleMode == 0) ? L"1" : L"0", ini.c_str());
    WritePrivateProfileStringW(kIniSection, L"ScaleMode", std::to_wstring(cfg.scaleMode).c_str(), ini.c_str());
    WritePrivateProfileStringW(kIniSection, L"RenderHeight", std::to_wstring(cfg.renderHeight).c_str(), ini.c_str());
    WritePrivateProfileStringW(kIniSection, L"DisplayMode", std::to_wstring(cfg.displayMode).c_str(), ini.c_str());
    WritePrivateProfileStringW(kIniSection, L"MaxFps", std::to_wstring(cfg.maxFps).c_str(), ini.c_str());
    WritePrivateProfileStringW(kIniSection, L"Language", std::to_wstring(cfg.language).c_str(), ini.c_str());

    WritePrivateProfileStringW(kLibrarySection, nullptr, nullptr, ini.c_str());
    WritePrivateProfileStringW(kLibrarySection, L"Count",
                               std::to_wstring(cfg.libraryPaths.size()).c_str(), ini.c_str());
    for (size_t i = 0; i < cfg.libraryPaths.size(); ++i) {
        std::wstring key = L"Path" + std::to_wstring(i);
        WritePrivateProfileStringW(kLibrarySection, key.c_str(), cfg.libraryPaths[i].c_str(), ini.c_str());
    }
}

bool ConfigManager::IsAutoStartEnabled() {
    return IsScheduledTaskEnabled() || IsRegistryRunEnabled();
}

bool ConfigManager::SetAutoStartEnabled(bool enable) {
    if (enable) {
        DeleteScheduledTaskByName(kLegacyTaskName);
        std::wstring exePath = GetExePath();
        std::wstring workDir = GetExeDirectory();
        if (CreateZeroDelayLogonTask(exePath, workDir)) {
            // Remove duplicate HKCU\Run entry so Task Scheduler handles 0-delay logon cleanly
            SetRegistryRunEnabled(false, exePath);
            return true;
        }
        return SetRegistryRunEnabled(true, exePath);
    }
    DeleteScheduledTask();
    return SetRegistryRunEnabled(false, L"");
}
