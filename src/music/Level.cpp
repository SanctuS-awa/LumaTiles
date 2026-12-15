#include "Level.h"
#include <windows.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace luma {
namespace level_detail {
bool playerPath(std::wstring_view path) {
    auto sep = path.find_last_of(L"\\/");
    if (sep != path.npos) path.remove_prefix(sep + 1);
    for (std::wstring_view name : {L"cloudmusic.exe", L"cloudmusic3.exe",
                                   L"neteasecloudmusic.exe", L"网易云音乐.exe"}) {
        if (name.size() == path.size() &&
            CompareStringOrdinal(path.data(), int(path.size()), name.data(), int(name.size()), TRUE) == CSTR_EQUAL)
            return true;
    }
    return false;
}

float normalized(float peak) {
    return std::isfinite(peak) && peak >= 0.f ? std::min(peak, 1.f) : -1.f;
}

void Meter::push(float peak,int64_t now) {
    peak=normalized(peak);
    if(peak<0.f){*this={};return;}
    // Peak queries can coincide with several SMTC events. Scroll only once
    // per sample and discard history after an interruption.
    if(last && now-last<38)return;
    if(now-last>240)*this={};
    const auto elapsed=now-last;
    last=now;
    float target=0.f;
    if(peak>.00002f){
        // The same song can arrive at wildly different mixer gains. Center
        // the response on its recent dB level and track the mean deviation
        // so compressed and quiet passages still show their actual accents.
        const float db=20.f*std::log10(peak);
        if(!lastSignal)centerDb=db-2.f;
        lastSignal=now;
        const float delta=db-centerDb;
        // Compressed choruses can fluctuate by only a few tenths of a dB.
        // Keep their accents legible but cap gain for near-constant tones.
        const float width=std::max(.46f,1.05f*spreadDb);
        const float center=.44f+.12f*std::clamp((db+60.f)/60.f,0.f,1.f);
        const float gate=std::clamp((db+94.f)/28.f,0.f,1.f);
        target=gate*(center+.43f*std::tanh(delta/width));
        // Slow (~0.7 s) gain adaptation. Bound the effect of sudden mixer
        // changes and very deep troughs on the next few seconds of music.
        const float follow=1.f-std::exp(-float(elapsed)/700.f);
        const float step=std::clamp(delta,-12.f,12.f);
        centerDb=db-step*(1.f-follow);
        spreadDb+=(std::abs(step)-spreadDb)*follow;
    }else if(!lastSignal||now-lastSignal>=90){
        *this={};
        return;
    }
    const float previous=levels.back();
    const float value=previous+(target-previous)*(target>previous?.97f:.76f);
    std::move(levels.begin()+1,levels.end(),levels.begin());
    levels.back()=value<.015f?0.f:std::round(value*64.f)/64.f;
}
}

