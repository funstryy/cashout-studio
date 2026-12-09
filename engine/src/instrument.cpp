#include "instrument.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>

namespace cashout {
namespace {

constexpr float kPi = 3.14159265358979f;

// State-variable filter: one multiply-add pair per sample, stable under
// modulation, and it gives low/high/band from the same state. `f` is the
// frequency coefficient (0..~0.9) and `q` the damping (1/Q).
struct Svf {
    float low{0.0f};
    float band{0.0f};

    void reset() { low = band = 0.0f; }

    float process(float input, float f, float q, int type) {
        low += f * band;
        const float high = input - low - q * band;
        band += f * high;
        if (type == 1) return high;
        if (type == 2) return band;
        return low;
    }
};

float oscillator(int waveform, float phase) {
    // phase in [0,1)
    switch (waveform) {
        case 0: return std::sin(phase * 2.0f * kPi);
        case 1: return 1.0f - 4.0f * std::fabs(phase - 0.5f);
        case 3: return phase < 0.5f ? 1.0f : -1.0f;
        case 2:
        default: return phase * 2.0f - 1.0f;
    }
}

// Linear ADSR. Attack and decay are increments, release is a one-pole toward
// zero, which always fades out completely instead of hanging at a residue.
struct Envelope {
    enum Stage { Idle, Attack, Decay, Sustain, Release };

    Stage stage{Idle};
    float level{0.0f};
    float attack{0.005f}, decay{0.12f}, sustain{0.7f}, release{0.18f};
    double sampleRate{48000.0};

    bool active() const { return stage != Idle; }

    void start() {
        stage = Attack;
        level = 0.0f;
    }

    void releaseNow() {
        if (stage != Idle && stage != Release) stage = Release;
    }

    float tick() {
        const auto rate = static_cast<float>(sampleRate);
        switch (stage) {
            case Attack:
                level += 1.0f / ((std::max)(0.0005f, attack) * rate);
                if (level >= 1.0f) { level = 1.0f; stage = Decay; }
                break;
            case Decay:
                level -= (1.0f - sustain) / ((std::max)(0.0005f, decay) * rate);
                if (level <= sustain) { level = sustain; stage = Sustain; }
                break;
            case Sustain:
                break;
            case Release:
                level -= level / ((std::max)(0.0005f, release) * rate);
                if (level < 0.0002f) { level = 0.0f; stage = Idle; }
                break;
            case Idle:
            default:
                break;
        }
        return level;
    }
};

// ───────────────────────── sampler ─────────────────────────

constexpr int kSamplerVoices = 64;

struct SamplerVoice {
    double position{0.0};
    double rate{1.0};
    float gain{0.0f};
    std::int64_t remaining{-1};
    std::uint32_t startOffset{0};
    bool active{false};
};

class SamplerInstrument final : public Instrument {
public:
    explicit SamplerInstrument(const AudioBuffer* sample) : sample_(sample) {}

    void prepare(double sampleRate) override { sampleRate_ = sampleRate > 0 ? sampleRate : 48000.0; }

    void noteOn(int key, float velocity, std::int64_t lengthFrames, std::uint32_t offset) override {
        if (sample_ == nullptr) return;
        int index = -1;
        for (int i = 0; i < kSamplerVoices; ++i) {
            const int candidate = (cursor_ + i) % kSamplerVoices;
            if (!voices_[candidate].active) { index = candidate; break; }
        }
        if (index < 0) index = cursor_;
        cursor_ = (index + 1) % kSamplerVoices;

        auto& voice = voices_[index];
        voice.position = 0.0;
        voice.rate = std::pow(2.0, (key - 60) / 12.0 + pitch_ / 12.0);
        voice.gain = (std::max)(0.0f, (std::min)(1.0f, velocity)) * gain_;
        voice.remaining = lengthFrames > 0 ? lengthFrames : -1;
        voice.startOffset = offset;
        voice.active = true;
    }

    void noteOff(int) override {
        // One-shots ring out, as they always have; the length cuts them.
    }

    void allNotesOff() override {
        for (auto& voice : voices_) voice.active = false;
    }

