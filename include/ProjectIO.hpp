#pragma once

// Glue between a ProjectSession (the file) and the live objects: Mixer, MidiPatternStore, Transport.
// Control (UI) thread only.

#include "AudioClipData.hpp"
#include "Mixer.hpp"
#include "MidiTrack.hpp"
#include "ProjectSerializer.hpp"
#include "Transport.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Every WAV loaded this session. Clips only hold a raw pointer to their samples and the audio
// thread reads them, so an entry is never freed while the program runs.
class AudioPool {
public:
    static constexpr std::size_t kMaxFiles = 256;
    static constexpr std::uintmax_t kMaxFileBytes = 256ull * 1024 * 1024;

    // Normal form used as the key: absolute, no "." or "..".
    [[nodiscard]] static std::string normalise(const std::string& path);

    // The samples of `path` (loaded once), or null with a message for the user in `error`.
    // Refuses files over kMaxFileBytes, silent files, other sample rates than `sampleRate`, and
    // more than kMaxFiles different files. Reads the whole file: a big one pauses the caller.
    [[nodiscard]] std::shared_ptr<const AudioClipData> load(const std::string& path, unsigned int sampleRate,
                                                            std::string& error);

    // The same in two steps, for loading off the UI thread. find() is the "already loaded" answer
    // (null if not); precheck() the cheap refusals before reading (false + `error`: do not read the
    // file); adoptLoaded() the checks on the samples once read, and the registration. Several files
    // read at once for the same path are fine: the first one in the pool wins.
    [[nodiscard]] std::shared_ptr<const AudioClipData> find(const std::string& path) const;
    [[nodiscard]] bool precheck(const std::string& path, std::string& error) const;
    [[nodiscard]] std::shared_ptr<const AudioClipData> adoptLoaded(const std::string& path, AudioClipData&& data,
                                                                   unsigned int sampleRate, std::string& error);

    // Registers samples that were loaded elsewhere (the demo clips).
    void adopt(const std::string& path, std::shared_ptr<const AudioClipData> data);

    [[nodiscard]] const std::string* pathOf(const AudioClipData* data) const noexcept;
    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }
    // Every loaded file: its key (the path) and samples. For the CLIPS tab.
    [[nodiscard]] const std::vector<std::pair<std::string, std::shared_ptr<const AudioClipData>>>& entries() const noexcept {
        return entries_;
    }

private:
    std::vector<std::pair<std::string, std::shared_ptr<const AudioClipData>>> entries_;
};

// Describes the live project as a ProjectSession. `projectDir` is the folder the project file will
// be in: WAVs inside it are stored relative to it, others with their full path. Clips whose samples
// are not in the pool, and MIDI clips with a bad pattern, are left out (counted in *skipped).
[[nodiscard]] ProjectSession captureProject(const Mixer& mixer, const MidiPatternStore& patterns,
                                            const Transport& transport, const AudioPool& pool,
                                            unsigned int sampleRate, const ProjectLoopData& loop,
                                            const std::string& projectName, const std::string& projectDir,
                                            std::size_t* skipped = nullptr);

struct OpenProjectResult {
    bool ok{false};
    std::string error;      // when !ok: a sentence for the user. The current project is untouched.
    std::string warning;    // when ok: something was dropped ("2 clips skipped ...")
    ProjectLoopData loop;   // the loop to give the timeline
    bool autoRecord{false}; // the AUTO button
    std::string name;       // the project's name
};

// Loads `file` and replaces the whole project with it. Nothing changes unless the file loaded and
// fits (track limit, pattern limit, sample rate). `stopEngine` / `startEngine` bracket the swap:
// the old tracks are freed while the audio thread is stopped. The pattern store only grows, so the
// patterns of the replaced project stay in it (unused) until the program is restarted.
[[nodiscard]] OpenProjectResult openProject(const std::string& file, Mixer& mixer, MidiPatternStore& patterns,
                                            Transport& transport, AudioPool& pool, unsigned int sampleRate,
                                            const std::function<void()>& stopEngine,
                                            const std::function<void()>& startEngine);
