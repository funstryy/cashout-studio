#include "mixer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace cashout {
namespace {

// Constant-power panning. Linear panning dips by 3dB in the middle, which
// is audible as a hole when a part sweeps across the image; sin/cos keeps
// the perceived level flat all the way across.
inline void panGains(float pan, float& left, float& right) {
    const float clamped = (std::max)(-1.0f, (std::min)(1.0f, pan));
    const float angle = (clamped + 1.0f) * 0.25f * 3.14159265358979f;
    left = std::cos(angle);
    right = std::sin(angle);
}

inline float decayPeak(std::atomic<float>& slot, float blockPeak) {
    // Meters fall at roughly 20dB/second, which is slow enough to read and
    // fast enough not to lie about what is happening now.
    float previous = slot.load(std::memory_order_relaxed) * 0.85f;
    if (blockPeak > previous) previous = blockPeak;
    slot.store(previous, std::memory_order_relaxed);
    return previous;
}

}  // namespace

Mixer::Mixer() {
    for (int i = 0; i < kMaxClips; ++i) clips_[i].active = false;
    // 0 is a valid track number, so "no sidechain" has to be -1 explicitly.
    for (auto& track : tracks_) {
        for (int& source : track.sidechainSource) source = -1;
    }
}

void Mixer::prepare(double sampleRate, std::uint32_t maxFrames) {
    sampleRate_ = sampleRate > 0 ? sampleRate : 48000.0;
    maxFrames_ = (std::max)(maxFrames, 64u);
    prepared_ = true;

    // A 5ms one-pole on gain and pan. Long enough to kill the click of a
    // fader jump, short enough that it still feels instant under the hand.
    const double smoothingSeconds = 0.005;
    gainSmoothing_ = static_cast<float>(
        std::exp(-1.0 / (smoothingSeconds * sampleRate_ / maxFrames_)));

    trackScratch_.assign(static_cast<std::size_t>(kMaxTracks) * 2,
                         std::vector<float>(maxFrames_, 0.0f));
    scratchPointers_.assign(static_cast<std::size_t>(kMaxTracks) * 2, nullptr);
    for (std::size_t i = 0; i < trackScratch_.size(); ++i) {
        scratchPointers_[i] = trackScratch_[i].data();
    }
    masterL_.assign(maxFrames_, 0.0f);
    masterR_.assign(maxFrames_, 0.0f);

    for (auto& track : tracks_) {
        for (auto* insert : track.inserts) {
            if (insert != nullptr) insert->reset(sampleRate_, maxFrames_);
        }
    }
    for (auto* insert : masterInserts_) {
        if (insert != nullptr) insert->reset(sampleRate_, maxFrames_);
    }

    // Thirty seconds of the master bus, always. See the retrospective
    // capture note in main.cpp - this is what makes "I wasn't recording"
    // recoverable instead of gone.
    capture_.reset(static_cast<std::size_t>(sampleRate_ * 30.0), 2);

    input_.prepare(sampleRate_, maxFrames_);

    sequencer_.prepare(sampleRate_);
}

bool Mixer::post(const Command& command) { return commands_.push(command); }

