#include "ProgramCapture.hpp"

#include "Json.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

static_assert(std::endian::native == std::endian::little, "parec is asked for float32le");

bool isProgramDevice(const std::string& device) noexcept {
    return device.rfind(kProgramPrefix, 0) == 0;
}

std::string programNameOf(const std::string& device) {
    return isProgramDevice(device) ? device.substr(std::strlen(kProgramPrefix)) : device;
}

std::vector<AudioProgram> parseSinkInputs(const std::string& json) {
    std::vector<AudioProgram> out;
    const JsonParseResult parsed = parseJson(json);
    if (!parsed) return out;
    const JsonValue::Array* list = parsed.root->asArray();
    if (list == nullptr) return out;
    const auto text = [](const JsonValue* v) -> std::string {
        if (v == nullptr) return {};
        if (const auto* s = v->asString()) return *s;
        return {};
    };
    for (const JsonValue& item : *list) {
        const JsonValue* idx = item.find("index");
        if (idx == nullptr) continue;
        AudioProgram p;
        if (const auto* n = idx->asNumber()) p.streamIndex = static_cast<unsigned int>(*n);
        else if (const auto* s = idx->asString()) p.streamIndex = static_cast<unsigned int>(std::strtoul(s->c_str(), nullptr, 10));
        else continue;
        if (const JsonValue* c = item.find("corked")) if (const auto* b = c->asBool()) p.corked = *b;
        const JsonValue* props = item.find("properties");
        if (props != nullptr) {
            p.name = text(props->find("application.name"));
            if (p.name.empty()) p.name = text(props->find("application.process.binary"));
            p.media = text(props->find("media.name"));
            if (p.name.empty()) p.name = p.media;
        }
        if (p.name.empty()) continue;
        out.push_back(std::move(p));
    }
    return out;
}

std::vector<AudioProgram> listAudioPrograms() {
    std::string text;
    if (FILE* pipe = ::popen("LC_ALL=C.UTF-8 pactl --format=json list sink-inputs 2>/dev/null", "r")) {
        std::array<char, 4096> buf{};
        std::size_t n = 0;
        while ((n = std::fread(buf.data(), 1, buf.size(), pipe)) > 0) text.append(buf.data(), n);
        ::pclose(pipe);
    }
    return parseSinkInputs(text);
}

const AudioProgram* findProgram(const std::vector<AudioProgram>& list, const std::string& name) noexcept {
    const AudioProgram* first = nullptr;
    for (const AudioProgram& p : list) {
        if (p.name != name) continue;
        if (!p.corked) return &p;
        if (first == nullptr) first = &p;
    }
    return first;
}

namespace {

std::string firstLineOf(int fd) {
    std::array<char, 512> buf{};
    const ssize_t n = ::read(fd, buf.data(), buf.size() - 1);
    if (n <= 0) return {};
    std::string s(buf.data(), static_cast<std::size_t>(n));
    const std::size_t nl = s.find('\n');
    if (nl != std::string::npos) s.resize(nl);
    return s;
}

}  // namespace

bool ProgramCapture::open() {
    close();
    ended_ = false;
    gone_.store(false, std::memory_order_relaxed);
    childDead_.store(false, std::memory_order_relaxed);
    nextStream_.store(-1, std::memory_order_relaxed);
    stream_.store(config_.streamIndex, std::memory_order_relaxed);
    if (!startChild()) return false;
    if (!config_.programName.empty()) watcher_ = std::jthread([this](std::stop_token st) { watchLoop(st); });
    return true;
}

void ProgramCapture::watchLoop(std::stop_token st) {
    while (!st.stop_requested()) {
        for (unsigned int waited = 0; waited < config_.pollMs && !st.stop_requested(); waited += 10) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (st.stop_requested()) break;
        const std::vector<AudioProgram> list = config_.lister();
        const unsigned int cur = stream_.load(std::memory_order_relaxed);
        const bool exists = std::any_of(list.begin(), list.end(), [&](const AudioProgram& p) { return p.streamIndex == cur; });
        if (exists) {
            if (childDead_.load(std::memory_order_relaxed)) nextStream_.store(static_cast<long>(cur), std::memory_order_relaxed);   // parec quit, the stream did not
            else gone_.store(false, std::memory_order_relaxed);
            continue;
        }
        gone_.store(true, std::memory_order_relaxed);
        if (const AudioProgram* p = findProgram(list, config_.programName)) {   // it opened a new stream
            nextStream_.store(static_cast<long>(p->streamIndex), std::memory_order_relaxed);
        }
    }
}

