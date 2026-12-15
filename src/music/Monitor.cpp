#include "Monitor.h"
#include "Level.h"
#include <windows.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace luma {
namespace monitor_detail {
bool isNetease(std::wstring_view app) {
    std::wstring id(app);
    for (auto& c : id) if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
    // Store editions can identify themselves with only their package family.
    if (id.starts_with(L"1f8b0f94.122165ae053f_")) return true;
    std::erase_if(id, [](wchar_t c){return c == L' ' || c == L'-' || c == L'_';});
    return id.find(L"cloudmusic") != id.npos || id.find(L"netease.music") != id.npos
        || id.find(L"neteasemusic") != id.npos
        || id.find(L"网易云音乐") != id.npos;
}

int64_t Clock::at(int64_t now) const {
    if (buffering()) return anchor;
    auto pos = anchor + static_cast<int64_t>(std::max<int64_t>(0, now - tick) * rate);
    return duration > 0 ? std::min(pos, duration) : pos;
}

// Used only for estimated NetEase progress. A release of the audio session
// or sustained digital zero can accompany a stall without an SMTC event.
void Clock::output(float peak, int64_t now) {
    if (!estimated || repeated || !rate) return;
    if (peak >= 0.f) lastValidLevel = now;
    if (peak == 0.f) {
        if (silentSince < 0) {
            silentSince = now;
            silentPosition = at(now);
        }
        if (!audioHold && now - silentSince >= 140) {
            // Drop the debounce interval too, so short stalls don't add up.
            anchor = silentPosition;
            tick = now;
            audioHold = true;
        }
        return;
    }
    // A missing meter during endpoint discovery is neither silence nor proof
    // of recovery. Bound the hold if the audio device disappears entirely.
    if (peak < 0 && audioHold && now - lastValidLevel < 750) return;
    silentSince = -1;
    if (audioHold) {
        tick = now;
        audioHold = false;
    }
}

void Clock::seek(int64_t target, int64_t now, int64_t utc) {
    anchor = std::max<int64_t>(0, duration > 0 ? std::min(duration, target) : target);
    tick = now;
    ignoreBefore = utc;
    repeated = audioHold = false;
    silentSince = -1;
    estimated = true; // until the player's first new timeline sample
}

void Clock::sync(Report sample, bool songChanged, double playbackRate,
                 int64_t now, int64_t utc) {
    bool valid = sample.position >= 0 && (sample.position > 0 || sample.duration > 0 ||
                  (sample.updated > 0 && previous.position > 0))
              && (sample.duration <= 0 || sample.position <= sample.duration);
    bool resumed = !songChanged && !rate && playbackRate > 0;
    bool advancing = !songChanged && rate > 0 && playbackRate > 0;
    anchor = songChanged ? 0 : at(now);
    tick = now;
    rate = playbackRate;
    if (songChanged) {
        estimated = true;
        duration = 0;
        ignoreBefore = 0;
        lastMovement = now;
    }
    // Ignore out-of-order notifications including a delayed pre-seek report.
    if (sample.updated && (sample.updated < ignoreBefore ||
        (previous.updated <= utc + 1000 && sample.updated < previous.updated))) valid = false;
    // Polling a cached report is normal. Only a new timestamp at the same
    // nonzero position is an explicit report that playback has not advanced.
    // Some players have no timeline at all and continuously report zero.
    bool moved = sample.position != previous.position;
    bool initial = previous.updated == 0 && previous.duration == 0 && previous.position == 0;
    bool zeroOnly = sample.position == 0 && sample.duration == 0;
    bool fresh = moved || initial || (songChanged && sample.updated != previous.updated)
                 || (ignoreBefore && sample.updated >= ignoreBefore);
    if (!advancing || (valid && fresh)) {
        repeated = audioHold = false;
        silentSince = -1;
    }
    if (valid && !fresh && !ignoreBefore && sample.updated > previous.updated &&
        sample.position > 0 && !songChanged && !resumed &&
        (!playbackRate || (advancing && now - lastMovement >= 120))) {
        anchor = sample.position;
        repeated = advancing;
        audioHold = false;
        silentSince = -1;
        lastMovement = now;
    }
    if (valid && fresh) {
        auto age = utc - sample.updated;
        // A paused session may be resumed without a new timeline. Never add
        // hours of wall time after a suspended player or an invalid timestamp.
        bool timed = sample.updated > 0 && age >= -1000 && age <= 60000;
        bool inSong = sample.updated > 0 && age > 60000 && age < 3600000 &&
                      age * rate < sample.duration - sample.position;
        anchor = sample.position;
        if ((timed || inSong) && age > 0 && !(resumed && age > 1500))
            anchor += static_cast<int64_t>(age * rate);
        estimated = zeroOnly || !timed || (resumed && age > 1500);
        if (sample.duration > 0) duration = sample.duration;
        lastMovement = now;
        ignoreBefore = 0;
    } else if (valid && sample.duration > 0 && sample.duration != previous.duration) {
        duration = std::max<int64_t>(0, sample.duration);
    }
    if (!valid || (rate && !fresh && (now - lastMovement > 15000 || resumed ||
        (!sample.position && now - lastMovement > 350)))) estimated = true;
    if (valid) previous = sample;
}
}