void Mixer::drainCommands() {
    Command command;
    while (commands_.pop(command)) {
        switch (command.type) {
            case CommandType::SetTrack: {
                if (command.track < 0 || command.track >= kMaxTracks) break;
                auto& track = tracks_[command.track];
                track.gain = command.gain;
                track.pan = command.pan;
                track.mute = command.flagA;
                track.solo = command.flagB;
                track.armed = command.flagC;
                break;
            }
            case CommandType::AddClip: {
                for (auto& clip : clips_) {
                    if (clip.active) continue;
                    clip.id = command.clipId;
                    clip.track = command.track;
                    clip.buffer = command.buffer;
                    clip.startFrame = command.startFrame;
                    clip.trimStartFrame = command.trimStartFrame;
                    clip.lengthFrames = command.lengthFrames;
                    clip.gain = command.gain;
                    clip.active = true;
                    activeClips_.fetch_add(1, std::memory_order_relaxed);
                    break;
                }
                break;
            }
            case CommandType::RemoveClip: {
                for (auto& clip : clips_) {
                    if (!clip.active || clip.id != command.clipId) continue;
                    clip.active = false;
                    clip.buffer = nullptr;
                    activeClips_.fetch_sub(1, std::memory_order_relaxed);
                }
                break;
            }
            case CommandType::ClearClips: {
                for (auto& clip : clips_) {
                    clip.active = false;
                    clip.buffer = nullptr;
                }
                activeClips_.store(0, std::memory_order_relaxed);
                break;
            }
            case CommandType::SetInsert: {
                if (command.slot < 0 || command.slot >= kMaxInsertsPerTrack) break;
                if (command.track < 0) {
                    masterInserts_[command.slot] = command.insert;
                } else if (command.track < kMaxTracks) {
                    tracks_[command.track].inserts[command.slot] = command.insert;
                }
                break;
            }
            case CommandType::Transport: {
                const bool was = playing_.load(std::memory_order_acquire);
                playing_.store(command.flagA, std::memory_order_release);
                if (command.flagA && !was) {
                    transportSeconds_.store(static_cast<double>(position_.load(std::memory_order_acquire)) / sampleRate_, std::memory_order_relaxed);
                }
                break;
            }
            case CommandType::Seek: {
                position_.store(command.startFrame, std::memory_order_release);
                transportSeconds_.store(static_cast<double>(command.startFrame) / sampleRate_, std::memory_order_relaxed);
                break;
            }
            case CommandType::SetLoop: {
                loopEnabled_.store(command.flagA, std::memory_order_release);
                loopStart_.store(command.startFrame, std::memory_order_release);
                loopEnd_.store(command.lengthFrames, std::memory_order_release);
                break;
            }
            case CommandType::SetMaster: {
                masterGain_.store(command.gain, std::memory_order_release);
                break;
            }
            case CommandType::SetTempo: {
                tempo_.store(command.value, std::memory_order_release);
                break;
            }
            case CommandType::RackChannel: {
                sequencer_.setChannel(command.track, command.instrument, command.gain, command.pan,
                                      command.slot, command.flagA);
                break;
            }
            case CommandType::PatternNote: {
                sequencer_.addNote(command.track, command.noteStep, command.noteKey,
                                   command.gain, command.noteLength, command.expression);
                break;
            }
            case CommandType::PatternClear: {
                sequencer_.clearPattern(command.track);
                break;
            }
            case CommandType::PatternConfig: {
                sequencer_.configure(command.track, command.slot, command.value);
                break;
            }
            case CommandType::RackTransport: {
                const bool was = sequencer_.playing();
                sequencer_.setPlaying(command.flagA);
                // A pattern starts at the top, so automation does too.
                if (command.flagA && !was) transportSeconds_.store(0.0, std::memory_order_relaxed);
                break;
            }
            case CommandType::SetRoute: {
                if (command.track < 0 || command.track >= kMaxTracks) break;
                auto& track = tracks_[command.track];
                track.routeTrack = command.slot;
                track.routeGain = command.gain;
                // Forward-only is what keeps the graph acyclic without a
                // sort: tracks are processed in index order, so a bus must
                // come after its sources. An invalid route is refused here,
                // not silently played one block late.
                track.routeEnabled = command.flagA && command.slot > command.track && command.slot < kMaxTracks;
                break;
            }
            case CommandType::SetSend: {
                if (command.track < 0 || command.track >= kMaxTracks) break;
                auto& track = tracks_[command.track];
                track.sendTrack = command.slot;
                track.sendGain = (std::max)(0.0f, command.gain);
                track.sendEnabled = command.flagA && command.slot > command.track && command.slot < kMaxTracks;
                break;
            }
            case CommandType::RackParam: {
                sequencer_.setChannelParameter(command.track, command.paramIndex,
                                               static_cast<float>(command.value));
                break;
            }
            case CommandType::InsertParameter: {
                InsertProcessor* insert = nullptr;
                if (command.track < 0) {
                    insert = command.slot >= 0 && command.slot < kMaxInsertsPerTrack ? masterInserts_[command.slot] : nullptr;
                } else if (command.track < kMaxTracks && command.slot >= 0 && command.slot < kMaxInsertsPerTrack) {
                    insert = tracks_[command.track].inserts[command.slot];
                }
                if (insert != nullptr) insert->setParameter(command.paramIndex, static_cast<float>(command.value));
                break;
            }
            case CommandType::InsertBypass: {
                InsertProcessor* insert = nullptr;
                if (command.track < 0) {
                    insert = command.slot >= 0 && command.slot < kMaxInsertsPerTrack ? masterInserts_[command.slot] : nullptr;
                } else if (command.track < kMaxTracks && command.slot >= 0 && command.slot < kMaxInsertsPerTrack) {
                    insert = tracks_[command.track].inserts[command.slot];
                }
                if (insert != nullptr) insert->setBypassed(command.flagA);
                break;
            }
            case CommandType::AutoLane: {
                auto* lane = automation_.upsert(command.automationId);
                if (lane == nullptr) break;
                lane->kind = static_cast<AutomationTargetKind>(command.automationKind);
                lane->track = command.track;
                lane->slot = command.slot;
                lane->param = command.paramIndex;
                lane->startSeconds = command.automationStart;
                lane->lengthSeconds = (std::max)(0.001, command.automationLength);
                lane->loop = command.flagA;
                lane->enabled = command.flagB;
                break;
            }
            case CommandType::AutoPoint: {
                auto* lane = automation_.find(command.automationId);
                if (lane == nullptr || lane->pointCount >= kMaxAutomationPoints) break;
                lane->points[lane->pointCount++] = AutomationPoint{
                    command.automationPosition,
                    command.automationValue,
                    static_cast<AutomationCurve>(command.automationCurve),
                };
                sortAutomationPoints(*lane);
                break;
            }
            case CommandType::AutoClear: {
                automation_.clear();
                break;
            }
            case CommandType::AutoEnable: {
                if (auto* lane = automation_.find(command.automationId)) lane->enabled = command.flagB;
                break;
            }
            case CommandType::InputMonitor: {
                inputMonitor_ = command.flagA;
                inputMonitorGain_ = command.gain;
                break;
            }
            case CommandType::InputRecord: {
                input_.setRecording(command.flagA);
                break;
            }
            case CommandType::InputInject: {
                // Deterministic input for tests and for feeding an already
                // decoded file through the same path a capture device uses.
                if (command.buffer != nullptr) injectInput(*command.buffer);
                break;
            }
            case CommandType::SetSidechain: {
                if (command.track < 0 || command.track >= kMaxTracks) break;
                if (command.slot < 0 || command.slot >= kMaxInsertsPerTrack) break;
                tracks_[command.track].sidechainSource[command.slot] = static_cast<int>(command.value);
                break;
            }
            case CommandType::None:
            default:
                break;
        }
    }
}

