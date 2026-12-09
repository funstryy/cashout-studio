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
#include "instrument.h"
#include "effects.h"
#include "automation.h"
#include "midi_input.h"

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
    // Owned for the lifetime of the test process: the audio thread keeps raw
    // pointers, exactly as the engine's control side does.
    static std::vector<std::unique_ptr<Instrument>> owned;
    auto instrument = std::unique_ptr<Instrument>(createInstrument(InstrumentKind::Sampler, buffer));
    instrument->prepare(kRate);
    Command c;
    c.type = CommandType::RackChannel;
    c.track = channel;
    c.slot = mixerTrack;
    c.instrument = instrument.get();
    c.flagA = enabled;
    owned.push_back(std::move(instrument));
    return c;
}

Command synthCommand(int channel, int mixerTrack = 0, int waveform = 2, float cutoff = 8000.0f, float release = 0.05f) {
    static std::vector<std::unique_ptr<Instrument>> owned;
    auto instrument = std::unique_ptr<Instrument>(createInstrument(InstrumentKind::Synth, nullptr));
    instrument->prepare(kRate);
    instrument->setParameter(ParamWaveform, static_cast<float>(waveform));
    instrument->setParameter(ParamCutoff, cutoff);
    instrument->setParameter(ParamRelease, release);
    instrument->setParameter(ParamAttack, 0.002f);
    Command c;
    c.type = CommandType::RackChannel;
    c.track = channel;
    c.slot = mixerTrack;
    c.instrument = instrument.get();
    c.flagA = true;
    owned.push_back(std::move(instrument));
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

    // ── 7. the synthesizer plays, and the waveform changes the output ───
    {
        auto renderSynth = [](int waveform) {
            auto mixerOwner = std::make_unique<Mixer>();
            Mixer& mixer = *mixerOwner;
            mixer.prepare(kRate, kBlock);
            post(mixer, synthCommand(0, 0, waveform));
            Command config;
            config.type = CommandType::PatternConfig;
            config.track = 4;
            config.slot = 1;
            post(mixer, config);
            post(mixer, noteCommand(0, 0.0, 60, 1.0f, 4.0));
            Command transport;
            transport.type = CommandType::RackTransport;
            transport.flagA = true;
            post(mixer, transport);
            return render(mixer, 80);
        };
        const auto sine = renderSynth(0);
        const auto square = renderSynth(3);
        CHECK(rms(sine, 0.05, 0.4) > 0.01);
        double difference = 0.0;
        for (std::size_t i = 0; i < sine.size(); ++i) difference += std::fabs(sine[i] - square[i]);
        CHECK(difference > 10.0);
    }

    // ── 8. the synth's release silences it ─────────────────────────────
    {
        auto mixerOwner = std::make_unique<Mixer>();
        Mixer& mixer = *mixerOwner;
        mixer.prepare(kRate, kBlock);
        post(mixer, synthCommand(0, 0, 2, 8000.0f, 0.02f));
        Command config;
        config.type = CommandType::PatternConfig;
        config.track = 4;
        config.slot = 1;
        post(mixer, config);
        post(mixer, noteCommand(0, 0.0, 60, 1.0f, 1.0)); // 0.5 s
        Command transport;
        transport.type = CommandType::RackTransport;
        transport.flagA = true;
        post(mixer, transport);

        const auto audio = render(mixer, 200);
        CHECK(rms(audio, 0.05, 0.3) > 0.01);
        CHECK(rms(audio, 0.75, 0.95) < 0.005);
    }

    // ── 9. polyphony is bounded: 40 notes, at most 32 voices ───────────
    {
        auto mixerOwner = std::make_unique<Mixer>();
        Mixer& mixer = *mixerOwner;
        mixer.prepare(kRate, kBlock);
        post(mixer, synthCommand(0));
        Command config;
        config.type = CommandType::PatternConfig;
        config.track = 4;
        config.slot = 1;
        post(mixer, config);
        for (int i = 0; i < 40; ++i) post(mixer, noteCommand(0, i * 0.01, 48 + i, 1.0f, 8.0));
        Command transport;
        transport.type = CommandType::RackTransport;
        transport.flagA = true;
        post(mixer, transport);

        render(mixer, 20);
        CHECK(mixer.snapshot().rackVoices > 0);
        CHECK(mixer.snapshot().rackVoices <= 32);
    }

    // ── effects through the real mixer ──────────────────────────────────
    auto renderClipWith = [](const AudioBuffer* clipBuffer, std::vector<InsertProcessor*> chain,
                             double seconds = 0.3) {
        auto mixerOwner = std::make_unique<Mixer>();
        Mixer& mixer = *mixerOwner;
        mixer.prepare(kRate, kBlock);
        Command add;
        add.type = CommandType::AddClip;
        add.clipId = 1;
        add.track = 0;
        add.buffer = clipBuffer;
        add.startFrame = 0;
        add.trimStartFrame = 0;
        add.lengthFrames = static_cast<std::int64_t>(clipBuffer->frames());
        add.gain = 1.0f;
        post(mixer, add);
        Command play;
        play.type = CommandType::Transport;
        play.flagA = true;
        post(mixer, play);
        for (std::size_t i = 0; i < chain.size(); ++i) {
            Command insert;
            insert.type = CommandType::SetInsert;
            insert.track = 0;
            insert.slot = static_cast<int>(i);
            insert.insert = chain[i];
            post(mixer, insert);
        }
        return render(mixer, static_cast<int>(seconds * kRate / kBlock));
    };

    auto makeEffect = [](NativeEffectKind kind, int param0 = -1, float value0 = 0.0f) {
        auto effect = std::unique_ptr<InsertProcessor>(createNativeEffect(kind, kRate, kBlock));
        if (param0 >= 0) effect->setParameter(param0, value0);
        return effect;
    };

    // ── 10. filter: a low-pass on a 4 kHz tone removes far more energy ──
    {
        auto tone4k = tone(0.4, 4000.0);
        auto low = makeEffect(NativeEffectKind::Filter, 0, 400.0f);
        auto high = makeEffect(NativeEffectKind::Filter, 0, 12000.0f);
        const auto dark = renderClipWith(tone4k.get(), {low.get()});
        const auto bright = renderClipWith(tone4k.get(), {high.get()});
        CHECK(rms(bright, 0.05, 0.3) > rms(dark, 0.05, 0.3) * 2.0);
    }

    // ── 11. EQ: a high-shelf boost raises the level of a 6 kHz tone ─────
    {
        auto tone6k = tone(0.4, 6000.0);
        auto flat = makeEffect(NativeEffectKind::Eq);
        auto boosted = makeEffect(NativeEffectKind::Eq);
        boosted->setParameter(2, 12.0f); // high shelf +12 dB
        CHECK(rms(renderClipWith(tone6k.get(), {boosted.get()}), 0.05, 0.3) >
              rms(renderClipWith(tone6k.get(), {flat.get()}), 0.05, 0.3) * 1.5);
    }

    // ── 12. compressor reduces the level of a loud signal ──────────────
    {
        auto loud = tone(0.4, 220.0, 1.0f);
        auto comp = makeEffect(NativeEffectKind::Compressor);
        comp->setParameter(0, -30.0f);
        comp->setParameter(1, 10.0f);
        comp->setParameter(2, 1.0f);
        comp->setParameter(3, 50.0f);
        CHECK(rms(renderClipWith(loud.get(), {comp.get()}), 0.1, 0.3) <
              rms(renderClipWith(loud.get(), {}), 0.1, 0.3) * 0.6);
    }

    // ── 13. limiter never exceeds its ceiling ──────────────────────────
    {
        auto loud = tone(0.3, 330.0, 1.0f);
        auto limiter = makeEffect(NativeEffectKind::Limiter, 0, 0.5f);
        const auto audio = renderClipWith(loud.get(), {limiter.get()}, 0.2);
        float peak = 0.0f;
        for (float sample : audio) peak = (std::max)(peak, std::fabs(sample));
        CHECK(peak <= 0.501f);
        CHECK(peak > 0.05f);
    }

    // ── 14. reverb: a tail survives after the input stops ──────────────
    {
        auto shortClip = tone(0.05, 440.0);
        auto reverb = makeEffect(NativeEffectKind::Reverb);
        reverb->setParameter(1, 1.0f); // full wet
        reverb->setParameter(0, 0.6f);
        const auto audio = renderClipWith(shortClip.get(), {reverb.get()}, 0.6);
        CHECK(rms(audio, 0.2, 0.5) > 0.0005);
    }

    // ── 15. delay repeats the clip ──────────────────────────────────────
    {
        auto shortClip = tone(0.05, 440.0);
        auto delay = makeEffect(NativeEffectKind::Delay);
        delay->setParameter(0, 0.1f);
        delay->setParameter(1, 0.6f);
        delay->setParameter(2, 1.0f);
        const auto audio = renderClipWith(shortClip.get(), {delay.get()}, 0.4);
        // Fully wet: the dry clip is replaced, so the audible events are the
        // echoes at 0.1 s and 0.16 s (feedback 0.6).
        CHECK(rms(audio, 0.12, 0.17) > 0.001);
        CHECK(rms(audio, 0.22, 0.27) > 0.001);
    }

    // ── 16. the order of a chain changes the sound ─────────────────────
    {
        auto tone4k = tone(0.4, 4000.0);
        auto distA = makeEffect(NativeEffectKind::Distortion, 0, 20.0f);
        auto filterA = makeEffect(NativeEffectKind::Filter, 0, 400.0f);
        const auto distortionThenFilter = renderClipWith(tone4k.get(), {distA.get(), filterA.get()});

        auto filterB = makeEffect(NativeEffectKind::Filter, 0, 400.0f);
        auto distB = makeEffect(NativeEffectKind::Distortion, 0, 20.0f);
        const auto filterThenDistortion = renderClipWith(tone4k.get(), {filterB.get(), distB.get()});

        const double a = rms(distortionThenFilter, 0.05, 0.3);
        const double b = rms(filterThenDistortion, 0.05, 0.3);
        CHECK(std::fabs(a - b) > 0.005);
    }

    // ── 17. bypass passes the signal through unchanged ─────────────────
    {
        auto tone440 = tone(0.2, 440.0);
        auto dist = makeEffect(NativeEffectKind::Distortion, 0, 40.0f);
        dist->setBypassed(true);
        const auto wet = renderClipWith(tone440.get(), {dist.get()});
        const auto dry = renderClipWith(tone440.get(), {});
        double difference = 0.0;
        for (std::size_t i = 0; i < wet.size(); ++i) difference += std::fabs(wet[i] - dry[i]);
        CHECK(difference < 0.001);
    }

    // ── 18. instrument state survives serialization ────────────────────
    {
        InstrumentState state;
        state.kind = InstrumentKind::Synth;
        state.waveform = 3;
        state.octave = -1;
        state.detuneCents = 14.5f;
        state.attack = 0.02f;
        state.cutoff = 1234.5f;
        state.resonance = 0.33f;
        state.filterType = 2;
        state.sustain = 0.42f;
        const std::string text = serializeInstrumentState(state);
        InstrumentState parsed;
        CHECK(parseInstrumentState(text, parsed));
        CHECK(parsed.kind == InstrumentKind::Synth);
        CHECK(parsed.waveform == 3);
        CHECK(parsed.octave == -1);
        CHECK(std::fabs(parsed.detuneCents - 14.5f) < 0.001f);
        CHECK(std::fabs(parsed.cutoff - 1234.5f) < 0.01f);
        CHECK(parsed.filterType == 2);
        CHECK(!parseInstrumentState("", parsed));
    }

    // ── 19. automation interpolation is exact and bounded ──────────────
    {
        AutomationLane lane;
        lane.lengthSeconds = 10.0;
        lane.points[0] = {0.0, 0.0f, AutomationCurve::Linear};
        lane.points[1] = {1.0, 1.0f, AutomationCurve::Linear};
        lane.pointCount = 2;

        float value = 0.0f;
        CHECK(evaluateAutomation(lane, 5.0, value) && std::fabs(value - 0.5f) < 0.01f);

        lane.points[0].curve = AutomationCurve::Step;
        CHECK(evaluateAutomation(lane, 5.0, value) && std::fabs(value - 0.0f) < 0.01f);

        lane.points[0].curve = AutomationCurve::Smooth;
        CHECK(evaluateAutomation(lane, 5.0, value) && std::fabs(value - 0.5f) < 0.01f);
        // smoothstep(0.25) = 0.15625, not 0.25
        CHECK(evaluateAutomation(lane, 2.5, value) && std::fabs(value - 0.15625f) < 0.01f);

        lane.loop = false;
        CHECK(!evaluateAutomation(lane, 11.0, value)); // past a non-looping clip
        lane.loop = true;
        CHECK(evaluateAutomation(lane, 12.5, value));  // wrapped to 2.5 s
        lane.enabled = false;
        CHECK(!evaluateAutomation(lane, 5.0, value));
    }

    // ── 20. automation changes the rendered audio ──────────────────────
    {
        auto renderAutomated = [](bool automate) {
            auto mixerOwner = std::make_unique<Mixer>();
            Mixer& mixer = *mixerOwner;
            mixer.prepare(kRate, kBlock);
            post(mixer, synthCommand(0, 0, 2, 8000.0f, 0.05f));
            Command config;
            config.type = CommandType::PatternConfig;
            config.track = 16;
            config.slot = 1;
            post(mixer, config);
            post(mixer, noteCommand(0, 0.0, 84, 1.0f, 16.0)); // held for the whole render
            if (automate) {
                Command lane;
                lane.type = CommandType::AutoLane;
                lane.automationId = 1;
                lane.automationKind = static_cast<int>(AutomationTargetKind::Instrument);
                lane.track = 0;
                lane.paramIndex = ParamCutoff;
                lane.automationStart = 0.0;
                lane.automationLength = 1.5;
                lane.flagA = false; // no loop
                lane.flagB = true;
                post(mixer, lane);

                Command from;
                from.type = CommandType::AutoPoint;
                from.automationId = 1;
                from.automationPosition = 0.0;
                from.automationValue = 100.0f;
                from.automationCurve = static_cast<int>(AutomationCurve::Linear);
                post(mixer, from);

                Command to;
                to.type = CommandType::AutoPoint;
                to.automationId = 1;
                to.automationPosition = 1.0;
                to.automationValue = 3000.0f;
                to.automationCurve = static_cast<int>(AutomationCurve::Linear);
                post(mixer, to);
            }
            Command transport;
            transport.type = CommandType::RackTransport;
            transport.flagA = true;
            post(mixer, transport);
            return render(mixer, 300); // ~1.6 s
        };

        const auto automated = renderAutomated(true);
        const auto fixed = renderAutomated(false);
        const double automatedEarly = rms(automated, 0.15, 0.35);
        const double automatedLate = rms(automated, 1.2, 1.5);
        const double fixedEarly = rms(fixed, 0.15, 0.35);
        const double fixedLate = rms(fixed, 1.2, 1.5);
        CHECK(automatedLate > automatedEarly * 1.3);  // the filter opened
        CHECK(fixedLate < fixedEarly * 1.3);           // and does not without automation
    }

    // ── 21. MIDI parsing and the driver queue ──────────────────────────
    {
        MidiEvent event;
        CHECK(parseMidi({0x90, 60, 100}, event) && event.type == MidiEvent::NoteOn && event.note == 60);
        CHECK(parseMidi({0x90, 60, 0}, event) && event.type == MidiEvent::NoteOff);
        CHECK(parseMidi({0xB0, 64, 127}, event) && event.type == MidiEvent::ControlChange && event.controller == 64);
        CHECK(parseMidi({0xE0, 0x7F, 0x7F}, event) && event.type == MidiEvent::PitchBend && event.value > 0.99f);
        CHECK(!parseMidi({0xF8, 0, 0}, event));

        MidiInput input;
        input.inject(0x90, 61, 99);
        RawMidi raw;
        CHECK(input.pop(raw));
        CHECK(raw.status == 0x90 && raw.data1 == 61 && raw.data2 == 99);
        CHECK(!input.pop(raw));

        // The queue is bounded and never blocks: overflow is counted.
        for (int i = 0; i < 1100; ++i) input.inject(0x80, 60, 0);
        CHECK(input.dropped() > 0);
        int drained = 0;
        while (input.pop(raw)) ++drained;
        CHECK(drained == 1024);
    }

    // ── 22. live MIDI notes reach the native synth ─────────────────────
    {
        auto mixerOwner = std::make_unique<Mixer>();
        Mixer& mixer = *mixerOwner;
        mixer.prepare(kRate, kBlock);
        post(mixer, synthCommand(0, 0, 2, 8000.0f, 0.02f));
        render(mixer, 1); // drain the setup command

        mixer.liveNoteOn(0, 60, 1.0f);
        const auto held = render(mixer, 40);
        CHECK(rms(held, 0.01, 0.2) > 0.01);

        mixer.liveNoteOff(0, 60);
        const auto released = render(mixer, 80);
        CHECK(rms(released, 0.2, 0.3) < 0.005);

        mixer.liveNoteOn(0, 60, 1.0f);
        mixer.panic();
        const auto panicked = render(mixer, 80);
        CHECK(rms(panicked, 0.2, 0.3) < 0.005);
    }

    // ── 23. pitch bend and modulation change the sound ─────────────────
    {
        auto renderLive = [](float bend, float modulation) {
            auto mixerOwner = std::make_unique<Mixer>();
            Mixer& mixer = *mixerOwner;
            mixer.prepare(kRate, kBlock);
            post(mixer, synthCommand(0, 0, 2, 1200.0f, 0.05f));
            render(mixer, 1);
            mixer.liveNoteOn(0, 60, 1.0f);
            mixer.liveParameter(0, ParamPitchBend, bend);
            mixer.liveParameter(0, ParamModulation, modulation);
            return render(mixer, 40);
        };
        const auto centred = renderLive(0.0f, 0.0f);
        const auto bent = renderLive(1.0f, 0.0f);
        const auto modulated = renderLive(0.0f, 1.0f);
        double bendDifference = 0.0;
        double modDifference = 0.0;
        for (std::size_t i = 0; i < centred.size(); ++i) {
            bendDifference += std::fabs(centred[i] - bent[i]);
            modDifference += std::fabs(centred[i] - modulated[i]);
        }
        CHECK(bendDifference > 1.0);
        CHECK(modDifference > 1.0);
    }

    // ── 24. mixer routing and sends ─────────────────────────────────────
    {
        auto renderRouted = [](bool route, bool muteBus) {
            auto mixerOwner = std::make_unique<Mixer>();
            Mixer& mixer = *mixerOwner;
            mixer.prepare(kRate, kBlock);
            auto sample = tone(0.3, 440.0);
            Command add;
            add.type = CommandType::AddClip;
            add.clipId = 1;
            add.track = 0;
            add.buffer = sample.get();
            add.startFrame = 0;
            add.trimStartFrame = 0;
            add.lengthFrames = static_cast<std::int64_t>(sample->frames());
            add.gain = 1.0f;
            post(mixer, add);
            Command play;
            play.type = CommandType::Transport;
            play.flagA = true;
            post(mixer, play);
            if (route) {
                Command r;
                r.type = CommandType::SetRoute;
                r.track = 0;
                r.slot = 1;
                r.gain = 1.0f;
                r.flagA = true;
                post(mixer, r);
            }
            if (muteBus) {
                Command m;
                m.type = CommandType::SetTrack;
                m.track = 1;
                m.gain = 1.0f;
                m.flagA = true; // mute
                post(mixer, m);
            }
            return render(mixer, 40);
        };
        const double direct = rms(renderRouted(false, false), 0.05, 0.2);
        const double routed = rms(renderRouted(true, false), 0.05, 0.2);
        const double routedMuted = rms(renderRouted(true, true), 0.05, 0.2);
        CHECK(direct > 0.05);
        // Through the bus the signal passes a second constant-power pan stage
        // at centre (0.707), so it arrives at about 0.707 of the direct level -
        // not equal, and not silent.
        CHECK(routed > direct * 0.6);
        CHECK(routed < direct * 0.8);
        CHECK(routedMuted < 0.001);               // the bus really is in the path
    }
    {
        // A send duplicates: master gets the source and the aux return.
        auto renderSend = [](bool send) {
            auto mixerOwner = std::make_unique<Mixer>();
            Mixer& mixer = *mixerOwner;
            mixer.prepare(kRate, kBlock);
            auto sample = tone(0.3, 440.0);
            Command add;
            add.type = CommandType::AddClip;
            add.clipId = 1;
            add.track = 0;
            add.buffer = sample.get();
            add.startFrame = 0;
            add.trimStartFrame = 0;
            add.lengthFrames = static_cast<std::int64_t>(sample->frames());
            add.gain = 1.0f;
            post(mixer, add);
            Command play;
            play.type = CommandType::Transport;
            play.flagA = true;
            post(mixer, play);
            if (send) {
                Command s;
                s.type = CommandType::SetSend;
                s.track = 0;
                s.slot = 1;
                s.gain = 1.0f;
                s.flagA = true;
                post(mixer, s);
            }
            return render(mixer, 40);
        };
        CHECK(rms(renderSend(true), 0.05, 0.2) > rms(renderSend(false), 0.05, 0.2) * 1.3);
    }

    // ── 25. input monitoring and recording ──────────────────────────────
    {
        auto mixerOwner = std::make_unique<Mixer>();
        Mixer& mixer = *mixerOwner;
        mixer.prepare(kRate, kBlock);
        auto inputTone = tone(0.2, 440.0);

        Command inject;
        inject.type = CommandType::InputInject;
        inject.buffer = inputTone.get();
        post(mixer, inject);
        Command monitor;
        monitor.type = CommandType::InputMonitor;
        monitor.flagA = true;
        monitor.gain = 1.0f;
        post(mixer, monitor);

        const auto monitored = render(mixer, 40);
        CHECK(rms(monitored, 0.01, 0.15) > 0.01);

        // With the monitor off the input is inaudible but still recorded.
        Command off;
        off.type = CommandType::InputMonitor;
        off.flagA = false;
        post(mixer, off);
        Command record;
        record.type = CommandType::InputRecord;
        record.flagA = true;
        post(mixer, record);
        Command inject2;
        inject2.type = CommandType::InputInject;
        inject2.buffer = inputTone.get();
        post(mixer, inject2);

        const auto whileRecording = render(mixer, 40);
        CHECK(rms(whileRecording, 0.01, 0.15) < 0.0001);

        Command stop;
        stop.type = CommandType::InputRecord;
        stop.flagA = false;
        post(mixer, stop);
        render(mixer, 1);

        std::vector<float> recorded;
        const std::size_t recordedFrames = mixer.takeRecorded(recorded);
        CHECK(recordedFrames > 0);
        CHECK(recorded.size() == recordedFrames * 2);
        float peak = 0.0f;
        for (const float sample : recorded) peak = (std::max)(peak, std::fabs(sample));
        CHECK(peak > 0.1f); // the injected tone really landed in the take
    }

    // ── 26. a sidechain key drives the compressor ───────────────────────
    {
        auto keyedRms = [](bool keyed) {
            auto mixerOwner = std::make_unique<Mixer>();
            Mixer& mixer = *mixerOwner;
            mixer.prepare(kRate, kBlock);

            // Track 0: the key, loud but muted so only the target is heard.
            auto key = tone(0.4, 110.0, 1.0f);
            Command addKey;
            addKey.type = CommandType::AddClip;
            addKey.clipId = 1;
            addKey.track = 0;
            addKey.buffer = key.get();
            addKey.lengthFrames = static_cast<std::int64_t>(key->frames());
            post(mixer, addKey);
            Command muteKey;
            muteKey.type = CommandType::SetTrack;
            muteKey.track = 0;
            muteKey.gain = 1.0f;
            muteKey.flagA = true; // mute
            post(mixer, muteKey);

            // Track 1: a quiet target, through a compressor. Quiet enough that
            // it cannot cross the threshold on its own - only the key can.
            auto target = tone(0.4, 440.0, 0.02f);
            Command addTarget;
            addTarget.type = CommandType::AddClip;
            addTarget.clipId = 2;
            addTarget.track = 1;
            addTarget.buffer = target.get();
            addTarget.lengthFrames = static_cast<std::int64_t>(target->frames());
            post(mixer, addTarget);

            auto compressor = std::unique_ptr<InsertProcessor>(
                createNativeEffect(NativeEffectKind::Compressor, kRate, kBlock));
            compressor->setParameter(0, -30.0f); // threshold
            compressor->setParameter(1, 10.0f);  // ratio
            compressor->setParameter(2, 1.0f);   // attack ms
            compressor->setParameter(3, 50.0f);  // release ms
            Command insert;
            insert.type = CommandType::SetInsert;
            insert.track = 1;
            insert.slot = 0;
            insert.insert = compressor.get();
            post(mixer, insert);

            if (keyed) {
                Command sidechain;
                sidechain.type = CommandType::SetSidechain;
                sidechain.track = 1;
                sidechain.slot = 0;
                sidechain.value = 0; // key from track 0
                post(mixer, sidechain);
            }
            Command play;
            play.type = CommandType::Transport;
            play.flagA = true;
            post(mixer, play);

            return rms(render(mixer, 60), 0.1, 0.3);
        };

        const double withoutKey = keyedRms(false);
        const double withKey = keyedRms(true);
        CHECK(withoutKey > 0.005);
        CHECK(withKey < withoutKey * 0.5); // the key pulled the target down
    }

    // ── 27. automation reaches inserts with an intra-block offset ─────
    {
        // Records what the mixer delivered, so the sample offset is checked
        // where the plugin would receive it.
        struct RecordingInsert final : InsertProcessor {
            struct Move { int index; float value; int offset; };
            std::vector<Move> moves;
            void process(float* const*, int, std::uint32_t) override {}
            void reset(double, std::uint32_t) override {}
            const char* name() const override { return "recording"; }
            void setParameter(int index, float value) override { moves.push_back({index, value, 0}); }
            void setParameterAt(int index, float value, int offset) override { moves.push_back({index, value, offset}); }
        };

        RecordingInsert insert;
        auto mixerOwner = std::make_unique<Mixer>();
        Mixer& mixer = *mixerOwner;
        mixer.prepare(kRate, kBlock);

        Command add;
        add.type = CommandType::SetInsert;
        add.track = 0;
        add.slot = 0;
        add.insert = &insert;
        post(mixer, add);

        Command lane;
        lane.type = CommandType::AutoLane;
        lane.automationId = 9;
        lane.automationKind = static_cast<int>(AutomationTargetKind::Effect);
        lane.track = 0;
        lane.slot = 0;
        lane.paramIndex = 0;
        lane.automationStart = 0.0;
        lane.automationLength = 1.0;
        lane.flagA = false; // no loop
        lane.flagB = true;
        post(mixer, lane);

        Command from;
        from.type = CommandType::AutoPoint;
        from.automationId = 9;
        from.automationPosition = 0.0;
        from.automationValue = 0.2f;
        from.automationCurve = static_cast<int>(AutomationCurve::Linear);
        post(mixer, from);

        Command to;
        to.type = CommandType::AutoPoint;
        to.automationId = 9;
        to.automationPosition = 0.004; // 4 ms into the 1 s clip
        to.automationValue = 0.8f;
        to.automationCurve = static_cast<int>(AutomationCurve::Linear);
        post(mixer, to);

        render(mixer, 1); // one 256-frame block = 5.33 ms

        CHECK(!insert.moves.empty());
        if (!insert.moves.empty()) CHECK(insert.moves.front().offset == 0);
        bool sawBoundary = false;
        for (const auto& move : insert.moves) {
            if (std::fabs(move.value - 0.8f) < 0.001f) {
                sawBoundary = true;
                CHECK(move.offset == 192); // 0.004 s * 48000, not the block start
            }
        }
        CHECK(sawBoundary);
    }

    std::printf(failures == 0 ? "\nall engine tests passed\n" : "\n%d engine test(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}