namespace {
using namespace std::chrono_literals;
using namespace winrt::Windows::Media::Control;
using Manager = GlobalSystemMediaTransportControlsSessionManager;
using Session = GlobalSystemMediaTransportControlsSession;
using Status = GlobalSystemMediaTransportControlsSessionPlaybackStatus;
using monitor_detail::Clock;
using monitor_detail::Report;
using monitor_detail::isNetease;

int64_t ticks() {
    return static_cast<int64_t>(GetTickCount64());
}

template<class T> auto finish(T const& op, std::chrono::milliseconds limit=1200ms) {
    if (op.wait_for(limit) == winrt::Windows::Foundation::AsyncStatus::Started) {
        op.Cancel();
        throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
    }
    return op.GetResults();
}

std::shared_ptr<const Bytes> coverArt(GlobalSystemMediaTransportControlsSessionMediaProperties const& props) {
    using namespace winrt::Windows::Storage::Streams;
    try {
        auto thumbnail = props.Thumbnail();
        if (!thumbnail) return {};
        auto stream = finish(thumbnail.OpenReadAsync(), 220ms);
        if (!stream) return {};
        auto length = stream.Size();
        if (!length || length > 8 * 1024 * 1024) return {};
        DataReader reader(stream);
        if (finish(reader.LoadAsync(static_cast<uint32_t>(length)), 220ms) != length) return {};
        auto bytes = std::make_shared<Bytes>(static_cast<size_t>(length));
        reader.ReadBytes(*bytes);
        return bytes;
    } catch (winrt::hresult_error const&) { return {}; }
}

Session pick(Manager const& manager, bool neteaseOnly, bool syntheticOnly) {
    Session best{nullptr};
    for (auto const& session : manager.GetSessions()) {
        try {
            auto id = session.SourceAppUserModelId();
            if (syntheticOnly) {
                if (id == L"LumaMusic.QA.Synthetic" || std::wstring_view(id).ends_with(L"fake_player.exe")) return session;
                continue;
            }
            if (!isNetease(id)) continue;
            auto status = session.GetPlaybackInfo().PlaybackStatus();
            if (status == Status::Playing) return session;
            if (status != Status::Closed && (!best || status == Status::Paused)) best = session;
        } catch (winrt::hresult_error const&) { /* player closed during enumeration */ }
    }
    if (syntheticOnly) return nullptr;
    auto active = manager.GetCurrentSession();
    if (active && isNetease(active.SourceAppUserModelId()) &&
        active.GetPlaybackInfo().PlaybackStatus() == Status::Playing) return active;
    if (best || neteaseOnly) return best;
    return active;
}

void control(Session const& session, Command cmd) {
    try {
        auto info = session.GetPlaybackInfo();
        auto buttons = info.Controls();
        if (!buttons) return;
        if (cmd == Command::Next && buttons.IsNextEnabled()) finish(session.TrySkipNextAsync());
        if (cmd == Command::Previous && buttons.IsPreviousEnabled()) finish(session.TrySkipPreviousAsync());
        if (cmd == Command::Toggle) {
            if (buttons.IsPlayPauseToggleEnabled()) finish(session.TryTogglePlayPauseAsync());
            else if (info.PlaybackStatus() == Status::Playing) {
                if (buttons.IsPauseEnabled()) finish(session.TryPauseAsync());
            } else if (buttons.IsPlayEnabled()) finish(session.TryPlayAsync());
        }
    } catch (winrt::hresult_error const&) { /* refresh the authoritative state below */ }
}

Report timeline(Session const& session) {
    try {
        auto t = session.GetTimelineProperties();
        if (t) {
            auto end = t.EndTime().count() / 10000;
            if (end <= 0) end = t.MaxSeekTime().count() / 10000;
            return {t.Position().count() / 10000, end,
                    t.LastUpdatedTime().time_since_epoch().count() / 10000};
        }
    } catch (winrt::hresult_error const&) { }
    return {};
}

enum Wake : unsigned { Select = 1, Metadata = 2, Playback = 4, Quit = 8 };
struct Seek { Track song; int64_t position; };

bool applySeek(Session const& session, Clock& clock, int64_t target) {
    try {
        auto t = session.GetTimelineProperties();
        if (t) {
            auto first = t.MinSeekTime().count() / 10000, last = t.MaxSeekTime().count() / 10000;
            if (last > first) target = std::clamp(target, first, last);
        }
        if (target < 0 || target > INT64_MAX / 10000) return false;
        auto sent = winrt::clock::now().time_since_epoch().count() / 10000;
        if (!finish(session.TryChangePlaybackPositionAsync(target * 10000))) return false;
        clock.seek(target, ticks(), sent);
        return true;
    } catch (winrt::hresult_error const&) { return false; }
}

// Event handlers may finish after revocation. They only retain the wake queue,
// never the worker, the UI window or a WinRT session.
struct Queue {
    std::mutex mutex;
    std::condition_variable cv;
    unsigned flags = Select;
    bool neteaseOnly = true;
    std::deque<std::pair<std::wstring,Command>> commands;
    std::optional<Seek> seek;
    void notify(unsigned update) {
        std::lock_guard lock(mutex);
        flags |= update;
        cv.notify_one();
    }
};
}