void Mixer::renderClips(std::uint32_t frames, std::int64_t position) {
    const std::int64_t blockEnd = position + frames;

    for (const auto& clip : clips_) {
        if (!clip.active || clip.buffer == nullptr) continue;
        if (clip.track < 0 || clip.track >= kMaxTracks) continue;

        const std::int64_t clipEnd = clip.startFrame + clip.lengthFrames;
        if (clipEnd <= position || clip.startFrame >= blockEnd) continue;

        // The overlap between this block and this clip, in timeline frames.
        const std::int64_t from = (std::max)(position, clip.startFrame);
        const std::int64_t to = (std::min)(blockEnd, clipEnd);
        if (to <= from) continue;

        const std::size_t outOffset = static_cast<std::size_t>(from - position);
        const std::size_t count = static_cast<std::size_t>(to - from);
        const std::int64_t sourceStart = clip.trimStartFrame + (from - clip.startFrame);

        float* left = scratchPointers_[static_cast<std::size_t>(clip.track) * 2];
        float* right = scratchPointers_[static_cast<std::size_t>(clip.track) * 2 + 1];

        const auto& buffer = *clip.buffer;
        const int sourceChannels = buffer.channelCount();
        if (sourceChannels <= 0) continue;
        const auto& planeL = buffer.channels[0];
        const auto& planeR = buffer.channels[sourceChannels > 1 ? 1 : 0];
        const std::size_t sourceFrames = planeL.size();

        for (std::size_t i = 0; i < count; ++i) {
            const std::int64_t index = sourceStart + static_cast<std::int64_t>(i);
            if (index < 0 || static_cast<std::size_t>(index) >= sourceFrames) continue;
            const std::size_t s = static_cast<std::size_t>(index);
            left[outOffset + i] += planeL[s] * clip.gain;
            right[outOffset + i] += planeR[s] * clip.gain;
        }
    }
}