namespace {
using Microsoft::WRL::ComPtr;
struct Meter {
    ComPtr<IAudioMeterInformation> peak;
    ComPtr<ISimpleAudioVolume> volume;
    bool muted() const {
        BOOL mute = FALSE;
        float gain = 1.f;
        return volume && ((SUCCEEDED(volume->GetMute(&mute)) && mute) ||
                          (SUCCEEDED(volume->GetMasterVolume(&gain)) && gain == 0.f));
    }
};
using Meters = std::vector<Meter>;

bool isPlayer(IAudioSessionControl* session) {
    AudioSessionState state{};
    // An inactive session can be the same stream waiting for network data.
    if (FAILED(session->GetState(&state)) || state == AudioSessionStateExpired) return false;
    ComPtr<IAudioSessionControl2> info;
    DWORD pid = 0;
    // S_OK excludes AUDCLNT_S_NO_SINGLE_PROCESS, which is a shared session.
    if (FAILED(session->QueryInterface(IID_PPV_ARGS(&info))) ||
        info->GetProcessId(&pid) != S_OK || !pid) return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    wchar_t image[2048];
    DWORD length = ARRAYSIZE(image);
    bool match = QueryFullProcessImageNameW(process, 0, image, &length) &&
                 level_detail::playerPath({image, length});
    CloseHandle(process);
    return match;
}

void findMeters(Meters& meters) {
    meters.clear();
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IMMDeviceCollection> outputs;
    UINT count = 0;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) ||
        FAILED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &outputs)) ||
        FAILED(outputs->GetCount(&count))) return;
    // Also find NetEase when it is routed to a non-default output. Only query
    // IAudioMeterInformation on the matched session, never on an endpoint.
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        ComPtr<IAudioSessionManager2> manager;
        ComPtr<IAudioSessionEnumerator> sessions;
        int total = 0;
        if (FAILED(outputs->Item(i, &device)) ||
            FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                    reinterpret_cast<void**>(manager.GetAddressOf()))) ||
            FAILED(manager->GetSessionEnumerator(&sessions)) || FAILED(sessions->GetCount(&total))) continue;
        for (int j = 0; j < total; ++j) {
            ComPtr<IAudioSessionControl> session;
            Meter meter;
            if (SUCCEEDED(sessions->GetSession(j, &session)) && isPlayer(session.Get()) &&
                SUCCEEDED(session.As(&meter.peak))) {
                session.As(&meter.volume);
                meters.push_back(std::move(meter));
            }
        }
    }
}
}

// Core Audio enumeration may block during device changes. The consumer
// submits coalesced requests and reads the most recent result.
struct Level::Worker {
    std::mutex mutex;
    std::condition_variable wake;
    bool stop = false, enabled = false, request = false;
    unsigned generation = 0;
    float value = -1.f;
    ULONGLONG sampled = 0;
    std::thread thread{[this] {
        if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
        try { run(); } catch (...) { /* level is optional */ }
        CoUninitialize();
    }};

    ~Worker() {
        {
            std::lock_guard lock(mutex);
            stop = true;
        }
        wake.notify_one();
        thread.join();
    }

    void run() {
        Meters meters;
        ULONGLONG rescan = 0;
        unsigned seen = 0;
        for (;;) {
            std::unique_lock lock(mutex);
            wake.wait(lock, [&] { return request || stop; });
            if (stop) return;
            request = false;
            bool active = enabled;
            bool reset = seen != generation;
            seen = generation;
            lock.unlock();
            if (reset || !active) {
                meters.clear();
                rescan = 0;
            }
            if (!active) continue;
            if (GetTickCount64() >= rescan) {
                findMeters(meters);
                rescan = GetTickCount64() + (meters.empty() ? 1500 : 5000);
                lock.lock();
                if (stop || generation != seen) continue;
                lock.unlock();
            }
            float result = -1.f;
            bool muted = false;
            for (auto& meter : meters) {
                float peak = 0;
                if (SUCCEEDED(meter.peak->GetPeakValue(&peak))) {
                    if (peak == 0 && meter.muted()) muted = true;
                    result = std::max(result, level_detail::normalized(peak));
                } else rescan = std::min(rescan, GetTickCount64() + 500);
            }
            if (result == 0 && muted) result = -1.f;
            if (result == 0) rescan = std::min(rescan, GetTickCount64() + 750);
            lock.lock();
            if (generation == seen) {
                value = result;
                sampled = GetTickCount64();
            }
        }
    }
};

Level::Level() = default;
Level::~Level() = default;

float Level::sample(bool active) {
    if (!worker) {
        if (!active) return -1.f;
        try { worker = std::make_unique<Worker>(); }
        catch (...) { return -1.f; }
    }
    std::lock_guard lock(worker->mutex);
    if (!active) {
        if (!worker->enabled) return -1.f;
        ++worker->generation;
        worker->value = -1.f;
    }
    worker->enabled = active;
    worker->request = true;
    worker->wake.notify_one();
    return GetTickCount64() - worker->sampled < 250 ? worker->value : -1.f;
}
}
