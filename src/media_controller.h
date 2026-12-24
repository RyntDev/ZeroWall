#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

enum class MediaBackend : int {
    None = 0,
    Aimp = 1,
    Smtc = 2,
};

struct MediaSnapshot {
    bool hasSession = false;
    bool isPlaying = false;
    MediaBackend backend = MediaBackend::None;
    std::wstring title;
    std::wstring artist;
    std::wstring sourceApp;
    int64_t positionSec = 0;
    int64_t durationSec = 0;
};

class MediaController {
public:
    MediaController() = default;
    ~MediaController();

    MediaController(const MediaController&) = delete;
    MediaController& operator=(const MediaController&) = delete;

    // Enables/disables the lightweight MTA SMTC background poller lazily.
    void SetMonitoringEnabled(bool enabled);

    // Non-blocking snapshot read: queries AIMP shared memory (<0.05ms) + cached MTA SMTC state!
    bool Refresh(MediaSnapshot& outSnap, bool force = false);

    // Controls active player directly (AIMP IPC -> SMTC MTA -> VK_MEDIA_* fallback).
    void TogglePlayPause();
    void NextTrack();
    void PreviousTrack();

    void Shutdown();

private:
    enum class PendingCmd : int {
        None = 0,
        PlayPause = 1,
        Next = 2,
        Prev = 3,
    };

    static bool QueryAimp(MediaSnapshot& outSnap);
    static bool SendAimpCommand(UINT cmdId);
    static void SendMediaVirtualKey(WORD vk);

    void SmtcWorkerLoop();

    std::atomic<bool> m_monitoring{false};
    std::atomic<bool> m_stopReq{false};
    std::atomic<int> m_pendingSmtcCmd{0};
    std::thread m_smtcThread;

    mutable std::mutex m_smtcMutex;
    MediaSnapshot m_smtcSnap{};
    MediaSnapshot m_lastMerged{};
    ULONGLONG m_lastRefreshTick = 0;
};