void Mixer::applyLane(const AutomationLane& lane, float value, int sampleOffset) {
    switch (lane.kind) {
        case AutomationTargetKind::Instrument:
            // The instrument is found by the sequencer, which owns the
            // channel -> instrument map.
            sequencer_.setChannelParameter(lane.track, lane.param, value);
            break;
        case AutomationTargetKind::Effect:
        case AutomationTargetKind::InsertBypass: {
            if (lane.track < 0 || lane.track >= kMaxTracks) break;
            if (lane.slot < 0 || lane.slot >= kMaxInsertsPerTrack) break;
            auto* insert = tracks_[lane.track].inserts[lane.slot];
            if (insert == nullptr) break;
            if (lane.kind == AutomationTargetKind::InsertBypass) insert->setBypassed(value > 0.5f);
            else insert->setParameterAt(lane.param, value, sampleOffset);
            break;
        }
        case AutomationTargetKind::MixerVolume:
            if (lane.track >= 0 && lane.track < kMaxTracks) {
                tracks_[lane.track].gain = (std::max)(0.0f, value);
            }
            break;
        case AutomationTargetKind::MixerPan:
            if (lane.track >= 0 && lane.track < kMaxTracks) {
                tracks_[lane.track].pan = (std::max)(-1.0f, (std::min)(1.0f, value));
            }
            break;
    }
}

// Calls emit() for every automation point boundary of the lane inside
// [from, to). A looping clip repeats its shape every lengthSeconds, so the
// same point reappears once per cycle; the guard stops a pathological length
// from spinning.
template <typename Emit>
static void forEachBoundary(const AutomationLane& lane, double from, double to, Emit&& emit) {
    if (lane.lengthSeconds <= 0.0) return;
    for (int k = 0; k < lane.pointCount; ++k) {
        const double base = lane.startSeconds + lane.points[k].position * lane.lengthSeconds;
        if (!lane.loop) {
            if (base >= from && base < to) emit(base);
            continue;
        }
        double when = base;
        if (when < from) {
            const double cycles = std::ceil((from - base) / lane.lengthSeconds);
            when = base + cycles * lane.lengthSeconds;
        }
        for (int guard = 0; when < to && guard < 64; ++guard, when += lane.lengthSeconds) {
            emit(when);
        }
    }
}

void Mixer::applyAutomation(double seconds, std::uint32_t frames) {
    const double blockSeconds = static_cast<double>(frames) / sampleRate_;
    for (int i = 0; i < automation_.laneCount; ++i) {
        const auto& lane = automation_.lanes[i];
        float value = 0.0f;
        if (!evaluateAutomation(lane, seconds, value)) continue;

        // The value the block starts with, as before.
        applyLane(lane, value, 0);

        // Then every automation point boundary that falls inside the block,
        // so a step or a ramp corner lands on its own sample instead of
        // waiting for the next block. Parameter targets are the ones that can
        // carry an offset; the others are already block-quantised.
        if (lane.kind != AutomationTargetKind::Effect) continue;
        forEachBoundary(lane, seconds, seconds + blockSeconds, [&](double when) {
            const int offset = static_cast<int>((when - seconds) * sampleRate_);
            if (offset <= 0 || offset >= static_cast<int>(frames)) return;
            float at = 0.0f;
            if (evaluateAutomation(lane, when, at)) applyLane(lane, at, offset);
        });
    }
}

void Mixer::injectInput(const AudioBuffer& buffer) {
    const int channels = buffer.channelCount();
    if (channels <= 0) return;
    const auto& left = buffer.channels[0];
    const auto& right = buffer.channels[channels > 1 ? 1 : 0];
    const std::size_t frames = left.size();
    float chunk[256 * 2];
    std::size_t done = 0;
    while (done < frames) {
        const std::size_t n = (std::min)(std::size_t{256}, frames - done);
        for (std::size_t i = 0; i < n; ++i) {
            chunk[i * 2] = left[done + i];
            chunk[i * 2 + 1] = right[done + i];
        }
        input_.input().write(chunk, n);
        done += n;
    }
}

std::size_t Mixer::takeRecorded(std::vector<float>& out) {
    // Control thread: allocation is allowed here, unlike in the callback.
    std::vector<float> temp(input_.recorded().capacityFrames() * 2, 0.0f);
    const std::size_t frames = input_.recorded().read(temp.data(), input_.recorded().capacityFrames());
    out.assign(temp.begin(), temp.begin() + static_cast<std::ptrdiff_t>(frames * 2));
    return frames;
}