struct Monitor::Impl {
    std::shared_ptr<Queue> queue;
    std::thread worker;
    std::mutex mutex;
    Track current;
    Clock clock;
    level_detail::Meter meter;
    std::atomic<bool> meterVisible{false};
    bool syntheticOnly = false;
    std::function<void()> notify;
    std::wstring message;

    void publish(Track const& track, Clock const& time, std::wstring text) {
        std::lock_guard lock(mutex);
        if(!track.playing || track.buffering || !track.sameSong(current))meter={};
        current = track;
        if (track.buffering) current.playing = false;
        clock = time;
        message = std::move(text);
        if (notify) notify();
    }

    void listen() {
        auto manager = finish(Manager::RequestAsync());
        if (!manager) throw winrt::hresult_error(E_ACCESSDENIED);
        auto signal = [q=queue](Wake flag) {
            return [q,flag](auto const&, auto const&) { q->notify(flag); };
        };
        auto sessions = manager.SessionsChanged(winrt::auto_revoke, signal(Select));
        auto active = manager.CurrentSessionChanged(winrt::auto_revoke, signal(Select));
        Session selected{nullptr};
        Session::MediaPropertiesChanged_revoker metadata;
        Session::PlaybackInfoChanged_revoker playback;
        Session::TimelinePropertiesChanged_revoker progress;
        Track song;
        Clock time;
        Level output;
        bool watchOutput = false, seekFailed = false, explicitWait = false;
        auto readOutput = [&](int64_t now) {
            const float peak=output.sample(true);
            // Only the estimated clock uses silence to infer buffering. The
            // level display also works when SMTC provides an accurate clock.
            time.output(peak,now);
            std::lock_guard lock(mutex);
            if(meterVisible && !time.buffering())meter.push(peak,now);
            else meter={};
        };
        auto publishProgress = [&] {
            song.durationMs = time.duration;
            song.estimated = time.estimated;
            song.buffering = song.connected && (explicitWait || time.buffering());
            const wchar_t* state = !song.connected ? L"播放器未提供歌名，请播放或切换歌曲" :
                seekFailed ? L"播放器未接受跳转，请在播放器内拖动" :
                song.buffering ? L"缓冲中，歌词已暂停" :
                !song.playing ? L"已暂停" :
                L"播放中";
            publish(song, time, state);
        };
        int64_t refreshAt = 0, selectAt = 0, emptyUntil = 0, pollAt = 0;
        for (;;) {
            std::unique_lock lock(queue->mutex);
            if (selectAt) {
                auto now = ticks();
                int64_t ms = selected ? std::min(pollAt, refreshAt) - now : 2700;
                if (watchOutput) ms = std::min<int64_t>(ms, 45);
                auto delay = std::chrono::milliseconds(std::max<int64_t>(20, std::min(ms, selectAt - now)));
                queue->cv.wait_for(lock, delay, [&]{ return queue->flags != 0; });
            }
            unsigned flags = std::exchange(queue->flags, 0);
            bool only = queue->neteaseOnly;
            decltype(queue->commands) commands;
            commands.swap(queue->commands);
            auto seek = std::exchange(queue->seek, std::nullopt);
            lock.unlock();
            if (flags & Quit) return;
            // Meter-only wakes do not poll WinRT metadata or touch the UI.
            auto now = ticks();
            if (!flags && watchOutput && now < std::min({pollAt, refreshAt, selectAt})) {
                bool held = time.audioHold;
                auto quiet = time.silentSince;
                readOutput(now);
                if (held != time.audioHold || quiet != time.silentSince) publishProgress();
                continue;
            }
            if ((flags & Select) || ticks() >= selectAt) {
                selectAt = ticks() + 3000;
                auto next = pick(manager, only, syntheticOnly);
                if (!next) {
                    metadata.revoke(); playback.revoke(); progress.revoke();
                    selected = nullptr;
                    song = {};
                    time = {};
                    watchOutput = false;
                    output.sample(false);
                    publish({}, {}, only ? L"在网易云播放歌曲，如有「系统媒体控件」选项请开启"
                                         : L"未连接播放器，请开始播放并开启系统媒体控件");
                    continue;
                }
                if (next != selected) {
                    bool different = !selected || song.source != std::wstring_view(next.SourceAppUserModelId());
                    selected = next;
                    metadata = selected.MediaPropertiesChanged(winrt::auto_revoke, signal(Metadata));
                    playback = selected.PlaybackInfoChanged(winrt::auto_revoke, signal(Playback));
                    progress = selected.TimelinePropertiesChanged(winrt::auto_revoke, signal(Playback));
                    if (different) {
                        song = {};
                        time = {};
                        song.source = selected.SourceAppUserModelId();
                        song.netease = isNetease(song.source);
                        emptyUntil = 0;
                    }
                    flags |= Metadata;
                }
            }
            if (!selected) continue;
            for (auto const& [source, cmd] : commands)
                if (source == song.source) control(selected, cmd);
            bool changed = false;
            GlobalSystemMediaTransportControlsSessionMediaProperties artwork{nullptr};
            if ((flags & Metadata) || ticks() >= refreshAt) {
                GlobalSystemMediaTransportControlsSessionMediaProperties props{nullptr};
                try { props = finish(selected.TryGetMediaPropertiesAsync()); }
                catch (winrt::hresult_error const&) { /* retry temporary metadata gaps below */ }
                Track next;
                next.source = song.source;
                next.netease = song.netease;
                if (props) {
                    next.title = props.Title();
                    next.artist = props.Artist();
                    if (next.artist.empty()) next.artist = props.AlbumArtist();
                    next.album = props.AlbumTitle();
                }
                next.connected = !next.title.empty();
                if (next.connected) {
                    // Song tags and artwork can arrive in separate notifications.
                    // A late artist or album does not imply a new playback clock.
                    changed = next.title != song.title ||
                        (!next.artist.empty() && !song.artist.empty() && next.artist != song.artist);
                    if (!changed) {
                        if (next.artist.empty()) next.artist = song.artist;
                        if (next.album.empty()) next.album = song.album;
                        next.cover = song.cover;
                    }
                    if (!next.cover || (flags & Metadata)) artwork = props;
                    song = std::move(next);
                    emptyUntil = 0;
                    refreshAt = ticks() + (song.netease ? 4000 : 10000);
                } else {
                    // Empty tags during a transition should not cause a flash
                    // back to a waiting/demo view or stop the lyric clock.
                    if (!emptyUntil) emptyUntil = ticks() + 1400;
                    if (ticks() >= emptyUntil) {
                        song = std::move(next);
                        time = {};
                    }
                    refreshAt = ticks() + (song.connected ? 200 : 950);
                }
            }
            auto info = selected.GetPlaybackInfo();
            if (!info || info.PlaybackStatus() == Status::Closed) {
                publish({}, {}, L"播放器已关闭，重新播放后将自动连接");
                watchOutput = false;
                output.sample(false);
                pollAt = refreshAt = ticks() + 600;
                continue;
            }
            song.playing = info.PlaybackStatus() == Status::Playing;
            auto buttons = info.Controls();
            song.canToggle = buttons && (buttons.IsPlayPauseToggleEnabled() ||
                             (song.playing ? buttons.IsPauseEnabled() : buttons.IsPlayEnabled()));
            song.canPrev = buttons && buttons.IsPreviousEnabled();
            song.canNext = buttons && buttons.IsNextEnabled();
            song.canSeek = song.connected && buttons && buttons.IsPlaybackPositionEnabled();
            seekFailed = seek && song.canSeek && !emptyUntil && seek->song.sameSong(song) &&
                              !applySeek(selected, time, seek->position);
            auto playbackRate = info.PlaybackRate();
            double rate = playbackRate ? playbackRate.Value() : 1.0;
            if (!(rate >= 0 && rate <= 16)) rate = 1.0;
            explicitWait = (song.playing && rate == 0) || info.PlaybackStatus() == Status::Changing;
            if (song.connected && !emptyUntil) {
                auto sample = timeline(selected);
                time.sync(sample, changed, song.playing ? rate : 0.0, ticks(),
                          winrt::clock::now().time_since_epoch().count() / 10000);
            } else if (song.connected) {
                time.sync({}, false, song.playing ? rate : 0.0, ticks(), 0);
            }
            watchOutput = song.netease && song.connected && song.playing &&
                          !explicitWait && (time.estimated || meterVisible) && !time.repeated;
            if (watchOutput) readOutput(ticks());
            else output.sample(false);
            pollAt = ticks() + (explicitWait || time.repeated ? 160 : song.playing ? 900 : 2400);
            publishProgress();
            if (artwork) {
                auto bytes = coverArt(artwork);
                if (bytes && (!song.cover || *bytes != *song.cover)) {
                    song.cover = std::move(bytes);
                    publishProgress();
                }
            }
        }
    }

