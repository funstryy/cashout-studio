// Native engine tests: the mixer, the sequencer and its sampler voices,
// with no audio device. This is the "does it actually play" test that a
// build success cannot give.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "mixer.h"
#include "sequencer.h"

using namespace cashout;

namespace {

constexpr std::uint32_t kRate = 48000;
constexpr std::uint32_t kBlock = 256;
int failures = 0;

void check(bool condition, const char* what, int line) {
    if (condition) {
        std::printf("ok   %s\n", what);
    } else {
        std::printf("FAIL %s (line %d)\n", what, line);
        ++failures;
    }
}
#define CHECK(cond) check((cond), #cond, __LINE__)

std::shared_ptr<AudioBuffer> tone(double seconds, double hz, float amplitude = 0.5f) {
    auto buffer = std::make_shared<AudioBuffer>();
    buffer->sampleRate = kRate;
    buffer->channels.resize(1);
    auto& plane = buffer->channels[0];
    plane.resize(static_cast<std::size_t>(seconds * kRate));
    for (std::size_t i = 0; i < plane.size(); ++i) {
        plane[i] = amplitude * static_cast<float>(std::sin(2.0 * 3.14159265358979 * hz * i / kRate));
    }
    return buffer;
}

std::vector<float> render(Mixer& mixer, int blocks) {
    std::vector<float> interleaved(kBlock * 2);
    std::vector<float> left;
    left.reserve(static_cast<std::size_t>(blocks) * kBlock);
    for (int b = 0; b < blocks; ++b) {
        mixer.render(interleaved.data(), kBlock, 2);
        for (std::uint32_t i = 0; i < kBlock; ++i) left.push_back(interleaved[i * 2]);
    }
    return left;
}

double rms(const std::vector<float>& audio, double fromSec, double toSec) {
    const std::size_t from = static_cast<std::size_t>(fromSec * kRate);
    const std::size_t to = (std::min)(audio.size(), static_cast<std::size_t>(toSec * kRate));
    if (to <= from) return 0.0;
    double sum = 0.0;
    for (std::size_t i = from; i < to; ++i) sum += static_cast<double>(audio[i]) * audio[i];
    return std::sqrt(sum / static_cast<double>(to - from));
}

double firstOnsetAfter(const std::vector<float>& audio, double afterSec) {
    const std::size_t from = static_cast<std::size_t>(afterSec * kRate);
    for (std::size_t i = from; i < audio.size(); ++i) {
        if (std::fabs(audio[i]) > 0.02f) return static_cast<double>(i) / kRate;
    }
    return -1.0;
}

void post(Mixer& mixer, Command command) { mixer.post(command); }

Command channelCommand(int channel, const AudioBuffer* buffer, int mixerTrack = 0, bool enabled = true) {
    Command c;
    c.type = CommandType::RackChannel;
    c.track = channel;
    c.slot = mixerTrack;
    c.buffer = buffer;
    c.flagA = enabled;
    return c;
}

Command noteCommand(int channel, double step, int key, float velocity = 1.0f, double length = 0.0) {
    Command c;
    c.type = CommandType::PatternNote;
    c.track = channel;
    c.noteStep = step;
    c.noteKey = key;
    c.gain = velocity;
    c.noteLength = length;
    return c;
}

} // namespace