    void render(float* left, float* right, std::uint32_t frames, float gainL, float gainR) override {
        if (sample_ == nullptr) return;
        const int sourceChannels = sample_->channelCount();
        if (sourceChannels <= 0) return;
        const auto& planeL = sample_->channels[0];
        const auto& planeR = sample_->channels[sourceChannels > 1 ? 1 : 0];
        const auto sourceFrames = static_cast<std::int64_t>(planeL.size());

        for (auto& voice : voices_) {
            if (!voice.active) continue;
            for (std::uint32_t i = voice.startOffset; i < frames; ++i) {
                const auto index = static_cast<std::int64_t>(voice.position);
                if (index < 0 || index + 1 >= sourceFrames) { voice.active = false; break; }
                const float fraction = static_cast<float>(voice.position - static_cast<double>(index));
                const float sL = planeL[index] + (planeL[index + 1] - planeL[index]) * fraction;
                const float sR = planeR[index] + (planeR[index + 1] - planeR[index]) * fraction;
                left[i] += sL * voice.gain * gainL;
                right[i] += sR * voice.gain * gainR;
                voice.position += voice.rate;
                if (voice.remaining > 0 && --voice.remaining == 0) { voice.active = false; break; }
            }
            voice.startOffset = 0;
        }
    }

    void setParameter(int index, float value) override {
        if (index == ParamGain) gain_ = (std::max)(0.0f, value);
        else if (index == ParamPitch) pitch_ = value;
    }

    void applyState(const InstrumentState& state) override {
        gain_ = state.gain;
        pitch_ = state.pitchSemitones;
    }

    InstrumentState state() const override {
        InstrumentState s;
        s.kind = InstrumentKind::Sampler;
        s.gain = gain_;
        s.pitchSemitones = pitch_;
        return s;
    }

    int activeVoices() const override {
        int count = 0;
        for (const auto& voice : voices_) if (voice.active) ++count;
        return count;
    }

    InstrumentKind kind() const override { return InstrumentKind::Sampler; }
    const char* name() const override { return "Sampler"; }
    void reset() override { for (auto& voice : voices_) voice = SamplerVoice{}; cursor_ = 0; }

private:
    const AudioBuffer* sample_{nullptr};
    SamplerVoice voices_[kSamplerVoices];
    int cursor_{0};
    float gain_{1.0f};
    float pitch_{0.0f};
    double sampleRate_{48000.0};
};

// ───────────────────────── synthesizer ─────────────────────────

constexpr int kSynthVoices = 32;

struct SynthVoice {
    bool active{false};
    int key{60};
    float velocity{1.0f};
    double phase1{0.0}, phase2{0.0};
    double inc1{0.0}, inc2{0.0};
    Envelope env;
    Svf filter;
    std::int64_t remaining{-1};
    std::uint32_t startOffset{0};
};

class SynthInstrument final : public Instrument {
public:
    void prepare(double sampleRate) override {
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000.0;
        for (auto& voice : voices_) {
            voice.env.sampleRate = sampleRate_;
            voice = SynthVoice{};
            voice.env.sampleRate = sampleRate_;
        }
    }

    void noteOn(int key, float velocity, std::int64_t lengthFrames, std::uint32_t offset) override {
        int index = -1;
        for (int i = 0; i < kSynthVoices; ++i) {
            const int candidate = (cursor_ + i) % kSynthVoices;
            if (!voices_[candidate].active) { index = candidate; break; }
        }
        if (index < 0) index = cursor_; // steal the oldest in the round-robin
        cursor_ = (index + 1) % kSynthVoices;

        auto& voice = voices_[index];
        voice = SynthVoice{};
        voice.active = true;
        voice.key = key;
        voice.velocity = (std::max)(0.0f, (std::min)(1.0f, velocity));
        voice.remaining = lengthFrames > 0 ? lengthFrames : -1;
        voice.startOffset = offset;

        const double frequency = 440.0 * std::pow(2.0, (key - 69 + octave_ * 12) / 12.0);
        const double spread = std::pow(2.0, detuneCents_ / 1200.0);
        voice.inc1 = frequency / sampleRate_;
        voice.inc2 = frequency * spread / sampleRate_;

        voice.env.sampleRate = sampleRate_;
        voice.env.attack = attack_;
        voice.env.decay = decay_;
        voice.env.sustain = sustain_;
        voice.env.release = release_;
        voice.env.start();
        voice.filter.reset();
    }

    void noteOff(int key) override {
        for (auto& voice : voices_) {
            if (voice.active && voice.key == key) voice.env.releaseNow();
        }
    }

    void allNotesOff() override {
        for (auto& voice : voices_) voice.env.releaseNow();
    }

