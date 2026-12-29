#include "effects/ClapEffect.hpp"

#include <algorithm>
#include <iostream>

ClapEffect::ClapEffect(std::string path, std::string id, std::string name)
    : path_(std::move(path)), id_(std::move(id)), name_(std::move(name)) {
    if (name_.empty()) name_ = id_;
    ClapLibrary lib;
    if (!lib.open(path_)) {
        error_ = lib.lastError();
    } else {
        instance_ = lib.createInstanceInPlace(id_);
        if (!instance_->isValid()) {
            error_ = instance_->lastError();
            instance_.reset();
        } else {
            instance_->setSeparateInput(true);
        }
    }
    if (instance_ == nullptr) {
        std::cerr << "AURA: could not load CLAP plugin " << id_ << " from " << path_ << ": " << error_ << '\n';
        displayName_ = "(missing) " + name_;
    } else {
        displayName_ = name_;
    }
}

bool ClapEffect::openGui(std::string& why) {
    if (instance_ == nullptr) {
        why = "The plugin is missing.";
        return false;
    }
    return instance_->openGui(name_, why);
}

const std::vector<std::uint8_t>& ClapEffect::stateBlob() const {
    if (instance_ != nullptr) {
        // (takeStateDirty first: it must be consumed even while the window is open)
        const bool dirty = instance_->takeStateDirty();
        if (dirty || instance_->guiOpen()) {
            std::vector<std::uint8_t> fresh;
            if (instance_->saveState(fresh)) state_ = std::move(fresh);
        }
    }
    return state_;
}

void ClapEffect::setState(const std::vector<std::uint8_t>& bytes) {
    state_ = bytes;
    if (instance_ != nullptr && !bytes.empty() && !instance_->loadState(bytes)) {
        std::cerr << "AURA: CLAP plugin " << name_ << " did not accept its saved settings\n";
    }
}

void ClapEffect::prepare(double sampleRate, std::size_t maxBlockFrames) {
    maxFrames_ = std::max<std::size_t>(maxBlockFrames, 1);
    if (instance_ == nullptr) return;
    instance_->deactivate();   // (also stops processing)
    if (!instance_->activate(sampleRate, 1, static_cast<std::uint32_t>(maxFrames_)) || !instance_->startProcessing()) {
        error_ = instance_->lastError();
        std::cerr << "AURA: CLAP plugin " << name_ << " could not start: " << error_ << '\n';
    }
    steadyTime_ = 0;
    if (!portsLogged_) {
        portsLogged_ = true;
        std::cerr << "AURA: plugin " << name_ << " audio ports: " << instance_->portsSummary() << '\n';
    }
}

void ClapEffect::reset() noexcept {
    if (instance_ != nullptr) instance_->reset();
}

void ClapEffect::process(std::span<float> left, std::span<float> right) noexcept {
    processSidechain(left, right, {}, {});
}

void ClapEffect::processSidechain(std::span<float> left, std::span<float> right, std::span<const float> scLeft,
                                  std::span<const float> scRight) noexcept {
    if (instance_ == nullptr || isBypassed() || !instance_->isActive() || !instance_->isProcessing()) {
        if (instance_ != nullptr) instance_->clearQueuedParamValues();   // (a lane's events must not pile up for later)
        return;
    }
    const std::size_t n = effectiveFrameCount(left, right);
    const bool haveSc = scLeft.size() >= n && scRight.size() >= n;
    for (std::size_t done = 0; done < n;) {
        const std::size_t len = std::min(n - done, maxFrames_);
        if (haveSc) instance_->setSidechain(scLeft.subspan(done, len), scRight.subspan(done, len));
        (void)instance_->processStereo(left.subspan(done, len), right.subspan(done, len), steadyTime_);
        instance_->setSidechain({}, {});   // (never keep the pointers past the call)
        steadyTime_ += static_cast<std::int64_t>(len);
        done += len;
    }
}
