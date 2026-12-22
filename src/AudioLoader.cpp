#include "AudioLoader.hpp"

#include <exception>
#include <filesystem>
#include <utility>

AudioLoader::AudioLoader() : worker_([this] { run(); }) {}

AudioLoader::~AudioLoader() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
        jobs_.clear();
    }
    wake_.notify_all();
    if (worker_.joinable()) worker_.join();
}

std::uint64_t AudioLoader::request(std::string path, unsigned int sampleRate) {
    std::uint64_t id = 0;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        id = nextId_++;
        jobs_.push_back(Job{id, std::move(path), sampleRate});
    }
    wake_.notify_one();
    return id;
}

std::vector<AudioLoader::Result> AudioLoader::takeFinished() {
    std::vector<Result> out;
    const std::lock_guard<std::mutex> lock(mutex_);
    out.swap(done_);
    return out;
}

std::size_t AudioLoader::busy() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return jobs_.size() + (reading_ ? 1u : 0u);
}

void AudioLoader::run() {
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this] { return stop_ || !jobs_.empty(); });
            if (stop_) return;
            job = std::move(jobs_.front());
            jobs_.pop_front();
            reading_ = true;
        }

        Result r;
        r.id = job.id;
        r.path = job.path;
        try {
            r.data.emplace(AudioClipData::loadFromWavFile(job.path, job.sampleRate));
        } catch (const std::exception&) {
            r.error = "Could not load " + std::filesystem::path(job.path).filename().string();
        }

        const std::lock_guard<std::mutex> lock(mutex_);
        reading_ = false;
        done_.push_back(std::move(r));
    }
}
