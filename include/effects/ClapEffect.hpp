#pragma once

#include "ClapHost.hpp"
#include "effects/AudioEffect.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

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
    // What the plugin reports through CLAP's latency extension (0 for a missing plugin). Control thread.
    [[nodiscard]] std::uint32_t latencySamples() const noexcept override {
        return (instance_ && instance_->isValid()) ? instance_->getReportedLatencySamples() : 0u;
    }

    // ---- UI thread ----
    [[nodiscard]] bool hasGui() const noexcept { return instance_ && instance_->hasGui(); }
    [[nodiscard]] bool guiOpen() const noexcept { return instance_ && instance_->guiOpen(); }
    bool openGui(std::string& why);   // the plugin's own floating window
    void closeGui() noexcept { if (instance_) instance_->closeGui(); }
    void leftChain() noexcept override { closeGui(); }
    // The plugin's settings (CLAP state) as bytes: empty when it has none. Looked up again only when
    // the plugin said they changed or its window is open; otherwise the last copy is returned. A
    // missing plugin keeps the bytes it was given, so saving the project does not lose them.
    [[nodiscard]] const std::vector<std::uint8_t>& stateBlob() const;
    void setState(const std::vector<std::uint8_t>& bytes);

    // ---- Parameters a lane can move ----
    // UI thread: the plugin's automatable parameters (see ClapPluginInstance::params()).
    [[nodiscard]] const std::vector<ClapParamInfo>& params() { return instance_ ? instance_->params() : noParams_; }
    [[nodiscard]] const ClapParamInfo* findParam(std::uint32_t id) { return instance_ ? instance_->findParam(id) : nullptr; }
    // Audio thread: a value for the plugin's next block, `offset` frames into it. False when it cannot be used.
    bool queueParam(std::uint32_t id, double value, std::uint32_t offset) noexcept {
        return instance_ != nullptr && !isBypassed() && instance_->isProcessing() && instance_->queueParamValue(id, value, offset);
    }
    // Audio thread: settings the plugin changed in its own window since the last clearParamMoves().
    [[nodiscard]] std::span<const ClapPluginInstance::ParamMove> paramMoves() const noexcept {
        return instance_ ? instance_->paramMoves() : std::span<const ClapPluginInstance::ParamMove>{};
    }
    void clearParamMoves() noexcept { if (instance_) instance_->clearParamMoves(); }

    void prepare(double sampleRate, std::size_t maxBlockFrames) override;
    void reset() noexcept override;
    void process(std::span<float> left, std::span<float> right) noexcept override;
    [[nodiscard]] bool hasSidechainInput() const noexcept override { return instance_ && instance_->hasSidechainInput(); }
    void processSidechain(std::span<float> left, std::span<float> right, std::span<const float> scLeft,
                          std::span<const float> scRight) noexcept override;

private:
    std::string path_;
    std::string id_;
    std::string name_;
    std::string displayName_;
    std::string error_;
    std::vector<ClapParamInfo> noParams_;
    std::unique_ptr<ClapPluginInstance> instance_;   // built in place, never moved (see ClapLibrary)
    std::size_t maxFrames_{1024};
    bool portsLogged_{false};   // the audio port layout is written to stderr once
    std::int64_t steadyTime_{0};
    mutable std::vector<std::uint8_t> state_;   // last known settings
};
