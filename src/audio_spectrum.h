#pragma once

#include <windows.h>

#include <array>
#include <atomic>
#include <mutex>
#include <thread>

class AudioSpectrum {
public:
    static constexpr int kBandCount = 36;

    AudioSpectrum() = default;
    ~AudioSpectrum();

    AudioSpectrum(const AudioSpectrum&) = delete;
    AudioSpectrum& operator=(const AudioSpectrum&) = delete;

    // Starts/stops the lightweight WASAPI loopback thread lazily.
    void SetActive(bool active);
    bool IsActive() const { return m_active.load(std::memory_order_relaxed); }

    // Copies smoothed band levels [0..1] into outBands and returns true if audio is visually active.
    bool CopyBands(std::array<float, kBandCount>& outBands) const;

    // True when sound energy or decaying bars are non-zero (drives smart 30fps vs 1fps throttling).
    bool HasVisualActivity() const;

    void Shutdown();

private:
    void CaptureLoop();
    void ProcessFftLocked(const float* samples, int sampleRate);

    std::atomic<bool> m_active{false};
    std::atomic<bool> m_stopReq{false};
    std::atomic<bool> m_visualActive{false};
    std::thread m_thread;

    mutable std::mutex m_mutex;
    std::array<float, kBandCount> m_bands{};
    float m_agcPeak = 0.25f;
};
