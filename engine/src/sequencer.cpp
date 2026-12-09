#include "sequencer.h"

#include <algorithm>
#include <cmath>

namespace cashout {
namespace {
inline void panGains(float pan, float& left, float& right) {
    const float clamped = (std::max)(-1.0f, (std::min)(1.0f, pan));
    const float angle = (clamped + 1.0f) * 0.25f * 3.14159265358979f;
    left = std::cos(angle);
    right = std::sin(angle);
}
} // namespace

void Sequencer::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 0 ? sampleRate : 48000.0;
    // Notes and channel assignments are kept: opening a device must not wipe a
    // pattern that was already programmed. Instruments are re-prepared for the
    // new rate instead, and their voices are dropped because they were tuned
    // for the old one.
    for (auto& channel : channels_) {
        if (channel.instrument != nullptr) {
            channel.instrument->prepare(sampleRate_);
            channel.instrument->reset();
        }
    }
    voicesActive_.store(0, std::memory_order_relaxed);
}

void Sequencer::setChannel(int index, Instrument* instrument, float gain, float pan, int mixerTrack, bool enabled) {
    if (index < 0 || index >= kMaxRackChannels) return;
    auto& channel = channels_[index];
    channel.instrument = instrument;
    channel.gain = gain;
    channel.pan = pan;
    channel.mixerTrack = mixerTrack;
    channel.enabled = enabled;
    const int target = mixerTrack >= 0 ? mixerTrack : index;
    if (target >= 0 && target < kMaxRackChannels) usedTrack_[target] = true;
}

void Sequencer::setChannelParameter(int index, int parameter, float value) {
    if (index < 0 || index >= kMaxRackChannels) return;
    if (channels_[index].instrument != nullptr) channels_[index].instrument->setParameter(parameter, value);
}

void Sequencer::addNote(int channel, double step, int key, float velocity, double lengthSteps,
                        float expression) {
    if (channel < 0 || channel >= kMaxRackChannels) return;
    if (noteCount_ >= kMaxPatternNotes) return; // fixed capacity, never grows on the audio thread
    notes_[noteCount_++] = PatternNote{
        channel,
        (std::max)(0.0, step),
        (std::max)(0, (std::min)(127, key)),
        (std::max)(0.0f, (std::min)(1.0f, velocity)),
        (std::max)(0.0, lengthSteps),
        (std::max)(-1.0f, (std::min)(1.0f, expression)),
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
    if (playing && !was) positionSteps_ = 0.0;
}

void Sequencer::liveNoteOn(int channel, int key, float velocity) {
    if (channel < 0 || channel >= kMaxRackChannels) return;
    auto& state = channels_[channel];
    if (state.instrument == nullptr || !state.enabled) return;
    // No length: the note lasts until note-off, like a key held down.
    state.instrument->noteOn(key, velocity, 0, 0);
}

void Sequencer::liveNoteOff(int channel, int key) {
    if (channel < 0 || channel >= kMaxRackChannels) return;
    if (channels_[channel].instrument != nullptr) channels_[channel].instrument->noteOff(key);
}

void Sequencer::liveParameter(int channel, int parameter, float value) {
    if (channel < 0 || channel >= kMaxRackChannels) return;
    if (channels_[channel].instrument != nullptr) channels_[channel].instrument->setParameter(parameter, value);
}

void Sequencer::panic() {
    for (auto& channel : channels_) {
        if (channel.instrument != nullptr) channel.instrument->allNotesOff();
    }
}

void Sequencer::trigger(const PatternNote& note, std::uint32_t offset, double stepFrames) {
    const auto& channel = channels_[note.channel];
    if (channel.instrument == nullptr || !channel.enabled) return;
    const auto lengthFrames = note.lengthSteps > 0.0
        ? static_cast<std::int64_t>(note.lengthSteps * stepFrames)
        : 0;
    channel.instrument->noteOn(note.key, note.velocity, lengthFrames, offset);

    // Hosted inserts on the channel's mixer track hear the same note. A note
    // without a length is a one-shot for the instrument, but a plugin needs an
    // explicit gate to release it, so it gets one step.
    if (sink_ != nullptr) {
        const int track = channel.mixerTrack >= 0
            ? (std::min)(channel.mixerTrack, kMaxRackChannels - 1)
            : note.channel;
        const int gate = lengthFrames > 0 ? static_cast<int>(lengthFrames)
                                          : static_cast<int>(stepFrames);
        sink_->rackNoteOn(track, note.channel, note.key, note.velocity,
                          static_cast<int>(offset), gate);
        // The expression belongs to the note that just started, so it follows
        // the note on in the same block.
        if (note.expression >= 0.0f) {
            sink_->rackExpression(track, note.channel, note.key, note.expression,
                                  static_cast<int>(offset));
        }
    }
}

void Sequencer::render(std::uint32_t frames, float* const* scratch, double tempo,
                       RackNoteSink* sink) {
    if (frames == 0) return;
    sink_ = sink;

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
            const auto& channel = channels_[note.channel];
            if (channel.instrument == nullptr || !channel.enabled) continue;
            double at = note.step;
            // Swing delays the odd steps, the same rule as the Web engine.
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

    // Instruments render every block, playing or not: a released note has a
    // tail, and cutting it at the transport would click.
    int voices = 0;
    for (int index = 0; index < kMaxRackChannels; ++index) {
        auto& channel = channels_[index];
        if (channel.instrument == nullptr || !channel.enabled) continue;
        const int track = channel.mixerTrack >= 0 ? (std::min)(channel.mixerTrack, kMaxRackChannels - 1) : index;
        float left = 0.0f, right = 0.0f;
        panGains(channel.pan, left, right);
        channel.instrument->render(
            scratch[static_cast<std::size_t>(track) * 2],
            scratch[static_cast<std::size_t>(track) * 2 + 1],
            frames, left * channel.gain, right * channel.gain);
        voices += channel.instrument->activeVoices();
    }
    voicesActive_.store(voices, std::memory_order_relaxed);
}

} // namespace cashout
