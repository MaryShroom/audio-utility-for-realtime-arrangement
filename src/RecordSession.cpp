#include "RecordSession.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cerrno>
#include <pthread.h>
#include <sched.h>

bool RecordSession::beginFileOnly(const std::string& wavPath, unsigned int sampleRate, RecordInput input) {
    stop();
    input_ = input;
    sampleRate_ = sampleRate;
    frames_.store(0, std::memory_order_release);
    overrunFrames_.store(0, std::memory_order_relaxed);
    failed_.store(false, std::memory_order_release);
    peakL_.store(0.0f, std::memory_order_relaxed);
    peakR_.store(0.0f, std::memory_order_relaxed);
    {
        const std::lock_guard<std::mutex> lock(peakMutex_);
        peaks_.clear();
        peaks_.reserve(8192);   // about 90 s at 48 kHz before it grows (the thread may allocate; the audio thread never sees this)
    }
    peakAcc_ = 0.0f;
    peakAccFrames_ = 0;
    if (!wav_.start(wavPath, sampleRate, 2)) return false;
    running_.store(true, std::memory_order_release);
    return true;
}

bool RecordSession::beginFiles(const std::string& wavPath, unsigned int sampleRate, RecordInput input,
                               std::span<const Follower> followers, std::string& error) {
    if (!beginFileOnly(wavPath, sampleRate, input)) {
        error = "Cannot write " + wavPath;
        return false;
    }
    for (const Follower& f : followers) {
        if (f.session == nullptr || f.session == this) continue;
        if (!f.session->beginFileOnly(f.wavPath, sampleRate, f.input)) {
            error = "Cannot write " + f.wavPath;
            stop();   // (also ends the followers begun so far)
            return false;
        }
        followers_.push_back(f.session);
    }
    return true;
}

bool RecordSession::start(const std::string& wavPath, const RecordConfig& config, std::string& error,
                          std::span<const Follower> followers) {
    stop();
    if (isProgramDevice(config.device)) return startProgram(wavPath, config, error, followers);
    CaptureConfig cc;
    cc.deviceName = config.device.empty() ? std::string("default") : config.device;
    cc.sampleRate = config.sampleRate;
    cc.channels = 2;
    // A card opened directly gets a 200 ms buffer, so a late read does not lose sound. A sound server
    // (default, pulse, pipewire) buffers for us, and a big buffer there only adds delay: keep 50 ms.
    const bool directCard = cc.deviceName.rfind("sysdefault:", 0) == 0 || cc.deviceName.rfind("hw:", 0) == 0 ||
                            cc.deviceName.rfind("plughw:", 0) == 0;
    cc.latencyUs = directCard ? 200000 : 50000;
    auto cap = std::make_unique<AudioCapture>(cc, 256);
    if (!cap->open()) {
        // A mono-only microphone: take one channel and make it stereo ourselves.
        cc.channels = 1;
        cap = std::make_unique<AudioCapture>(cc, 256);
        if (!cap->open()) {
            error = "Cannot open the input \"" + cc.deviceName + "\": " + snd_strerror(cap->lastError());
            return false;
        }
    }
    if (cap->sampleRate() != config.sampleRate) {
        error = "The input runs at " + std::to_string(cap->sampleRate()) + " Hz, the project at " +
                std::to_string(config.sampleRate) + " Hz.";
        return false;
    }
    if (!beginFiles(wavPath, config.sampleRate, config.input, followers, error)) return false;
    capture_ = std::move(cap);
    thread_ = std::jthread([this](std::stop_token st) { threadLoop(st); });
    return true;
}

