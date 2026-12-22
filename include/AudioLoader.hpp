#pragma once

// Reads WAV files on a worker thread, so a big file does not freeze the window while it loads.
// The UI thread asks with request() and collects with takeFinished() once per frame; the worker
// only reads files and never touches the mixer, the pool or the audio thread.

#include "AudioClipData.hpp"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

class AudioLoader {
public:
    struct Result {
        std::uint64_t id{0};
        std::string path;
        std::optional<AudioClipData> data;   // empty when it failed: see `error`
        std::string error;                   // a sentence for the user
    };

    AudioLoader();
    ~AudioLoader();   // waits for the file being read right now, drops the rest

    AudioLoader(const AudioLoader&) = delete;
    AudioLoader& operator=(const AudioLoader&) = delete;

    // Queues a file. Returns the id its Result will carry.
    std::uint64_t request(std::string path, unsigned int sampleRate);

    // The jobs finished since the last call, in the order they were asked.
    [[nodiscard]] std::vector<Result> takeFinished();

    // Jobs waiting or being read.
    [[nodiscard]] std::size_t busy() const;

private:
    struct Job {
        std::uint64_t id;
        std::string path;
        unsigned int sampleRate;
    };

    void run();

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Job> jobs_;
    std::vector<Result> done_;
    std::uint64_t nextId_{1};
    bool reading_{false};
    bool stop_{false};
    std::thread worker_;   // last: starts when the rest exists
};