void Mixer::render(float* out, std::uint32_t frames, int channels) {
    drainCommands();

    if (frames > maxFrames_) frames = maxFrames_;
    const bool playing = playing_.load(std::memory_order_acquire);
    std::int64_t position = position_.load(std::memory_order_acquire);

    // Automation is evaluated at the block's start, before anything renders,
    // so a parameter change applies to the whole block it belongs to. The
    // clock is shared by song and pattern playback, so it is deterministic
    // whichever one is running.
    applyAutomation(transportSeconds_.load(std::memory_order_relaxed), frames);

    // Clear only the tracks that could be written this block. Clearing all
    // 128 every time costs more than the clips do at small buffer sizes.
    bool trackTouched[kMaxTracks] = {};
    for (const auto& clip : clips_) {
        if (clip.active && clip.track >= 0 && clip.track < kMaxTracks) {
            trackTouched[clip.track] = true;
        }
    }
    const bool* rackTracks = sequencer_.usedTracks();
    // A bus or aux destination must be cleared even when it has no clip of
    // its own: it receives its sources' output later in this same block.
    for (int t = 0; t < kMaxTracks; ++t) {
        const auto& track = tracks_[t];
        if (track.routeEnabled && track.routeTrack >= 0 && track.routeTrack < kMaxTracks) {
            trackTouched[track.routeTrack] = true;
        }
        if (track.sendEnabled && track.sendTrack >= 0 && track.sendTrack < kMaxTracks) {
            trackTouched[track.sendTrack] = true;
        }
    }
    for (int t = 0; t < kMaxTracks; ++t) {
        // A track needs its scratch cleared if anything can write to it or
        // read from it this block: a clip, an insert in ANY slot, or an
        // instrument voice. Checking only slot 0 left a track with just a
        // slot-3 insert processing the previous block's stale audio.
        bool hasInsert = false;
        for (auto* insert : tracks_[t].inserts) {
            if (insert != nullptr) { hasInsert = true; break; }
        }
        if (!trackTouched[t] && !hasInsert && !rackTracks[t]) continue;
        std::memset(scratchPointers_[static_cast<std::size_t>(t) * 2], 0, sizeof(float) * frames);
        std::memset(scratchPointers_[static_cast<std::size_t>(t) * 2 + 1], 0, sizeof(float) * frames);
        trackTouched[t] = true;
    }

    if (playing) renderClips(frames, position);
    // Pattern playback has its own clock and runs whether or not the song is
    // playing - that is what makes a rack a rack. Its voices land in the same
    // track scratch, before the inserts, so instruments get the same effects
    // as audio clips.
    sequencer_.render(frames, scratchPointers_.data(), tempo_.load(std::memory_order_relaxed), this);

    std::memset(masterL_.data(), 0, sizeof(float) * frames);
    std::memset(masterR_.data(), 0, sizeof(float) * frames);

    // Solo is a property of the whole desk, not of one track, so it has to
    // be resolved before any track is summed.
    bool anySolo = false;
    for (const auto& track : tracks_) {
        if (track.solo) {
            anySolo = true;
            break;
        }
    }

    for (int t = 0; t < kMaxTracks; ++t) {
        if (!trackTouched[t]) continue;
        auto& track = tracks_[t];

        float* channelsPtr[2] = {scratchPointers_[static_cast<std::size_t>(t) * 2],
                                 scratchPointers_[static_cast<std::size_t>(t) * 2 + 1]};

        // Inserts run whether or not the track is audible. A compressor that
        // only sees signal when it is unmuted comes back with its envelope
        // in the wrong place, and a reverb tail should not vanish the
        // instant somebody hits mute.
        for (int slot = 0; slot < kMaxInsertsPerTrack; ++slot) {
            auto* insert = track.inserts[slot];
            if (insert == nullptr) continue;
            const int source = track.sidechainSource[slot];
            // The key comes from an earlier track's already-rendered scratch;
            // that ordering is what makes the sidechain this block, not the
            // next one.
            if (source >= 0 && source < t) {
                insert->setSidechain(scratchPointers_[static_cast<std::size_t>(source) * 2],
                                     scratchPointers_[static_cast<std::size_t>(source) * 2 + 1], frames);
            } else {
                insert->setSidechain(nullptr, nullptr, 0);
            }
            insert->process(channelsPtr, 2, frames);
        }

        const bool audible = !track.mute && (!anySolo || track.solo);
        if (!audible) continue;

        track.currentGain = track.gain + (track.currentGain - track.gain) * gainSmoothing_;
        track.currentPan = track.pan + (track.currentPan - track.pan) * gainSmoothing_;

        float gl = 0.0f, gr = 0.0f;
        panGains(track.currentPan, gl, gr);
        gl *= track.currentGain;
        gr *= track.currentGain;

        // Where the post-fader signal goes. A route replaces the master
        // output; a send duplicates it. Destinations are always later tracks,
        // so they are processed (with their own inserts) after this loop
        // reaches them - no extra block of latency and no feedback.
        float* routeL = nullptr;
        float* routeR = nullptr;
        const float routeGain = track.routeGain;
        if (track.routeEnabled && track.routeTrack >= 0 && track.routeTrack < kMaxTracks) {
            routeL = scratchPointers_[static_cast<std::size_t>(track.routeTrack) * 2];
            routeR = scratchPointers_[static_cast<std::size_t>(track.routeTrack) * 2 + 1];
        }
        float* sendL = nullptr;
        float* sendR = nullptr;
        const float sendGain = track.sendGain;
        if (track.sendEnabled && sendGain > 0.0f && track.sendTrack >= 0 && track.sendTrack < kMaxTracks) {
            sendL = scratchPointers_[static_cast<std::size_t>(track.sendTrack) * 2];
            sendR = scratchPointers_[static_cast<std::size_t>(track.sendTrack) * 2 + 1];
        }

        float peakL = 0.0f, peakR = 0.0f;
        for (std::uint32_t i = 0; i < frames; ++i) {
            const float l = channelsPtr[0][i] * gl;
            const float r = channelsPtr[1][i] * gr;
            if (routeL != nullptr) {
                routeL[i] += l * routeGain;
                routeR[i] += r * routeGain;
            } else {
                masterL_[i] += l;
                masterR_[i] += r;
            }
            if (sendL != nullptr) {
                sendL[i] += l * sendGain;
                sendR[i] += r * sendGain;
            }
            peakL = (std::max)(peakL, std::fabs(l));
            peakR = (std::max)(peakR, std::fabs(r));
        }
        decayPeak(track.peakL, peakL);
        decayPeak(track.peakR, peakR);
    }

    // Input: monitor and/or record through the same rings a capture device
    // feeds. The ring is read even when monitoring is off, so a take is never
    // lost because the monitor was muted.
    if (inputMonitor_ || input_.recording()) {
        float* inputScratch = input_.scratch();
        const std::size_t got = input_.input().read(inputScratch, frames);
        if (got > 0) {
            if (input_.recording()) input_.recorded().write(inputScratch, got);
            if (inputMonitor_) {
                for (std::size_t i = 0; i < got; ++i) {
                    masterL_[i] += inputScratch[i * 2] * inputMonitorGain_;
                    masterR_[i] += inputScratch[i * 2 + 1] * inputMonitorGain_;
                }
            }
        }
    }

    float* masterChannels[2] = {masterL_.data(), masterR_.data()};
    for (auto* insert : masterInserts_) {
        if (insert != nullptr) insert->process(masterChannels, 2, frames);
    }

    const float masterGain = masterGain_.load(std::memory_order_relaxed);
    float peakL = 0.0f, peakR = 0.0f;
    for (std::uint32_t i = 0; i < frames; ++i) {
        masterL_[i] *= masterGain;
        masterR_[i] *= masterGain;
        peakL = (std::max)(peakL, std::fabs(masterL_[i]));
        peakR = (std::max)(peakR, std::fabs(masterR_[i]));
    }
    decayPeak(masterPeakL_, peakL);
    decayPeak(masterPeakR_, peakR);

    // Interleave for the device. Anything past stereo gets silence rather
    // than a copy of the front pair: quietly duplicating the mix into a
    // surround array is worse than an obviously empty channel.
    for (std::uint32_t i = 0; i < frames; ++i) {
        float* frame = out + static_cast<std::size_t>(i) * channels;
        frame[0] = masterL_[i];
        if (channels > 1) frame[1] = masterR_[i];
        for (int c = 2; c < channels; ++c) frame[c] = 0.0f;
    }

    // The capture ring wants the stereo bus, not the device's channel count.
    if (channels == 2) {
        capture_.write(out, frames);
    }

    if (playing) {
        position += frames;
        const bool looping = loopEnabled_.load(std::memory_order_acquire);
        const std::int64_t loopEnd = loopEnd_.load(std::memory_order_acquire);
        const std::int64_t loopStart = loopStart_.load(std::memory_order_acquire);
        if (looping && loopEnd > loopStart && position >= loopEnd) {
            // Jumping straight back is what a DAW does; the seam is at a
            // block boundary, which is where the user put the loop point.
            position = loopStart + ((position - loopStart) % (loopEnd - loopStart));
        }
        position_.store(position, std::memory_order_release);
    }

    // One clock for automation, advanced by whichever transport is moving.
    if (playing || sequencer_.playing()) {
        transportSeconds_.store(transportSeconds_.load(std::memory_order_relaxed) + static_cast<double>(frames) / sampleRate_, std::memory_order_relaxed);
    }
}

