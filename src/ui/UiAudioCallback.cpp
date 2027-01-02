#include "ui/UiAudioCallback.hpp"

#include "ClapHost.hpp"

#include <algorithm>
#include <span>

namespace {

static void renderSong(RtAudioContext* ctx, float* interleavedSamples, snd_pcm_uframes_t frames) noexcept;

// What is added on top of the song, whether it plays or not: the count-in clicks and the monitored input.
static void addInputsAndCountIn(RtAudioContext* ctx, float* out, snd_pcm_uframes_t frames) noexcept {
    const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(frames), ctx->scratchCap);
    if (n == 0 || ctx->channels == 0) return;

    if (ctx->countInActive.load(std::memory_order_acquire) && ctx->metronome != nullptr && ctx->clickScratch != nullptr) {
        ctx->metronome->renderCountIn(std::span<float>(ctx->clickScratch, n), ctx->countInPos, ctx->countInBeatFrames,
                                      ctx->countInBeatsPerBar, ctx->countInTotal);
        for (std::size_t i = 0; i < n; ++i) {
            for (unsigned int c = 0; c < ctx->channels; ++c) out[i * ctx->channels + c] += ctx->clickScratch[i];
        }
        ctx->countInPos += n;
        if (ctx->countInPos >= ctx->countInTotal) {   // the last click has been played: the song starts with the next block
            for (std::size_t i = 0; i < ctx->captureFrames.size(); ++i) {
                if (ctx->captureFrames[i] != nullptr) {
                    ctx->captureFramesAtPlay[i].store(ctx->captureFrames[i]->load(std::memory_order_acquire), std::memory_order_relaxed);
                }
            }
            ctx->transport->play();
            ctx->countInActive.store(false, std::memory_order_release);
        }
    }

    for (std::size_t k = 0; k < ctx->monitors.size(); ++k) {
        MonitorRing* const ring = ctx->monitors[k];
        if (ring == nullptr) continue;
        if (!ring->enabled()) {
            ring->trimTo(0);
            ctx->monitorPrimed[k] = false;
        } else if (ctx->scratchL != nullptr && ctx->scratchR != nullptr) {
            ring->trimTo(4096);   // never more than about 80 ms behind
            const std::size_t have = ring->available();
            // Start when a block plus a cushion is there, so uneven capture reads do not chop the sound.
            if (!ctx->monitorPrimed[k] && have >= n + 256) ctx->monitorPrimed[k] = true;
            if (ctx->monitorPrimed[k]) {
                if (have < n) {
                    ctx->monitorPrimed[k] = false;   // ran dry: wait for the cushion again
                } else {
                    ring->pop(ctx->scratchL, ctx->scratchR, n);
                    for (std::size_t i = 0; i < n; ++i) {
                        out[i * ctx->channels] += ctx->scratchL[i];
                        if (ctx->channels > 1) out[i * ctx->channels + 1] += ctx->scratchR[i];
                    }
                }
            }
        }
    }
}

