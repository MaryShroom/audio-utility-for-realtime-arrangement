#pragma once

// The sound of one program (Firefox, MuseScore ...) as an input: `parec` (the PulseAudio tools; PipeWire's pulse server
// answers it too) records one playing stream, `pactl` lists the programs that play sound now. A track's input device
// "app:Firefox" means the program with that name.

#include <cstddef>
#include <span>
#include <string>
#include <utility>
#include <vector>

struct AudioProgram {
    unsigned int streamIndex{0};   // the server's number of the stream (new every time the program starts one)
    std::string name;              // application.name, e.g. "Firefox"
    std::string media;             // media.name, e.g. "Playback"
    bool corked{false};            // the stream is paused
};

inline constexpr const char* kProgramPrefix = "app:";
[[nodiscard]] bool isProgramDevice(const std::string& device) noexcept;
[[nodiscard]] std::string programNameOf(const std::string& device);   // "app:Firefox" -> "Firefox"

// The streams in the text of `pactl --format=json list sink-inputs` (a stream without any name is left out). Pure.
[[nodiscard]] std::vector<AudioProgram> parseSinkInputs(const std::string& json);
// Asks the sound server (UI thread; it can take a moment). Empty when pactl is missing or the server does not answer.
[[nodiscard]] std::vector<AudioProgram> listAudioPrograms();
// The stream to record for a program name: the first one that is not paused, else the first. nullptr = none.
[[nodiscard]] const AudioProgram* findProgram(const std::vector<AudioProgram>& list, const std::string& name) noexcept;

struct ProgramCaptureConfig {
    std::string executable{"parec"};
    unsigned int streamIndex{0};
    unsigned int sampleRate{48000};
    unsigned int latencyMs{30};
};

// Reads stereo float frames from a `parec --monitor-stream` child process. The same reading calls as AudioCapture.
class ProgramCapture {
public:
    explicit ProgramCapture(ProgramCaptureConfig config) : config_(std::move(config)) {}
    ~ProgramCapture() { close(); }
    ProgramCapture(const ProgramCapture&) = delete;
    ProgramCapture& operator=(const ProgramCapture&) = delete;

    // Starts parec. False with a sentence in message() when it is missing or quits at once (no such stream ...).
    [[nodiscard]] bool open();
    void close() noexcept;

    // Up to `frames` interleaved stereo frames. Waits at most 100 ms: 0 = nothing came (the program is silent or
    // paused), see ended() for a parec that quit.
    [[nodiscard]] std::size_t readFrames(std::span<float> out, std::size_t frames) noexcept;

    [[nodiscard]] bool ended() const noexcept { return ended_; }
    [[nodiscard]] unsigned int channels() const noexcept { return 2; }
    [[nodiscard]] unsigned int sampleRate() const noexcept { return config_.sampleRate; }
    [[nodiscard]] std::size_t periodFrames() const noexcept { return 512; }
    [[nodiscard]] const std::string& message() const noexcept { return message_; }

private:
    ProgramCaptureConfig config_;
    int pid_{-1};
    int fd_{-1};          // parec's stdout
    int errFd_{-1};       // parec's stderr
    bool ended_{false};
    std::string message_;
    std::vector<unsigned char> pending_;   // bytes read that are not a whole frame yet
};