MixerSnapshot Mixer::snapshot() const {
    MixerSnapshot s;
    s.playing = playing_.load(std::memory_order_acquire);
    s.positionSeconds = static_cast<double>(position_.load(std::memory_order_acquire)) / sampleRate_;
    s.tempo = tempo_.load(std::memory_order_acquire);
    s.loopEnabled = loopEnabled_.load(std::memory_order_acquire);
    s.loopStartSeconds = static_cast<double>(loopStart_.load(std::memory_order_acquire)) / sampleRate_;
    s.loopEndSeconds = static_cast<double>(loopEnd_.load(std::memory_order_acquire)) / sampleRate_;
    s.activeClips = activeClips_.load(std::memory_order_relaxed);
    s.masterPeakL = masterPeakL_.load(std::memory_order_relaxed);
    s.masterPeakR = masterPeakR_.load(std::memory_order_relaxed);
    s.rackPlaying = sequencer_.playing();
    s.rackStep = sequencer_.currentStep();
    s.rackTotalSteps = sequencer_.totalSteps();
    s.rackVoices = sequencer_.activeVoices();
    s.transportSeconds = transportSeconds_.load(std::memory_order_relaxed);
    return s;
}

void Mixer::rackNoteOn(int track, int channel, int key, float velocity,
                       int sampleOffset, int lengthFrames) {
    if (track < 0 || track >= kMaxTracks) return;
    for (auto* insert : tracks_[track].inserts) {
        if (insert) insert->noteOnAt(channel, key, velocity, sampleOffset, lengthFrames);
    }
}