static void renderSong(RtAudioContext* ctx, float* interleavedSamples, snd_pcm_uframes_t frames) noexcept {

    const std::size_t totalSamples = static_cast<std::size_t>(frames) * ctx->channels;
    std::fill_n(interleavedSamples, totalSamples, 0.0f);

    if (!ctx->transport || !ctx->mixer || !ctx->metronome) return;
    if (!ctx->transport->isPlaying()) {
        if (ctx->wasPlaying) {
            ctx->mixer->silenceMidiTracks();
            ctx->wasPlaying = false;
            ctx->tailLeft = ctx->mixer->hasEffects() ? ctx->tailFrames : 0;   // echoes and reverb ring out
        }
        ctx->clickDelay.forget(ctx->clickDelayHot);
        if (ctx->transport->state() == TransportState::Stopped) ctx->needClean = true;
        // A note played live (the computer keyboard) while nothing plays: the MIDI tracks render their live notes only.
        if (ctx->mixer->liveMidiBusy()) {
            const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(frames), ctx->scratchCap);
            ctx->mixer->renderMaster(0, n, std::span<float>(ctx->scratchL, n), std::span<float>(ctx->scratchR, n), true, true);
            for (std::size_t i = 0; i < n; ++i) {
                const std::size_t base = i * ctx->channels;
                interleavedSamples[base] = ctx->scratchL[i];
                if (ctx->channels > 1) interleavedSamples[base + 1] = ctx->scratchR[i];
            }
            ctx->tailLeft = ctx->mixer->hasEffects() ? ctx->tailFrames : 0;   // the effects ring out after the note
            return;
        }
        // A plugin changed a setting in its window (or asked for a flush) while nothing plays: its effects
        // run one block on silence, and the next one for what they hand back, so the change reaches the
        // sound and the saved settings. The output is thrown away.
        const std::uint32_t flushNow = ClapPluginInstance::flushGeneration();
        if (flushNow != ctx->flushSeen && ctx->tailLeft == 0 && ctx->mixer->hasEffects()) {
            ctx->flushSeen = flushNow;
            const std::size_t n = std::min(static_cast<std::size_t>(frames), ctx->scratchCap);
            ctx->mixer->renderMaster(0, n, std::span<float>(ctx->scratchL, n), std::span<float>(ctx->scratchR, n), true);
        }
        if (ctx->tailLeft > 0) {
            // Nothing plays, but the effects keep running on silence so their tails fade out.
            const std::size_t n = std::min({static_cast<std::size_t>(frames), ctx->scratchCap, ctx->tailLeft});
            ctx->mixer->renderMaster(0, n, std::span<float>(ctx->scratchL, n), std::span<float>(ctx->scratchR, n), true);
            for (std::size_t i = 0; i < n; ++i) {
                const std::size_t base = i * ctx->channels;
                interleavedSamples[base] = ctx->scratchL[i];
                if (ctx->channels > 1) interleavedSamples[base + 1] = ctx->scratchR[i];
            }
            ctx->tailLeft -= n;
        }
        return;
    }
    if (!ctx->wasPlaying) {   // play was just pressed
        ctx->mixer->restartAutomation();   // the lanes take their knobs back, also the ones moved by hand
        if (ctx->needClean) ctx->mixer->resetEffects();   // after a stop the song starts clean; after a pause it goes on
        ctx->needClean = false;
        ctx->tailLeft = 0;
    }
    ctx->wasPlaying = true;
    ctx->flushSeen = ClapPluginInstance::flushGeneration();   // (playing: every block is processed anyway)

    const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(frames), ctx->scratchCap);

    // The block may be cut at the loop end into several pieces; each is rendered at its own
    // timeline position into its own part of the scratch buffers.
    Transport::Segment segs[Transport::kMaxSegments];
    const std::size_t segCount = ctx->transport->advanceSegments(n, segs, Transport::kMaxSegments);
    std::size_t offset = 0;
    for (std::size_t s = 0; s < segCount; ++s) {
        const std::size_t len = segs[s].frames;
        ctx->mixer->renderMaster(
            segs[s].start,
            len,
            std::span<float>(ctx->scratchL + offset, len),
            std::span<float>(ctx->scratchR + offset, len)
        );
        ctx->metronome->renderBlock(std::span<float>(ctx->clickScratch + offset, len), *ctx->transport, segs[s].start, len);
        offset += len;
    }
    if (offset > 0 && ctx->clickScratch2 != nullptr) {
        std::copy_n(ctx->clickScratch, offset, ctx->clickScratch2);
        const std::size_t clickWant = ctx->clickFollowsSound.load(std::memory_order_relaxed)
                                          ? ctx->mixer->totalLatencySamples() : 0;   // 0: straight through
        ctx->clickDelay.processDelayed(clickWant, ctx->clickDelayHot,
                                       std::span<float>(ctx->clickScratch, offset), std::span<float>(ctx->clickScratch2, offset));
    }
    // Pieces that did not fit (stopped meanwhile, or too many) stay silent.
    for (std::size_t i = 0; i < offset; ++i) {
        const std::size_t base = i * ctx->channels;
        const float click = ctx->clickScratch[i];
        interleavedSamples[base] = ctx->scratchL[i] + click;
        if (ctx->channels > 1) {
            interleavedSamples[base + 1] = ctx->scratchR[i] + click;
        }
    }
}

}  // namespace

void rtAudioCallback(void* userData, float* interleavedSamples, snd_pcm_uframes_t frames) noexcept {
    auto* ctx = static_cast<RtAudioContext*>(userData);
    if (!ctx || !interleavedSamples || frames == 0) return;
    renderSong(ctx, interleavedSamples, frames);
    addInputsAndCountIn(ctx, interleavedSamples, frames);
}
