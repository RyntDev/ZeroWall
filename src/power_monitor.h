#pragma once

#include <windows.h>

class PowerMonitor {
public:
    static bool IsDesktopOccluded(HWND ignoreHwnd, const RECT& monitorRect);
    static bool IsOnBattery();
};

