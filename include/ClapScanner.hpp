#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// One CLAP audio effect found on disk.
struct ClapPluginEntry {
    std::string path;     // the .clap file
    std::string id;       // the plugin's id inside the file
    std::string name;
    std::string vendor;
};

// Looks for .clap files on a worker thread (opening a plugin file runs its code, which can take a
// while) and keeps the audio effects it finds. Only the UI thread calls it.
class ClapScanner {
public:
    ClapScanner() = default;
    ~ClapScanner();
    ClapScanner(const ClapScanner&) = delete;
    ClapScanner& operator=(const ClapScanner&) = delete;

    // The standard folders: ~/.clap, /usr/lib/clap, /usr/local/lib/clap, and each folder in the
    // CLAP_PATH environment variable (colon separated).
    [[nodiscard]] static std::vector<std::string> defaultFolders();

    // Starts a scan of the default folders plus `extraFolders`. Does nothing while one is running.
    void start(const std::vector<std::string>& extraFolders);
    [[nodiscard]] bool running() const noexcept { return running_.load(std::memory_order_acquire); }
    // Bumped each time the list of results changes (so the UI knows when to redraw).
    [[nodiscard]] unsigned generation() const noexcept { return generation_.load(std::memory_order_acquire); }
    // A copy of what has been found so far, sorted by name.
    [[nodiscard]] std::vector<ClapPluginEntry> results() const;

private:
    void run(std::vector<std::string> folders);

    std::thread worker_;
    std::atomic<bool> running_{false};
    std::atomic<unsigned> generation_{0};
    mutable std::mutex mutex_;
    std::vector<ClapPluginEntry> found_;
};