void Mixer::rackExpression(int track, int channel, int key, float value, int sampleOffset) {
    if (track < 0 || track >= kMaxTracks) return;
    for (auto* insert : tracks_[track].inserts) {
        if (insert) insert->noteExpression(channel, key, -1, value, sampleOffset);
    }
}

// Live MIDI goes to the inserts of armed tracks only, which is what "arming"
// a track means on a desk: it is the one the keyboard is patched to. The
// insert pointers are stable for the life of the process (the engine never
// unloads a plugin), so this is safe on the audio thread.
void Mixer::liveInsertNoteOn(int channel, int key, float velocity) {
    for (auto& track : tracks_) {
        if (!track.armed) continue;
        for (auto* insert : track.inserts) {
            if (insert) insert->noteOn(channel, key, velocity);
        }
    }
}

void Mixer::liveInsertNoteOff(int channel, int key) {
    for (auto& track : tracks_) {
        if (!track.armed) continue;
        for (auto* insert : track.inserts) {
            if (insert) insert->noteOff(channel, key);
        }
    }
}

void Mixer::liveInsertControlChange(int channel, int controller, float value) {
    for (auto& track : tracks_) {
        if (!track.armed) continue;
        for (auto* insert : track.inserts) {
            if (insert) insert->controlChange(channel, controller, value);
        }
    }
}

void Mixer::trackPeaks(int track, float& left, float& right) const {
    if (track < 0 || track >= kMaxTracks) {
        left = right = 0.0f;
        return;
    }
    left = tracks_[track].peakL.load(std::memory_order_relaxed);
    right = tracks_[track].peakR.load(std::memory_order_relaxed);
}

}  // namespace cashout
