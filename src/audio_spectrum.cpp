#include "audio_spectrum.h"

#include <audioclient.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr int kFftSize = 256;
constexpr float kPi = 3.14159265358979323846f;
constexpr GUID kSubtypeIeeeFloat = {
    0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

// In-place radix-2 Cooley-Tukey FFT (256 samples -> ~0.02 ms on modern CPU)
void ComputeFft256(float* re, float* im) {
    // Bit-reversal permutation
    int j = 0;
    for (int i = 1; i < kFftSize; ++i) {
        int bit = kFftSize >> 1;
        while (j & bit) {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }

    for (int len = 2; len <= kFftSize; len <<= 1) {
        const float ang = -2.0f * kPi / static_cast<float>(len);
        const float wLenRe = std::cos(ang);
        const float wLenIm = std::sin(ang);
        const int half = len >> 1;
        for (int i = 0; i < kFftSize; i += len) {
            float wRe = 1.0f;
            float wIm = 0.0f;
            for (int k = 0; k < half; ++k) {
                const int u = i + k;
                const int v = u + half;
                const float tRe = re[v] * wRe - im[v] * wIm;
                const float tIm = re[v] * wIm + im[v] * wRe;
                re[v] = re[u] - tRe;
                im[v] = im[u] - tIm;
                re[u] += tRe;
                im[u] += tIm;
                const float nextRe = wRe * wLenRe - wIm * wLenIm;
                wIm = wRe * wLenIm + wIm * wLenRe;
                wRe = nextRe;
            }
        }
    }
}

} // namespace

AudioSpectrum::~AudioSpectrum() { Shutdown(); }

void AudioSpectrum::Shutdown() { SetActive(false); }

void AudioSpectrum::SetActive(bool active) {
    bool cur = m_active.load(std::memory_order_relaxed);
    if (active == cur)
        return;

    if (active) {
        m_stopReq.store(false, std::memory_order_relaxed);
        m_active.store(true, std::memory_order_relaxed);
        m_thread = std::thread(&AudioSpectrum::CaptureLoop, this);
    } else {
        m_stopReq.store(true, std::memory_order_relaxed);
        if (m_thread.joinable()) {
            m_thread.join();
        }
        m_active.store(false, std::memory_order_relaxed);
        m_visualActive.store(false, std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(m_mutex);
        m_bands.fill(0.0f);
        m_agcPeak = 0.25f;
    }
}

bool AudioSpectrum::CopyBands(std::array<float, kBandCount>& outBands) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    outBands = m_bands;
    return m_visualActive.load(std::memory_order_relaxed);
}

bool AudioSpectrum::HasVisualActivity() const {
    return m_visualActive.load(std::memory_order_relaxed);
}

void AudioSpectrum::ProcessFftLocked(const float* samples, int sampleRate) {
    float re[kFftSize]{};
    float im[kFftSize]{};

    // Apply Hann window to eliminate spectral leakage
    for (int i = 0; i < kFftSize; ++i) {
        const float w = 0.5f * (1.0f - std::cos(2.0f * kPi * static_cast<float>(i) /
                                                static_cast<float>(kFftSize - 1)));
        re[i] = samples[i] * w;
        im[i] = 0.0f;
    }

    ComputeFft256(re, im);

    float mag[kFftSize / 2]{};
    for (int k = 1; k < kFftSize / 2; ++k) {
        mag[k] = std::sqrt(re[k] * re[k] + im[k] * im[k]) / (static_cast<float>(kFftSize) * 0.28f);
    }

    const float sr = (sampleRate > 8000) ? static_cast<float>(sampleRate) : 48000.0f;
    const float binHz = sr / static_cast<float>(kFftSize);
    constexpr float kMinHz = 55.0f;
    const float maxHz = std::min(13500.0f, sr * 0.44f);
    const float ratio = maxHz / kMinHz;

    float rawBands[kBandCount]{};
    float frameMax = 0.0f;
    for (int b = 0; b < kBandCount; ++b) {
        const float f0 = kMinHz * std::pow(ratio, static_cast<float>(b) / static_cast<float>(kBandCount));
        const float f1 = kMinHz * std::pow(ratio, static_cast<float>(b + 1) / static_cast<float>(kBandCount));
        int k0 = std::clamp(static_cast<int>(std::floor(f0 / binHz)), 1, kFftSize / 2 - 1);
        int k1 = std::clamp(static_cast<int>(std::ceil(f1 / binHz)), k0, kFftSize / 2 - 1);

        float sum = 0.0f;
        float peak = 0.0f;
        int cnt = 0;
        for (int k = k0; k <= k1; ++k) {
            sum += mag[k];
            peak = std::max(peak, mag[k]);
            ++cnt;
        }
        float val = (cnt > 0) ? (0.45f * (sum / static_cast<float>(cnt)) + 0.55f * peak) : 0.0f;
        // Subtle treble tilt so guitars, vocals & hi-hats dance as visibly as kick drums
        float tilt = 1.0f + 1.35f * (static_cast<float>(b) / static_cast<float>(kBandCount - 1));
        val *= tilt;
        rawBands[b] = val;
        frameMax = std::max(frameMax, val);
    }

    // Gentle auto-gain control so both soft acoustic songs and loud tracks look vibrant
    if (frameMax > 0.012f) {
        m_agcPeak = std::max(0.14f, m_agcPeak * 0.965f + frameMax * 0.035f);
        if (frameMax > m_agcPeak) {
            m_agcPeak = m_agcPeak * 0.6f + frameMax * 0.4f;
        }
    } else {
        m_agcPeak = std::max(0.18f, m_agcPeak * 0.985f);
    }

    float maxBar = 0.0f;
    for (int b = 0; b < kBandCount; ++b) {
        // Compress slightly with sqrt for musical visual dynamics
        float norm = std::clamp(rawBands[b] / std::max(0.14f, m_agcPeak * 1.12f), 0.0f, 1.0f);
        float target = (norm > 0.025f) ? std::pow(norm, 0.72f) : 0.0f;

        // Smooth neighbor blending for organic wave shape
        float prev = m_bands[b];
        float next = (target > prev) ? (prev + (target - prev) * 0.62f)
                                     : (prev * 0.80f + target * 0.20f);
        if (next < 0.012f)
            next = 0.0f;
        m_bands[b] = next;
        maxBar = std::max(maxBar, next);
    }
    m_visualActive.store(maxBar > 0.015f, std::memory_order_relaxed);
}

void AudioSpectrum::CaptureLoop() {
    HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(coHr);

    float ring[kFftSize]{};
    int ringPos = 0;

    while (!m_stopReq.load(std::memory_order_relaxed)) {
        IMMDeviceEnumerator* enumerator = nullptr;
        IMMDevice* device = nullptr;
        IAudioClient* audioClient = nullptr;
        IAudioCaptureClient* captureClient = nullptr;
        WAVEFORMATEX* mixFmt = nullptr;

        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      __uuidof(IMMDeviceEnumerator),
                                      reinterpret_cast<void**>(&enumerator));
        if (SUCCEEDED(hr) && enumerator) {
            hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        }
        if (SUCCEEDED(hr) && device) {
            hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                  reinterpret_cast<void**>(&audioClient));
        }
        if (SUCCEEDED(hr) && audioClient) {
            hr = audioClient->GetMixFormat(&mixFmt);
        }

        bool isFloat = false;
        int channels = 2;
        int sampleRate = 48000;
        if (SUCCEEDED(hr) && mixFmt) {
            channels = std::max<int>(1, mixFmt->nChannels);
            sampleRate = static_cast<int>(mixFmt->nSamplesPerSec);
            if (mixFmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
                isFloat = true;
            } else if (mixFmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
                       mixFmt->cbSize >= 22) {
                const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mixFmt);
                isFloat = (IsEqualGUID(ext->SubFormat, kSubtypeIeeeFloat) != FALSE);
            }
            constexpr REFERENCE_TIME kBufDur = 400000; // 40 ms
            hr = audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                         AUDCLNT_STREAMFLAGS_LOOPBACK,
                                         kBufDur, 0, mixFmt, nullptr);
        }
        if (SUCCEEDED(hr) && audioClient) {
            hr = audioClient->GetService(__uuidof(IAudioCaptureClient),
                                         reinterpret_cast<void**>(&captureClient));
        }
        if (SUCCEEDED(hr) && audioClient && captureClient) {
            hr = audioClient->Start();
        }

        if (SUCCEEDED(hr) && captureClient) {
            ULONGLONG lastAudioTick = GetTickCount64();
            while (!m_stopReq.load(std::memory_order_relaxed)) {
                UINT32 packetFrames = 0;
                hr = captureClient->GetNextPacketSize(&packetFrames);
                if (FAILED(hr)) {
                    break; // Default audio device changed -> reconnect cleanly
                }

                bool gotSound = false;
                while (packetFrames > 0) {
                    BYTE* data = nullptr;
                    UINT32 numFrames = 0;
                    DWORD flags = 0;
                    hr = captureClient->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr);
                    if (FAILED(hr))
                        break;

                    const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !data;
                    if (!silent && numFrames > 0) {
                        if (isFloat) {
                            const auto* fdata = reinterpret_cast<const float*>(data);
                            for (UINT32 f = 0; f < numFrames; ++f) {
                                float mono = 0.0f;
                                for (int c = 0; c < channels; ++c) {
                                    mono += fdata[f * channels + c];
                                }
                                mono /= static_cast<float>(channels);
                                if (std::fabs(mono) > 0.0008f)
                                    gotSound = true;
                                ring[ringPos] = mono;
                                ringPos = (ringPos + 1) & (kFftSize - 1);
                            }
                        } else if (mixFmt && mixFmt->wBitsPerSample == 16) {
                            const auto* sdata = reinterpret_cast<const int16_t*>(data);
                            for (UINT32 f = 0; f < numFrames; ++f) {
                                float mono = 0.0f;
                                for (int c = 0; c < channels; ++c) {
                                    mono += static_cast<float>(sdata[f * channels + c]) / 32768.0f;
                                }
                                mono /= static_cast<float>(channels);
                                if (std::fabs(mono) > 0.0008f)
                                    gotSound = true;
                                ring[ringPos] = mono;
                                ringPos = (ringPos + 1) & (kFftSize - 1);
                            }
                        }
                    }

                    captureClient->ReleaseBuffer(numFrames);
                    hr = captureClient->GetNextPacketSize(&packetFrames);
                    if (FAILED(hr))
                        break;
                }

                if (FAILED(hr))
                    break;

                if (gotSound) {
                    lastAudioTick = GetTickCount64();
                    float ordered[kFftSize]{};
                    for (int i = 0; i < kFftSize; ++i) {
                        ordered[i] = ring[(ringPos + i) & (kFftSize - 1)];
                    }
                    std::lock_guard<std::mutex> lock(m_mutex);
                    ProcessFftLocked(ordered, sampleRate);
                } else {
                    // Decay smoothly to 0 when silent
                    if (m_visualActive.load(std::memory_order_relaxed)) {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        float maxBar = 0.0f;
                        for (int b = 0; b < kBandCount; ++b) {
                            m_bands[b] *= 0.78f;
                            if (m_bands[b] < 0.012f)
                                m_bands[b] = 0.0f;
                            maxBar = std::max(maxBar, m_bands[b]);
                        }
                        m_visualActive.store(maxBar > 0.015f, std::memory_order_relaxed);
                    }
                    // Sleep slightly longer when deeply silent to save CPU
                    const ULONGLONG silentMs = GetTickCount64() - lastAudioTick;
                    Sleep(silentMs > 1200ULL ? 65 : 22);
                    continue;
                }

                Sleep(20);
            }
            audioClient->Stop();
        }

        if (mixFmt)
            CoTaskMemFree(mixFmt);
        if (captureClient)
            captureClient->Release();
        if (audioClient)
            audioClient->Release();
        if (device)
            device->Release();
        if (enumerator)
            enumerator->Release();

        if (!m_stopReq.load(std::memory_order_relaxed)) {
            Sleep(400); // Retry cleanly if audio device changed
        }
    }

    if (needUninit) {
        CoUninitialize();
    }
}