    void run() {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (...) {
            publish({}, {}, L"无法初始化媒体接口，请重启应用");
            return;
        }
        for (;;) {
            try {
                listen();
                break;
            } catch (winrt::hresult_error const& e) {
                publish({}, {}, e.code() == E_ACCESSDENIED ? L"Windows 拒绝访问媒体会话，请检查应用权限" :
                               L"系统媒体控件暂不可用，3 秒后自动重连");
            } catch (...) { publish({}, {}, L"媒体接口暂不可用"); }
            std::unique_lock lock(queue->mutex);
            if (queue->cv.wait_for(lock, 3s, [&]{ return queue->flags & Quit; })) break;
        }
        winrt::uninit_apartment();
    }
};

Monitor::Monitor() : impl(std::make_unique<Impl>()) {}
Monitor::~Monitor() { stop(); }
void Monitor::start(bool neteaseOnly, bool syntheticOnly, std::function<void()> notify) {
    if (impl->worker.joinable()) { setNeteaseOnly(neteaseOnly); return; }
    impl->publish({}, {}, L"连接系统媒体会话");
    impl->queue = std::make_shared<Queue>();
    impl->syntheticOnly = syntheticOnly;
    impl->notify = std::move(notify);
    impl->queue->neteaseOnly = neteaseOnly;
    impl->worker = std::thread([this]{impl->run();});
}
void Monitor::setNeteaseOnly(bool only) {
    if (auto q = impl->queue) {
        std::lock_guard lock(q->mutex);
        q->neteaseOnly = only;
        q->flags |= Select;
        q->cv.notify_one();
    }
}
void Monitor::showMeter(bool visible) {
    if(impl->meterVisible.exchange(visible)==visible)return;
    if(!visible){std::lock_guard lock(impl->mutex);impl->meter={};}
    if(impl->queue)impl->queue->notify(Playback);
}
Track Monitor::snapshot() {
    std::lock_guard lock(impl->mutex);
    auto track = impl->current;
    track.levels=impl->meter.levels;
    if (track.connected) track.positionMs = impl->clock.displayedAt(ticks());
    return track;
}
std::wstring Monitor::status() {
    std::lock_guard lock(impl->mutex);
    return impl->message;
}
void Monitor::command(Command cmd) {
    if (auto q = impl->queue) {
        auto track = snapshot();
        if (!track.connected) return;
        std::lock_guard lock(q->mutex);
        if (q->commands.size() >= 4) return;
        q->commands.emplace_back(track.source, cmd);
        q->flags |= Playback;
        q->cv.notify_one();
    }
}
void Monitor::seek(int64_t milliseconds) {
    if (auto q = impl->queue) {
        auto track = snapshot();
        if (!track.connected || !track.canSeek) return;
        milliseconds = std::max<int64_t>(0, milliseconds);
        if (track.durationMs > 0) milliseconds = std::min(milliseconds, track.durationMs);
        std::lock_guard lock(q->mutex);
        q->seek = Seek{std::move(track), milliseconds};
        q->flags |= Playback;
        q->cv.notify_one();
    }
}
void Monitor::stop() {
    impl->meterVisible=false;
    if (!impl->worker.joinable()) return;
    impl->queue->notify(Quit);
    impl->worker.join();
    impl->notify = {};
    impl->queue.reset();
    impl->publish({}, {}, L"监测已停止");
}
}
