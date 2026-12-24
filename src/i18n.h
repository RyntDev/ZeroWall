#pragma once

#include <atomic>

enum class AppLanguage : int {
    English = 0,     // Default
    Indonesian = 1,
};

inline std::atomic<int>& AppLanguageStorage() {
    static std::atomic<int> lang{static_cast<int>(AppLanguage::English)};
    return lang;
}

inline AppLanguage GetAppLanguage() {
    return static_cast<AppLanguage>(AppLanguageStorage().load(std::memory_order_acquire));
}

inline void SetAppLanguage(AppLanguage lang) {
    int v = (lang == AppLanguage::Indonesian) ? 1 : 0;
    AppLanguageStorage().store(v, std::memory_order_release);
}

inline void SetAppLanguage(int langCode) {
    SetAppLanguage(langCode == 1 ? AppLanguage::Indonesian : AppLanguage::English);
}

inline bool IsIndonesian() {
    return GetAppLanguage() == AppLanguage::Indonesian;
}

inline const wchar_t* Tr(const wchar_t* en, const wchar_t* id) {
    return IsIndonesian() ? id : en;
}

