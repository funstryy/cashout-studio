#include "sequencer.h"

#include <algorithm>
#include <cmath>

namespace cashout {
namespace {

constexpr int kTrackLimit = 128; // same bound as the mixer's track array

inline void panGains(float pan, float& left, float& right) {
    const float clamped = (std::max)(-1.0f, (std::min)(1.0f, pan));
    const float angle = (clamped + 1.0f) * 0.25f * 3.14159265358979f;
    left = std::cos(angle);
    right = std::sin(angle);
}

} // namespace

void Sequencer::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 0 ? sampleRate : 48000.0;
    for (auto& voice : voices_) voice = Voice{};
    noteCount_ = 0;
    positionSteps_ = 0.0;
    voicesActive_ = 0;
    voiceCursor_ = 0;
    currentStep_.store(0, std::memory_order_relaxed);
}

void Sequencer::setChannel(int index, const AudioBuffer* buffer, float gain, float pan, int mixerTrack, bool enabled) {
    if (index < 0 || index >= kMaxRackChannels) return;
    auto& channel = channels_[index];
    channel.buffer = buffer;
    channel.gain = gain;
    channel.pan = pan;
    channel.mixerTrack = mixerTrack;
    channel.enabled = enabled;
    const int target = mixerTrack >= 0 ? mixerTrack : index;
    if (target >= 0 && target < kMaxRackChannels) usedTrack_[target] = true;
}

void Sequencer::addNote(int channel, double step, int key, float velocity, double lengthSteps) {
    if (channel < 0 || channel >= kMaxRackChannels) return;
    if (noteCount_ >= kMaxPatternNotes) return; // fixed capacity, never grows on the audio thread
    notes_[noteCount_++] = PatternNote{
        channel,
        (std::max)(0.0, step),
        (std::max)(0, (std::min)(127, key)),
        (std::max)(0.0f, (std::min)(1.0f, velocity)),
        (std::max)(0.0, lengthSteps),
    };
}

void Sequencer::clearPattern(int channel) {
    if (channel < 0) {
        noteCount_ = 0;
        return;
    }
    int write = 0;
    for (int read = 0; read < noteCount_; ++read) {
        if (notes_[read].channel != channel) notes_[write++] = notes_[read];
    }
    noteCount_ = write;
}

void Sequencer::configure(int stepsPerBar, int bars, double swing) {
    stepsPerBar_ = (std::max)(1, stepsPerBar);
    bars_ = (std::max)(1, bars);
    totalSteps_ = stepsPerBar_ * bars_;
    swing_ = (std::max)(0.0, (std::min)(1.0, swing));
    if (positionSteps_ >= totalSteps_) positionSteps_ = 0.0;
}

void Sequencer::setPlaying(bool playing) {
    const bool was = playing_.exchange(playing, std::memory_order_acq_rel);
    // Pressing play starts the pattern from the top, which is what a loop
    // button in a rack does; the ring-out of old voices is left to finish.
    if (playing && !was) positionSteps_ = 0.0;
}

void Sequencer::trigger(const PatternNote& note, std::uint32_t offset, double stepFrames) {
    const auto& channel = channels_[note.channel];
    if (!channel.buffer || !channel.enabled) return;

    int index = -1;
    for (int i = 0; i < kMaxVoices; ++i) {
        const int candidate = (voiceCursor_ + i) % kMaxVoices;
        if (!voices_[candidate].active) {
            index = candidate;
            break;
        }
    }
    if (index < 0) index = voiceCursor_; // the pool is full: steal round-robin
    voiceCursor_ = (index + 1) % kMaxVoices;

    Voice& voice = voices_[index];
    if (!voice.active) ++voicesActive_;

    float left = 0.0f, right = 0.0f;
    panGains(channel.pan, left, right);
    voice.buffer = channel.buffer;
    voice.position = 0.0;
    voice.rate = std::pow(2.0, (note.key - 60) / 12.0);
    voice.gainL = channel.gain * left * note.velocity;
    voice.gainR = channel.gain * right * note.velocity;
    voice.track = channel.mixerTrack >= 0 ? (std::min)(channel.mixerTrack, kTrackLimit - 1) : (std::min)(note.channel, kTrackLimit - 1);
    voice.remaining = note.lengthSteps > 0.0
        ? static_cast<std::int64_t>(note.lengthSteps * stepFrames)
        : -1;
    voice.startOffset = offset;
    voice.active = true;
}

void Sequencer::renderVoices(std::uint32_t frames, float* const* scratch) {
    for (auto& voice : voices_) {
        if (!voice.active) continue;
        const AudioBuffer& buffer = *voice.buffer;
        const int sourceChannels = buffer.channelCount();
        if (sourceChannels <= 0) {
            voice.active = false;
            --voicesActive_;
            continue;
        }
        const auto& planeL = buffer.channels[0];
        const auto& planeR = buffer.channels[sourceChannels > 1 ? 1 : 0];
        const auto sourceFrames = static_cast<std::int64_t>(planeL.size());
        float* left = scratch[static_cast<std::size_t>(voice.track) * 2];
        float* right = scratch[static_cast<std::size_t>(voice.track) * 2 + 1];

        for (std::uint32_t i = voice.startOffset; i < frames; ++i) {
            const auto index = static_cast<std::int64_t>(voice.position);
            if (index < 0 || index + 1 >= sourceFrames) {
                voice.active = false;
                break;
            }
            const float fraction = static_cast<float>(voice.position - static_cast<double>(index));
            const float sL = planeL[index] + (planeL[index + 1] - planeL[index]) * fraction;
            const float sR = planeR[index] + (planeR[index + 1] - planeR[index]) * fraction;
            left[i] += sL * voice.gainL;
            right[i] += sR * voice.gainR;
            voice.position += voice.rate;
            if (voice.remaining > 0 && --voice.remaining == 0) {
                voice.active = false;
                break;
            }
        }
        voice.startOffset = 0;
        if (!voice.active) --voicesActive_;
    }
}

void Sequencer::render(std::uint32_t frames, float* const* scratch, double tempo) {
    if (frames == 0) return;

    const double bpm = (std::max)(20.0, (std::min)(999.0, tempo));
    const double stepFrames = (60.0 / bpm) * 4.0 / static_cast<double>(stepsPerBar_) * sampleRate_;
    if (!(stepFrames > 0.0)) return;

    if (playing_.load(std::memory_order_acquire)) {
        const double blockStart = positionSteps_;
        const double blockSteps = static_cast<double>(frames) / stepFrames;
        const double blockEnd = blockStart + blockSteps;
        const double period = static_cast<double>(totalSteps_);

        for (int n = 0; n < noteCount_; ++n) {
            const PatternNote& note = notes_[n];
            double at = note.step;
            // Swing delays the odd steps; it is the same rule the Web engine
            // uses, so a pattern sounds the same on either path.
            if (static_cast<int>(std::floor(note.step)) % 2 == 1) at += swing_ * 0.5;
            if (at < blockStart) at += std::ceil((blockStart - at) / period) * period;
            if (at >= blockEnd) continue;
            const double offset = (at - blockStart) * stepFrames;
            const auto sampleOffset = static_cast<std::uint32_t>(
                (std::max)(0.0, (std::min)(static_cast<double>(frames - 1), offset)));
            trigger(note, sampleOffset, stepFrames);
        }

        positionSteps_ += blockSteps;
        while (positionSteps_ >= period) positionSteps_ -= period;
        currentStep_.store(static_cast<int>(positionSteps_), std::memory_order_relaxed);
    }

    renderVoices(frames, scratch);
}

} // namespace cashout