    void render(float* left, float* right, std::uint32_t frames, float gainL, float gainR) override {
        const float pitchFactor = std::pow(2.0f, pitchBend_ * 2.0f / 12.0f);
        const float f = frequencyCoefficient(cutoff_ + modulation_ * 5000.0f);
        const float q = damping();

        for (auto& voice : voices_) {
            if (!voice.active) continue;
            for (std::uint32_t i = voice.startOffset; i < frames; ++i) {
                const float level = voice.env.tick();
                if (!voice.env.active()) { voice.active = false; break; }

                const float sample =
                    (oscillator(waveform_, static_cast<float>(voice.phase1)) +
                     oscillator(waveform_, static_cast<float>(voice.phase2))) * 0.5f;
                voice.phase1 += voice.inc1 * pitchFactor;
                if (voice.phase1 >= 1.0) voice.phase1 -= 1.0;
                voice.phase2 += voice.inc2 * pitchFactor;
                if (voice.phase2 >= 1.0) voice.phase2 -= 1.0;

                const float filtered = voice.filter.process(sample, f, q, filterType_);
                const float out = filtered * level * voice.velocity * gain_;
                left[i] += out * gainL;
                right[i] += out * gainR;

                if (voice.remaining > 0 && --voice.remaining == 0) voice.env.releaseNow();
            }
            voice.startOffset = 0;
        }
    }

    void setParameter(int index, float value) override {
        switch (index) {
            case ParamWaveform: waveform_ = (std::max)(0, (std::min)(3, static_cast<int>(value))); break;
            case ParamOctave: octave_ = (std::max)(-4, (std::min)(4, static_cast<int>(value))); break;
            case ParamDetune: detuneCents_ = (std::max)(0.0f, (std::min)(100.0f, value)); break;
            case ParamAttack: attack_ = (std::max)(0.0005f, value); break;
            case ParamDecay: decay_ = (std::max)(0.0005f, value); break;
            case ParamSustain: sustain_ = (std::max)(0.0f, (std::min)(1.0f, value)); break;
            case ParamRelease: release_ = (std::max)(0.0005f, value); break;
            case ParamCutoff: cutoff_ = (std::max)(20.0f, (std::min)(static_cast<float>(sampleRate_ * 0.45), value)); break;
            case ParamResonance: resonance_ = (std::max)(0.0f, (std::min)(1.0f, value)); break;
            case ParamFilterType: filterType_ = (std::max)(0, (std::min)(2, static_cast<int>(value))); break;
            case ParamGain: gain_ = (std::max)(0.0f, value); break;
            case ParamPitchBend: pitchBend_ = (std::max)(-1.0f, (std::min)(1.0f, value)); break;
            case ParamModulation: modulation_ = (std::max)(0.0f, (std::min)(1.0f, value)); break;
            default: break;
        }
        // Envelope changes reach the voices that are already sounding.
        for (auto& voice : voices_) {
            voice.env.attack = attack_;
            voice.env.decay = decay_;
            voice.env.sustain = sustain_;
            voice.env.release = release_;
        }
    }

    void applyState(const InstrumentState& state) override {
        setParameter(ParamWaveform, static_cast<float>(state.waveform));
        setParameter(ParamOctave, static_cast<float>(state.octave));
        setParameter(ParamDetune, state.detuneCents);
        setParameter(ParamAttack, state.attack);
        setParameter(ParamDecay, state.decay);
        setParameter(ParamSustain, state.sustain);
        setParameter(ParamRelease, state.release);
        setParameter(ParamCutoff, state.cutoff);
        setParameter(ParamResonance, state.resonance);
        setParameter(ParamFilterType, static_cast<float>(state.filterType));
        setParameter(ParamGain, state.gain);
    }

    InstrumentState state() const override {
        InstrumentState s;
        s.kind = InstrumentKind::Synth;
        s.waveform = waveform_;
        s.octave = octave_;
        s.detuneCents = detuneCents_;
        s.attack = attack_;
        s.decay = decay_;
        s.sustain = sustain_;
        s.release = release_;
        s.cutoff = cutoff_;
        s.resonance = resonance_;
        s.filterType = filterType_;
        s.gain = gain_;
        return s;
    }

    int activeVoices() const override {
        int count = 0;
        for (const auto& voice : voices_) if (voice.active) ++count;
        return count;
    }

    InstrumentKind kind() const override { return InstrumentKind::Synth; }
    const char* name() const override { return "Synth"; }

