#pragma once

#include "ClapHost.hpp"
#include "effects/AudioEffect.hpp"

#include <cstdint>
#include <memory>
#include <string>

// A CLAP audio-effect plugin as one slot of an FxChain. If the plugin cannot be loaded (the file
// moved, or the plugin is not installed on this computer) the effect stays in the chain as a
// "missing" placeholder: it passes the sound through and keeps what is needed to save it again.
class ClapEffect final : public AudioEffect {
public:
    // Loads the plugin now (UI thread; opening a plugin file can take a moment).
    ClapEffect(std::string path, std::string id, std::string name);

    [[nodiscard]] const char* typeKey() const noexcept override { return "clap"; }
    [[nodiscard]] const char* typeName() const noexcept override { return displayName_.c_str(); }

    [[nodiscard]] const std::string& pluginPath() const noexcept { return path_; }
    [[nodiscard]] const std::string& pluginId() const noexcept { return id_; }
    [[nodiscard]] const std::string& pluginName() const noexcept { return name_; }
    [[nodiscard]] bool isMissing() const noexcept { return instance_ == nullptr || !instance_->isValid(); }
    [[nodiscard]] const std::string& loadError() const noexcept { return error_; }
    [[nodiscard]] std::uint32_t latencySamples() const noexcept {
        return instance_ ? instance_->getReportedLatencySamples() : 0u;
    }

    void prepare(double sampleRate, std::size_t maxBlockFrames) override;
    void reset() noexcept override;
    void process(std::span<float> left, std::span<float> right) noexcept override;

private:
    std::string path_;
    std::string id_;
    std::string name_;
    std::string displayName_;
    std::string error_;
    std::unique_ptr<ClapPluginInstance> instance_;   // built in place, never moved (see ClapLibrary)
    std::size_t maxFrames_{1024};
    std::int64_t steadyTime_{0};
};