bool RecordSession::startProgram(const std::string& wavPath, const RecordConfig& config, std::string& error,
                                 std::span<const Follower> followers) {
    ProgramCaptureConfig pc;
    pc.executable = config.programCommand;
    pc.sampleRate = config.sampleRate;
    if (config.programStream < 0) pc.programName = programNameOf(config.device);   // (found by name: follow the program)
    if (config.programStream >= 0) {
        pc.streamIndex = static_cast<unsigned int>(config.programStream);
    } else {
        const std::string name = programNameOf(config.device);
        const std::vector<AudioProgram> list = listAudioPrograms();
        const AudioProgram* p = findProgram(list, name);
        if (p == nullptr) {
            error = "\"" + name + "\" is not playing sound now. Start it first, then press Record.";
            return false;
        }
        pc.streamIndex = p->streamIndex;
    }
    auto prog = std::make_unique<ProgramCapture>(pc);
    if (!prog->open()) {
        error = prog->message();
        return false;
    }
    if (!beginFiles(wavPath, config.sampleRate, config.input, followers, error)) return false;
    program_ = std::move(prog);
    thread_ = std::jthread([this](std::stop_token st) { threadLoop(st); });
    return true;
}

void RecordSession::stop() noexcept {
    if (thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
    for (RecordSession* f : followers_) f->stop();   // (the thread is gone: nobody feeds them any more)
    followers_.clear();
    if (capture_) {
        capture_->close();
        capture_.reset();
    }
    if (program_) {
        program_->close();
        program_.reset();
    }
    wav_.stop();   // (a no-op when nothing was started)
    running_.store(false, std::memory_order_release);
}

std::uint64_t RecordSession::lostFrames() const noexcept {
    return overrunFrames_.load(std::memory_order_relaxed) + wav_.droppedSamples() / 2;
}

void RecordSession::copyPeaksFrom(std::size_t from, std::vector<float>& out) const {
    const std::lock_guard<std::mutex> lock(peakMutex_);
    if (from < peaks_.size()) out.insert(out.end(), peaks_.begin() + static_cast<std::ptrdiff_t>(from), peaks_.end());
}

void RecordSession::feed(std::span<const float> in, std::size_t frames, unsigned int deviceChannels) noexcept {
    if (deviceChannels == 0 || frames == 0 || in.size() < frames * deviceChannels) return;
    std::array<float, 2 * 2048> out{};
    float blockL = 0.0f;
    float blockR = 0.0f;
    for (std::size_t done = 0; done < frames;) {
        const std::size_t n = std::min<std::size_t>(frames - done, 2048);
        for (std::size_t i = 0; i < n; ++i) {
            const float* f = in.data() + (done + i) * deviceChannels;
            const float left = f[0];
            const float right = deviceChannels >= 2 ? f[1] : f[0];
            float l = left;
            float r = right;
            if (input_ == RecordInput::Left) r = left;
            else if (input_ == RecordInput::Right) l = right;
            out[2 * i] = l;
            out[2 * i + 1] = r;
            const float al = std::fabs(l);
            const float ar = std::fabs(r);
            blockL = std::max(blockL, al);
            blockR = std::max(blockR, ar);
            peakAcc_ = std::max(peakAcc_, std::max(al, ar));
            if (++peakAccFrames_ >= kPeakFrames) {
                {
                    const std::lock_guard<std::mutex> lock(peakMutex_);
                    peaks_.push_back(std::min(peakAcc_, 1.0f));
                }
                peakAcc_ = 0.0f;
                peakAccFrames_ = 0;
            }
        }
        wav_.pushSamples(std::span<const float>(out.data(), 2 * n));
        if (monitor_ != nullptr && monitor_->enabled()) monitor_->push(out.data(), n);
        done += n;
    }
    // (kept until the UI reads them with takePeaks(), so a short peak between two frames is not missed)
    float cur = peakL_.load(std::memory_order_relaxed);
    while (blockL > cur && !peakL_.compare_exchange_weak(cur, blockL, std::memory_order_relaxed)) {}
    cur = peakR_.load(std::memory_order_relaxed);
    while (blockR > cur && !peakR_.compare_exchange_weak(cur, blockR, std::memory_order_relaxed)) {}
    frames_.fetch_add(frames, std::memory_order_release);
    for (RecordSession* f : followers_) f->feed(in, frames, deviceChannels);
}

void RecordSession::threadLoop(std::stop_token st) noexcept {
    const bool prog = program_ != nullptr;
    const unsigned int ch = prog ? program_->channels() : capture_->channels();
    const std::size_t period = prog ? program_->periodFrames() : static_cast<std::size_t>(capture_->periodFrames());
    std::vector<float> buf(period * ch);
    std::vector<float> silence(period * ch, 0.0f);
    // A late thread loses sound when the device's buffer overruns. Priority so it is late less often (no harm when
    // the system says no: the audio thread asks for the same).
    {
        sched_param param{};
        param.sched_priority = std::min(60, ::sched_get_priority_max(SCHED_FIFO));
        (void)::pthread_setschedparam(::pthread_self(), SCHED_FIFO, &param);
    }
    using Clock = std::chrono::steady_clock;
    const double rate = static_cast<double>(prog ? program_->sampleRate() : capture_->sampleRate());
    Clock::time_point t0{};            // when the frame count `fed` would have been 0 if no sound had been lost
    bool haveT0 = false;
    if (prog) {   // the take's clock starts now: a program may be silent for a while before its first sound comes
        t0 = Clock::now();
        haveT0 = true;
    }
    std::uint64_t fed = 0;             // frames passed on, real and filled-in
    int quiet = 0;   // reads in a row that gave nothing
    while (!st.stop_requested()) {
        const std::size_t got = prog ? program_->readFrames(buf, period)
                                     : capture_->readFrames(buf, static_cast<snd_pcm_uframes_t>(period));
        if (got > 0) {
            quiet = 0;
            if (prog) {   // a program that was silent or paused: the time in between is silence in the take
                std::uint64_t gap = silenceBeforeData(std::chrono::duration<double>(Clock::now() - t0).count(), rate, fed, got);
                fed += gap;
                while (gap > 0) {
                    const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(gap, period));
                    feed(std::span<const float>(silence.data(), n * ch), n, ch);
                    gap -= n;
                }
            } else if (!haveT0) {
                t0 = Clock::now() - std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(static_cast<double>(got) / rate));
                haveT0 = true;
            }
            feed(std::span<const float>(buf.data(), got * ch), got, ch);
            fed += got;
            continue;
        }
        if (prog) {
            if (program_->ended()) {   // parec quit: the program closed its stream, or the server went
                failed_.store(true, std::memory_order_release);
                for (RecordSession* f : followers_) f->failed_.store(true, std::memory_order_release);
                break;
            }
            continue;   // nothing for a moment: the program is silent or paused (no error)
        }
        if (capture_->lastError() == -EPIPE) {
            // The device overran: what it had is gone. Fill the gap with silence, as long as the clock says it was, so
            // the rest of the take stays where it was played (without it everything after the gap comes too early).
            std::uint64_t lost = period * 2;
            if (haveT0) {
                lost = framesLostInOverrun(std::chrono::duration<double>(Clock::now() - t0).count(), rate, fed, period);
            }
            overrunFrames_.fetch_add(lost, std::memory_order_relaxed);
            for (RecordSession* f : followers_) f->overrunFrames_.fetch_add(lost, std::memory_order_relaxed);
            for (std::uint64_t left = lost; left > 0;) {
                const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(left, period));
                feed(std::span<const float>(silence.data(), n * ch), n, ch);
                left -= n;
            }
            fed += lost;
            if (haveT0) {   // count from here on again (this also drops any drift between the two clocks)
                t0 = Clock::now() - std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(static_cast<double>(fed) / rate));
            }
            continue;
        }
        if (++quiet > 400) {   // about two seconds of errors: the device is gone
            failed_.store(true, std::memory_order_release);
            for (RecordSession* f : followers_) f->failed_.store(true, std::memory_order_release);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}
