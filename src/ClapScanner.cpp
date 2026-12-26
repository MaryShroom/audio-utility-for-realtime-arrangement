#include "ClapScanner.hpp"

#include "ClapHost.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <set>

namespace fs = std::filesystem;

ClapScanner::~ClapScanner() {
    if (worker_.joinable()) worker_.join();
}

std::vector<std::string> ClapScanner::defaultFolders() {
    std::vector<std::string> out;
    if (const char* home = std::getenv("HOME"); home != nullptr && home[0] != '\0') {
        out.push_back(std::string(home) + "/.clap");
    }
    out.emplace_back("/usr/lib/clap");
    out.emplace_back("/usr/local/lib/clap");
    if (const char* env = std::getenv("CLAP_PATH"); env != nullptr) {
        const std::string all = env;
        std::size_t from = 0;
        while (from <= all.size()) {
            const std::size_t colon = all.find(':', from);
            const std::string part = all.substr(from, colon == std::string::npos ? std::string::npos : colon - from);
            if (!part.empty()) out.push_back(part);
            if (colon == std::string::npos) break;
            from = colon + 1;
        }
    }
    return out;
}

void ClapScanner::start(const std::vector<std::string>& extraFolders) {
    if (running_.load(std::memory_order_acquire)) return;
    if (worker_.joinable()) worker_.join();   // the last scan has finished
    std::vector<std::string> folders = defaultFolders();
    folders.insert(folders.end(), extraFolders.begin(), extraFolders.end());
    running_.store(true, std::memory_order_release);
    worker_ = std::thread([this, folders = std::move(folders)]() mutable { run(std::move(folders)); });
}

std::vector<ClapPluginEntry> ClapScanner::results() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return found_;
}

void ClapScanner::run(std::vector<std::string> folders) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        found_.clear();
    }
    generation_.fetch_add(1, std::memory_order_release);

    std::set<std::string> seenFiles;
    for (const std::string& folder : folders) {
        std::error_code ec;
        if (!fs::is_directory(folder, ec)) continue;
        fs::recursive_directory_iterator it(folder, fs::directory_options::follow_directory_symlink |
                                                    fs::directory_options::skip_permission_denied, ec);
        const fs::recursive_directory_iterator end;
        for (; !ec && it != end; it.increment(ec)) {
            const fs::path p = it->path();
            if (p.extension() != ".clap") continue;
            std::error_code fec;
            if (!fs::is_regular_file(p, fec)) continue;
            const std::string file = fs::weakly_canonical(p, fec).string();
            if (!seenFiles.insert(file).second) continue;   // the same file through two folders

            ClapLibrary lib;
            if (!lib.open(file)) {
                std::cerr << "AURA: plugin scan: could not open " << file << ": " << lib.lastError() << '\n';
                continue;
            }
            std::vector<ClapPluginEntry> fromFile;
            for (const ClapPluginInfo& info : lib.listPlugins()) {
                if (!info.audioEffect || info.id.empty()) continue;
                fromFile.push_back(ClapPluginEntry{file, info.id, info.name.empty() ? info.id : info.name, info.vendor});
            }
            lib.close();
            if (fromFile.empty()) continue;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                found_.insert(found_.end(), fromFile.begin(), fromFile.end());
                std::sort(found_.begin(), found_.end(), [](const ClapPluginEntry& a, const ClapPluginEntry& b) {
                    return a.name != b.name ? a.name < b.name : a.id < b.id;
                });
            }
            generation_.fetch_add(1, std::memory_order_release);
        }
    }
    running_.store(false, std::memory_order_release);
    generation_.fetch_add(1, std::memory_order_release);
}