bool ProgramCapture::startChild() {
    ended_ = false;
    int outPipe[2] = {-1, -1};
    int errPipe[2] = {-1, -1};
    if (::pipe2(outPipe, O_CLOEXEC) != 0 || ::pipe2(errPipe, O_CLOEXEC) != 0) {
        message_ = "Cannot start the program capture (no pipe).";
        for (int fd : {outPipe[0], outPipe[1], errPipe[0], errPipe[1]}) if (fd >= 0) ::close(fd);
        return false;
    }
    posix_spawn_file_actions_t actions;
    ::posix_spawn_file_actions_init(&actions);
    ::posix_spawn_file_actions_adddup2(&actions, outPipe[1], 1);
    ::posix_spawn_file_actions_adddup2(&actions, errPipe[1], 2);
    const std::string monitor = "--monitor-stream=" + std::to_string(config_.streamIndex);
    const std::string rate = "--rate=" + std::to_string(config_.sampleRate);
    const std::string latency = "--latency-msec=" + std::to_string(config_.latencyMs);
    std::vector<std::string> args{config_.executable, monitor, "--format=float32le", rate, "--channels=2", latency};
    std::vector<char*> argv;
    for (std::string& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = -1;
    const int rc = ::posix_spawnp(&pid, config_.executable.c_str(), &actions, nullptr, argv.data(), environ);
    ::posix_spawn_file_actions_destroy(&actions);
    ::close(outPipe[1]);
    ::close(errPipe[1]);
    if (rc != 0) {
        message_ = config_.executable + " was not found. Install the PulseAudio tools (pulseaudio-utils; on PipeWire systems also pipewire-pulse).";
        ::close(outPipe[0]);
        ::close(errPipe[0]);
        return false;
    }
    pid_ = static_cast<int>(pid);
    fd_ = outPipe[0];
    errFd_ = errPipe[0];
    // A stream that does not exist (any more) makes parec quit within a moment: wait a little for that.
    pollfd p{fd_, POLLIN, 0};
    const int r = ::poll(&p, 1, 150);
    if (r > 0 && (p.revents & POLLIN) == 0 && (p.revents & (POLLHUP | POLLERR)) != 0) {
        const std::string why = firstLineOf(errFd_);
        message_ = "Cannot record the program: " + (why.empty() ? std::string("parec quit at once.") : why);
        stopChild();
        return false;
    }
    pending_.reserve(16384);
    return true;
}

void ProgramCapture::close() noexcept {
    if (watcher_.joinable()) {
        watcher_.request_stop();
        watcher_.join();
    }
    stopChild();
}

void ProgramCapture::stopChild() noexcept {
    if (pid_ > 0) {
        ::kill(pid_, SIGTERM);
        bool gone = false;
        for (int i = 0; i < 60 && !gone; ++i) {   // up to 300 ms
            int status = 0;
            gone = ::waitpid(pid_, &status, WNOHANG) != 0;
            if (!gone) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        if (!gone) {
            ::kill(pid_, SIGKILL);
            int status = 0;
            ::waitpid(pid_, &status, 0);
        }
        pid_ = -1;
    }
    if (fd_ >= 0) ::close(fd_);
    if (errFd_ >= 0) ::close(errFd_);
    fd_ = errFd_ = -1;
    pending_.clear();
}

// parec's output ended. Following a program, that is no failure: its stream was closed, and the watcher starts parec
// again on the new one. Otherwise the take ends.
void ProgramCapture::childQuit() noexcept {
    if (config_.programName.empty()) {
        ended_ = true;
        return;
    }
    stopChild();
    childDead_.store(true, std::memory_order_relaxed);
    gone_.store(true, std::memory_order_relaxed);
}

std::size_t ProgramCapture::readFrames(std::span<float> out, std::size_t frames) noexcept {
    constexpr std::size_t kFrameBytes = 2 * sizeof(float);
    frames = std::min(frames, out.size() / 2);
    if (frames == 0) return 0;
    const long next = nextStream_.exchange(-1, std::memory_order_relaxed);
    if (next >= 0) {   // the program opened a new stream (or parec quit on the old one): record it with a new parec
        stopChild();
        config_.streamIndex = static_cast<unsigned int>(next);
        stream_.store(config_.streamIndex, std::memory_order_relaxed);
        const bool ok = startChild();
        childDead_.store(!ok, std::memory_order_relaxed);
        if (ok) gone_.store(false, std::memory_order_relaxed);
        return 0;
    }
    if (fd_ < 0) {
        if (config_.programName.empty()) return 0;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));   // (waiting for the watcher to find a stream)
        return 0;
    }
    if (gone_.load(std::memory_order_relaxed)) {   // nothing of the program is playing: what parec gives is not its sound
        pollfd p{fd_, POLLIN, 0};
        if (::poll(&p, 1, 50) > 0) {
            std::array<unsigned char, 8192> sink{};
            const ssize_t n = ::read(fd_, sink.data(), sink.size());
            if (n == 0) childQuit();
        }
        pending_.clear();
        return 0;
    }
    if (pending_.size() < kFrameBytes) {
        pollfd p{fd_, POLLIN, 0};
        if (::poll(&p, 1, 100) <= 0) return 0;   // nothing for now (or a signal)
        std::array<unsigned char, 8192> tmp{};
        const std::size_t want = std::min(tmp.size(), frames * kFrameBytes);
        const ssize_t n = ::read(fd_, tmp.data(), want);
        if (n == 0) childQuit();
        else if (n < 0) { if (errno != EINTR && errno != EAGAIN) childQuit(); }
        else pending_.insert(pending_.end(), tmp.begin(), tmp.begin() + n);
    }
    const std::size_t got = std::min(pending_.size() / kFrameBytes, frames);
    if (got == 0) return 0;
    std::memcpy(out.data(), pending_.data(), got * kFrameBytes);
    pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(got * kFrameBytes));
    return got;
}
