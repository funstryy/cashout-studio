// Native engine benchmark.
//
// Repeatable by construction: fixed tones, fixed block size, fixed patterns,
// warm-up before timing. It answers the questions a DAW actually has to
// answer on a given machine - how much faster than real time the mixer runs,
// and what an effect chain costs - instead of quoting a synthetic number.
//
// This is the development machine, not the low-end target; the numbers are
// recorded with the hardware they were measured on in
// docs/V2_1_BENCHMARKS.md.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "effects.h"
#include "instrument.h"
#include "mixer.h"

using namespace cashout;

namespace {

constexpr std::uint32_t kRate = 48000;
constexpr std::uint32_t kBlock = 256;

std::shared_ptr<AudioBuffer> tone(double seconds, double hz, float amplitude = 0.25f) {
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

struct Result {
    double audioSeconds{0};
    double wallSeconds{0};
    int peakVoices{0};
};

// Renders `seconds` of audio after a warm-up and reports the timing.
Result measure(Mixer& mixer, double seconds, std::vector<float>& out) {
    const int blocks = static_cast<int>(seconds * kRate / kBlock);
    for (int i = 0; i < 20; ++i) mixer.render(out.data(), kBlock, 2); // warm caches, drain setup
    Result result;
    result.audioSeconds = static_cast<double>(blocks) * kBlock / kRate;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < blocks; ++i) {
        mixer.render(out.data(), kBlock, 2);
        result.peakVoices = (std::max)(result.peakVoices, mixer.snapshot().rackVoices);
    }
    result.wallSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return result;
}

void report(const char* name, const Result& result) {
    const double speed = result.wallSeconds > 0 ? result.audioSeconds / result.wallSeconds : 0.0;
    const double rtf = result.audioSeconds > 0 ? result.wallSeconds / result.audioSeconds : 0.0;
    std::printf("%-34s %6.2f s audio | %9.1f ms wall | RTF %6.4f | %7.1fx real time | voices %d\n",
                name, result.audioSeconds, result.wallSeconds * 1000.0, rtf, speed, result.peakVoices);
}

void printHardware() {
    const char* cpu = std::getenv("PROCESSOR_IDENTIFIER");
    const char* cores = std::getenv("NUMBER_OF_PROCESSORS");
    std::printf("CPU: %s\n", cpu ? cpu : "unknown");
    std::printf("Logical processors: %s\n", cores ? cores : "unknown");
    std::printf("Sample rate: %u Hz | block: %u frames (%.2f ms)\n\n",
                kRate, kBlock, 1000.0 * kBlock / kRate);
}

} // namespace

int main() {
    printHardware();
    std::vector<float> out(kBlock * 2);
    auto shared = tone(12.0, 220.0);

    // ── A. 16 sampler tracks ─────────────────────────────────────────────
    {
        auto mixerOwner = std::make_unique<Mixer>();
        Mixer& mixer = *mixerOwner;
        mixer.prepare(kRate, kBlock);
        for (int track = 0; track < 16; ++track) {
            Command add;
            add.type = CommandType::AddClip;
            add.clipId = track + 1;
            add.track = track;
            add.buffer = shared.get();
            add.lengthFrames = static_cast<std::int64_t>(shared->frames());
            mixer.post(add);
        }
        Command play;
        play.type = CommandType::Transport;
        play.flagA = true;
        mixer.post(play);
        report("16 sampler tracks", measure(mixer, 10.0, out));
    }

    // ── B. 16 tracks x 4 native effects ─────────────────────────────────
    {
        auto mixerOwner = std::make_unique<Mixer>();
        Mixer& mixer = *mixerOwner;
        mixer.prepare(kRate, kBlock);
        std::vector<std::unique_ptr<InsertProcessor>> effects;
        for (int track = 0; track < 16; ++track) {
            Command add;
            add.type = CommandType::AddClip;
            add.clipId = track + 1;
            add.track = track;
            add.buffer = shared.get();
            add.lengthFrames = static_cast<std::int64_t>(shared->frames());
            mixer.post(add);

            const NativeEffectKind chain[] = {NativeEffectKind::Eq, NativeEffectKind::Compressor,
                                              NativeEffectKind::Reverb, NativeEffectKind::Delay};
            for (int slot = 0; slot < 4; ++slot) {
                effects.emplace_back(createNativeEffect(chain[slot], kRate, kBlock));
                Command insert;
                insert.type = CommandType::SetInsert;
                insert.track = track;
                insert.slot = slot;
                insert.insert = effects.back().get();
                mixer.post(insert);
            }
        }
        Command play;
        play.type = CommandType::Transport;
        play.flagA = true;
        mixer.post(play);
        report("16 tracks x 4 effects", measure(mixer, 10.0, out));
    }

    // ── C. 32-voice polysynth ────────────────────────────────────────────
    {
        auto mixerOwner = std::make_unique<Mixer>();
        Mixer& mixer = *mixerOwner;
        mixer.prepare(kRate, kBlock);
        std::vector<std::unique_ptr<Instrument>> instruments;
        instruments.emplace_back(createInstrument(InstrumentKind::Synth, nullptr));
        instruments.back()->prepare(kRate);

        Command channel;
        channel.type = CommandType::RackChannel;
        channel.track = 0;
        channel.slot = 0;
        channel.instrument = instruments.back().get();
        channel.flagA = true;
        mixer.post(channel);

        Command config;
        config.type = CommandType::PatternConfig;
        config.track = 16;
        config.slot = 1;
        mixer.post(config);
        for (int note = 0; note < 32; ++note) {
            Command n;
            n.type = CommandType::PatternNote;
            n.track = 0;
            n.noteStep = 0;
            n.noteKey = 40 + note;
            n.gain = 0.8f;
            n.noteLength = 64;
            mixer.post(n);
        }
        Command transport;
        transport.type = CommandType::RackTransport;
        transport.flagA = true;
        mixer.post(transport);
        report("32-voice synth", measure(mixer, 10.0, out));
    }

    std::printf("\nRTF = wall time / audio time (lower is better); 'x real time' is its inverse.\n");
    return 0;
}