int main() {
    // ── 1. a pattern step triggers a voice ──────────────────────────────
    {
        auto mixerOwner = std::make_unique<Mixer>();
        Mixer& mixer = *mixerOwner;
        mixer.prepare(kRate, kBlock);
        auto sample = tone(0.2, 440.0);
        post(mixer, channelCommand(0, sample.get()));
        Command config;
        config.type = CommandType::PatternConfig;
        config.track = 4; // steps per bar
        config.slot = 1;
        post(mixer, config);
        post(mixer, noteCommand(0, 0.0, 60));
        Command tempo;
        tempo.type = CommandType::SetTempo;
        tempo.value = 120.0;
        post(mixer, tempo);
        Command transport;
        transport.type = CommandType::RackTransport;
        transport.flagA = true;
        post(mixer, transport);

        const auto audio = render(mixer, 40);
        CHECK(rms(audio, 0.01, 0.1) > 0.05);
        CHECK(mixer.snapshot().rackPlaying);
        CHECK(mixer.snapshot().rackVoices >= 0);
    }

    // ── 2. note length releases the voice ───────────────────────────────
    {
        auto mixerOwner = std::make_unique<Mixer>();
        Mixer& mixer = *mixerOwner;
        mixer.prepare(kRate, kBlock);
        auto sample = tone(1.0, 440.0);
        post(mixer, channelCommand(0, sample.get()));
        Command config;
        config.type = CommandType::PatternConfig;
        config.track = 4;
        config.slot = 1;
        post(mixer, config);
        post(mixer, noteCommand(0, 0.0, 60, 1.0f, 1.0)); // one step = 0.5 s at 120 BPM
        Command transport;
        transport.type = CommandType::RackTransport;
        transport.flagA = true;
        post(mixer, transport);

        const auto audio = render(mixer, 200); // ~1.07 s
        CHECK(rms(audio, 0.05, 0.3) > 0.05);
        CHECK(rms(audio, 0.65, 0.95) < 0.01); // released, even though the sample is longer
    }

    // ── 3. a disabled channel is silent ─────────────────────────────────
    {
        auto mixerOwner = std::make_unique<Mixer>();
        Mixer& mixer = *mixerOwner;
        mixer.prepare(kRate, kBlock);
        auto sample = tone(0.5, 440.0);
        post(mixer, channelCommand(0, sample.get(), 0, false));
        Command config;
        config.type = CommandType::PatternConfig;
        config.track = 4;
        config.slot = 1;
        post(mixer, config);
        post(mixer, noteCommand(0, 0.0, 60));
        Command transport;
        transport.type = CommandType::RackTransport;
        transport.flagA = true;
        post(mixer, transport);

        const auto audio = render(mixer, 60);
        CHECK(rms(audio, 0.0, 0.3) < 0.0001);
    }

    // ── 4. a muted track sums nothing ────────────────────────────────────
    {
        auto mixerOwner = std::make_unique<Mixer>();
        Mixer& mixer = *mixerOwner;
        mixer.prepare(kRate, kBlock);
        auto sample = tone(0.5, 440.0);
        post(mixer, channelCommand(0, sample.get()));
        Command mute;
        mute.type = CommandType::SetTrack;
        mute.track = 0;
        mute.gain = 1.0f;
        mute.flagA = true; // mute
        post(mixer, mute);
        Command config;
        config.type = CommandType::PatternConfig;
        config.track = 4;
        config.slot = 1;
        post(mixer, config);
        post(mixer, noteCommand(0, 0.0, 60));
        Command transport;
        transport.type = CommandType::RackTransport;
        transport.flagA = true;
        post(mixer, transport);

        const auto audio = render(mixer, 60);
        CHECK(rms(audio, 0.0, 0.3) < 0.0001);
    }

    // ── 5. swing delays the odd step ─────────────────────────────────────
    {
        auto onsetWithSwing = [](double swing) {
            auto mixerOwner = std::make_unique<Mixer>();
            Mixer& mixer = *mixerOwner;
            mixer.prepare(kRate, kBlock);
            auto sample = tone(0.05, 440.0);
            post(mixer, channelCommand(0, sample.get()));
            Command config;
            config.type = CommandType::PatternConfig;
            config.track = 4;
            config.slot = 2;
            config.value = swing;
            post(mixer, config);
            post(mixer, noteCommand(0, 0.0, 60));
            post(mixer, noteCommand(0, 1.0, 60));
            Command transport;
            transport.type = CommandType::RackTransport;
            transport.flagA = true;
            post(mixer, transport);
            const auto audio = render(mixer, 160);
            return firstOnsetAfter(audio, 0.1);
        };
        const double straight = onsetWithSwing(0.0);
        const double swung = onsetWithSwing(1.0);
        // Step 1 is at 0.5 s straight; full swing adds half a step (0.25 s).
        CHECK(std::fabs(straight - 0.5) < 0.02);
        CHECK(std::fabs(swung - 0.75) < 0.03);
    }

    // ── 6. the pattern loops ─────────────────────────────────────────────
    {
        auto mixerOwner = std::make_unique<Mixer>();
        Mixer& mixer = *mixerOwner;
        mixer.prepare(kRate, kBlock);
        auto sample = tone(0.05, 440.0);
        post(mixer, channelCommand(0, sample.get()));
        Command config;
        config.type = CommandType::PatternConfig;
        config.track = 4;
        config.slot = 1;
        post(mixer, config);
        post(mixer, noteCommand(0, 0.0, 60));
        Command transport;
        transport.type = CommandType::RackTransport;
        transport.flagA = true;
        post(mixer, transport);

        const auto audio = render(mixer, 400); // ~2.13 s; one bar is 2 s
        CHECK(firstOnsetAfter(audio, 0.1) > 1.8); // it comes back around, not just once
        CHECK(firstOnsetAfter(audio, 0.1) < 2.2);
    }

    std::printf(failures == 0 ? "\nall engine tests passed\n" : "\n%d engine test(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}