    void reset() override {
        for (auto& voice : voices_) {
            voice = SynthVoice{};
            voice.env.sampleRate = sampleRate_;
        }
        cursor_ = 0;
    }

private:
    float frequencyCoefficient(float cutoff) const {
        const float normalized = (std::max)(20.0f, (std::min)(static_cast<float>(sampleRate_ * 0.45), cutoff));
        return (std::min)(0.9f, 2.0f * static_cast<float>(std::sin(kPi * normalized / sampleRate_)));
    }
    float damping() const {
        // resonance 0 -> gentle, 1 -> ringing but short of self-oscillation
        return (std::max)(0.15f, 2.0f * (1.0f - resonance_ * 0.92f));
    }

    SynthVoice voices_[kSynthVoices];
    int cursor_{0};
    int waveform_{2};
    int octave_{0};
    float detuneCents_{8.0f};
    float attack_{0.005f}, decay_{0.12f}, sustain_{0.7f}, release_{0.18f};
    float cutoff_{4000.0f}, resonance_{0.7f};
    int filterType_{0};
    float gain_{0.7f};
    float pitchBend_{0.0f};
    float modulation_{0.0f};
    double sampleRate_{48000.0};
};

const InstrumentDescriptor kCatalog[] = {
    {InstrumentKind::Sampler, "sampler", "Sampler"},
    {InstrumentKind::Synth, "synth", "Cashout Synth"},
};

} // namespace

const InstrumentDescriptor* instrumentCatalog(int& count) {
    count = static_cast<int>(sizeof(kCatalog) / sizeof(kCatalog[0]));
    return kCatalog;
}

Instrument* createInstrument(InstrumentKind kind, const AudioBuffer* sample) {
    if (kind == InstrumentKind::Synth) return new SynthInstrument();
    return new SamplerInstrument(sample);
}

Instrument* createInstrumentFromState(const InstrumentState& state, const AudioBuffer* sample) {
    Instrument* instrument = createInstrument(state.kind, sample);
    if (instrument != nullptr) instrument->applyState(state);
    return instrument;
}

std::string serializeInstrumentState(const InstrumentState& state) {
    std::ostringstream out;
    out << "kind=" << (state.kind == InstrumentKind::Synth ? "synth" : "sampler")
        << ";waveform=" << state.waveform
        << ";octave=" << state.octave
        << ";detune=" << state.detuneCents
        << ";attack=" << state.attack
        << ";decay=" << state.decay
        << ";sustain=" << state.sustain
        << ";release=" << state.release
        << ";cutoff=" << state.cutoff
        << ";resonance=" << state.resonance
        << ";filter=" << state.filterType
        << ";gain=" << state.gain
        << ";pitch=" << state.pitchSemitones;
    return out.str();
}

bool parseInstrumentState(const std::string& text, InstrumentState& state) {
    if (text.empty()) return false;
    std::map<std::string, std::string> fields;
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t end = text.find(';', start);
        const std::string pair = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
        const std::size_t eq = pair.find('=');
        if (eq != std::string::npos) fields[pair.substr(0, eq)] = pair.substr(eq + 1);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (fields.empty()) return false;

    InstrumentState parsed;
    try {
        if (fields.count("kind")) parsed.kind = fields["kind"] == "synth" ? InstrumentKind::Synth : InstrumentKind::Sampler;
        if (fields.count("waveform")) parsed.waveform = std::stoi(fields["waveform"]);
        if (fields.count("octave")) parsed.octave = std::stoi(fields["octave"]);
        if (fields.count("detune")) parsed.detuneCents = std::stof(fields["detune"]);
        if (fields.count("attack")) parsed.attack = std::stof(fields["attack"]);
        if (fields.count("decay")) parsed.decay = std::stof(fields["decay"]);
        if (fields.count("sustain")) parsed.sustain = std::stof(fields["sustain"]);
        if (fields.count("release")) parsed.release = std::stof(fields["release"]);
        if (fields.count("cutoff")) parsed.cutoff = std::stof(fields["cutoff"]);
        if (fields.count("resonance")) parsed.resonance = std::stof(fields["resonance"]);
        if (fields.count("filter")) parsed.filterType = std::stoi(fields["filter"]);
        if (fields.count("gain")) parsed.gain = std::stof(fields["gain"]);
        if (fields.count("pitch")) parsed.pitchSemitones = std::stof(fields["pitch"]);
    } catch (const std::exception&) {
        return false;
    }
    state = parsed;
    return true;
}

} // namespace cashout
