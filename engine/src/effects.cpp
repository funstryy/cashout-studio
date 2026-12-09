#include "effects.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace cashout {
namespace {

constexpr float kPi = 3.14159265358979f;

inline float clampf(float v, float lo, float hi) { return (std::max)(lo, (std::min)(hi, v)); }

// Direct-form II biquad, RBJ designs.
struct Biquad {
    float b0{1}, b1{0}, b2{0}, a1{0}, a2{0}, z1{0}, z2{0};

    void reset() { z1 = z2 = 0; }

    float process(float x) {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    // type: 0 peak, 1 low shelf, 2 high shelf, 3 low-pass, 4 high-pass, 5 band-pass
    void design(int type, double sampleRate, double frequency, double q, double gainDb) {
        const double f = (std::max)(10.0, (std::min)(sampleRate * 0.45, frequency));
        const double w = 2.0 * 3.14159265358979 * f / sampleRate;
        const double cw = std::cos(w), sw = std::sin(w);
        const double alpha = sw / (2.0 * (std::max)(0.05, q));
        const double A = std::pow(10.0, gainDb / 40.0);
        double nb0 = 1, nb1 = 0, nb2 = 0, na0 = 1, na1 = 0, na2 = 0;
        switch (type) {
            case 3:
                nb0 = (1 - cw) / 2; nb1 = 1 - cw; nb2 = (1 - cw) / 2;
                na0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha; break;
            case 4:
                nb0 = (1 + cw) / 2; nb1 = -(1 + cw); nb2 = (1 + cw) / 2;
                na0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha; break;
            case 5:
                nb0 = alpha; nb1 = 0; nb2 = -alpha;
                na0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha; break;
            case 1: {
                const double sq = 2.0 * std::sqrt(A) * alpha;
                nb0 = A * ((A + 1) - (A - 1) * cw + sq);
                nb1 = 2 * A * ((A - 1) - (A + 1) * cw);
                nb2 = A * ((A + 1) - (A - 1) * cw - sq);
                na0 = (A + 1) + (A - 1) * cw + sq;
                na1 = -2 * ((A - 1) + (A + 1) * cw);
                na2 = (A + 1) + (A - 1) * cw - sq;
                break;
            }
            case 2: {
                const double sq = 2.0 * std::sqrt(A) * alpha;
                nb0 = A * ((A + 1) + (A - 1) * cw + sq);
                nb1 = -2 * A * ((A - 1) + (A + 1) * cw);
                nb2 = A * ((A + 1) + (A - 1) * cw - sq);
                na0 = (A + 1) - (A - 1) * cw + sq;
                na1 = 2 * ((A - 1) - (A + 1) * cw);
                na2 = (A + 1) - (A - 1) * cw - sq;
                break;
            }
            default: {
                nb0 = 1 + alpha * A; nb1 = -2 * cw; nb2 = 1 - alpha * A;
                na0 = 1 + alpha / A; na1 = -2 * cw; na2 = 1 - alpha / A;
            }
        }
        b0 = static_cast<float>(nb0 / na0);
        b1 = static_cast<float>(nb1 / na0);
        b2 = static_cast<float>(nb2 / na0);
        a1 = static_cast<float>(na1 / na0);
        a2 = static_cast<float>(na2 / na0);
    }
};

constexpr int kMaxParams = 8;

class NativeEffectBase : public InsertProcessor {
public:
    void process(float* const* channels, int channelCount, std::uint32_t frames) override {
        if (bypassed_ || channelCount <= 0 || channels == nullptr) return;
        processImpl(channels, channelCount, frames);
    }

    void reset(double sampleRate, std::uint32_t maxFrames) override {
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000.0;
        maxFrames_ = maxFrames;
        resetImpl();
    }

    void setParameter(int index, float value) override {
        if (index < 0 || index >= kMaxParams) return;
        params_[index] = value;
    }

    void setBypassed(bool bypassed) override { bypassed_ = bypassed; }

protected:
    virtual void processImpl(float* const* channels, int channelCount, std::uint32_t frames) = 0;
    virtual void resetImpl() {}

    float param(int index, float fallback) const {
        return index >= 0 && index < kMaxParams ? params_[index] : fallback;
    }

    float params_[kMaxParams]{};
    bool bypassed_{false};
    double sampleRate_{48000.0};
    std::uint32_t maxFrames_{512};
};

// ─────────────────────────── EQ ───────────────────────────
class EqEffect final : public NativeEffectBase {
public:
    EqEffect() { params_[0] = 0; params_[1] = 0; params_[2] = 0; params_[3] = 1000; }
    const char* name() const override { return "Parametric EQ"; }

protected:
    void resetImpl() override { low_.reset(); mid_.reset(); high_.reset(); }
    void processImpl(float* const* channels, int channelCount, std::uint32_t frames) override {
        low_.design(1, sampleRate_, 220, 0.7, param(0, 0));
        mid_.design(0, sampleRate_, param(3, 1000), 0.9, param(1, 0));
        high_.design(2, sampleRate_, 4200, 0.7, param(2, 0));
        for (int c = 0; c < (std::min)(2, channelCount); ++c) {
            float* plane = channels[c];
            for (std::uint32_t i = 0; i < frames; ++i) {
                float x = plane[i];
                x = low_.process(x);
                x = mid_.process(x);
                x = high_.process(x);
                plane[i] = x;
            }
        }
    }

private:
    Biquad low_, mid_, high_;
};

// ──────────────────────── compressor ────────────────────────
class CompressorEffect final : public NativeEffectBase {
public:
    CompressorEffect() { params_[0] = -18; params_[1] = 4; params_[2] = 5; params_[3] = 120; params_[4] = 0; }
    const char* name() const override { return "Compressor"; }

    void setSidechain(const float* left, const float* right, std::uint32_t frames) override {
        sidechainLeft_ = left;
        sidechainRight_ = right;
        sidechainFrames_ = frames;
    }

protected:
    void resetImpl() override { envelope_ = 0; }
    void processImpl(float* const* channels, int channelCount, std::uint32_t frames) override {
        const float threshold = std::pow(10.0f, param(0, -18) / 20.0f);
        const float ratio = (std::max)(1.0f, param(1, 4));
        const float attack = std::exp(-1.0f / static_cast<float>(sampleRate_ * (std::max)(0.1f, param(2, 5)) / 1000.0f));
        const float release = std::exp(-1.0f / static_cast<float>(sampleRate_ * (std::max)(1.0f, param(3, 120)) / 1000.0f));
        const float makeup = std::pow(10.0f, param(4, 0) / 20.0f);
        float* left = channels[0];
        float* right = channelCount > 1 ? channels[1] : nullptr;
        const bool keyed = sidechainLeft_ != nullptr && sidechainFrames_ >= frames;
        for (std::uint32_t i = 0; i < frames; ++i) {
            float level = (std::max)(std::fabs(left[i]), right ? std::fabs(right[i]) : 0.0f);
            if (keyed) {
                // The key drives the detector, the track is what gets turned
                // down: that is the whole of a sidechain compressor.
                level = (std::max)(level, (std::max)(std::fabs(sidechainLeft_[i]),
                                                    sidechainRight_ ? std::fabs(sidechainRight_[i]) : 0.0f));
            }
            const float coefficient = level > envelope_ ? attack : release;
            envelope_ = coefficient * envelope_ + (1.0f - coefficient) * level;
            float gain = 1.0f;
            if (envelope_ > threshold && envelope_ > 0.0f) {
                gain = std::pow(envelope_ / threshold, 1.0f / ratio - 1.0f);
            }
            left[i] *= gain * makeup;
            if (right) right[i] *= gain * makeup;
        }
    }

private:
    float envelope_{0};
    const float* sidechainLeft_{nullptr};
    const float* sidechainRight_{nullptr};
    std::uint32_t sidechainFrames_{0};
};

// ───────────────────────── limiter ─────────────────────────
class LimiterEffect final : public NativeEffectBase {
public:
    LimiterEffect() { params_[0] = 0.95f; params_[1] = 60; }
    const char* name() const override { return "Limiter"; }

protected:
    void resetImpl() override { envelope_ = 0; }
    void processImpl(float* const* channels, int channelCount, std::uint32_t frames) override {
        const float ceiling = clampf(param(0, 0.95f), 0.05f, 1.0f);
        const float release = std::exp(-1.0f / static_cast<float>(sampleRate_ * (std::max)(1.0f, param(1, 60)) / 1000.0f));
        float* left = channels[0];
        float* right = channelCount > 1 ? channels[1] : nullptr;
        for (std::uint32_t i = 0; i < frames; ++i) {
            const float level = (std::max)(std::fabs(left[i]), right ? std::fabs(right[i]) : 0.0f);
            envelope_ = (std::max)(level, envelope_ * release);
            const float gain = envelope_ > ceiling ? ceiling / envelope_ : 1.0f;
            left[i] = clampf(left[i] * gain, -ceiling, ceiling);
            if (right) right[i] = clampf(right[i] * gain, -ceiling, ceiling);
        }
    }

private:
    float envelope_{0};
};

// ────────────────────────── reverb ──────────────────────────
class ReverbEffect final : public NativeEffectBase {
public:
    ReverbEffect() { params_[0] = 0.5f; params_[1] = 0.3f; params_[2] = 0.4f; }
    const char* name() const override { return "Reverb"; }

protected:
    void resetImpl() override {
        const auto size = static_cast<std::size_t>(sampleRate_ * 0.08);
        for (auto& comb : combs_) { comb.assign(size, 0.0f); combIndex_ = 0; }
        for (auto& allpass : allpasses_) allpass.assign(static_cast<std::size_t>(sampleRate_ * 0.01), 0.0f);
        for (auto& filter : combFilter_) filter = 0.0f;
        allpassIndex_ = 0;
    }

    void processImpl(float* const* channels, int channelCount, std::uint32_t frames) override {
        const float size = clampf(param(0, 0.5f), 0.05f, 1.0f);
        const float mix = clampf(param(1, 0.3f), 0.0f, 1.0f);
        const float damping = clampf(param(2, 0.4f), 0.0f, 0.95f);
        static const int kCombLengths[4] = {1557, 1617, 1491, 1422};
        static const int kAllpassLengths[2] = {225, 556};
        const double scale = sampleRate_ / 44100.0;

        float* left = channels[0];
        float* right = channelCount > 1 ? channels[1] : nullptr;
        for (std::uint32_t i = 0; i < frames; ++i) {
            const float dry = (left[i] + (right ? right[i] : left[i])) * 0.5f;
            float wet = 0.0f;
            for (int c = 0; c < 4; ++c) {
                auto& buffer = combs_[c];
                if (buffer.empty()) continue;
                const auto length = static_cast<std::size_t>((std::min)(buffer.size(), static_cast<std::size_t>(kCombLengths[c] * scale * (0.5 + size))));
                if (length == 0) continue;
                const std::size_t index = combIndex_ % length;
                const float delayed = buffer[index];
                combFilter_[c] = delayed * (1.0f - damping) + combFilter_[c] * damping;
                buffer[index] = dry + combFilter_[c] * 0.8f;
                wet += delayed;
            }
            ++combIndex_;
            wet *= 0.25f;
            for (int a = 0; a < 2; ++a) {
                auto& buffer = allpasses_[a];
                if (buffer.empty()) continue;
                const auto length = static_cast<std::size_t>((std::min)(buffer.size(), static_cast<std::size_t>(kAllpassLengths[a] * scale)));
                if (length == 0) continue;
                const std::size_t index = allpassIndex_ % length;
                const float delayed = buffer[index];
                const float out = -wet + delayed;
                buffer[index] = wet + delayed * 0.5f;
                wet = out;
            }
            ++allpassIndex_;
            left[i] = left[i] * (1.0f - mix) + wet * mix;
            if (right) right[i] = right[i] * (1.0f - mix) + wet * mix;
        }
    }

private:
    std::vector<float> combs_[4];
    std::vector<float> allpasses_[2];
    float combFilter_[4]{};
    std::size_t combIndex_{0};
    std::size_t allpassIndex_{0};
};

// ─────────────────────────── delay ───────────────────────────
class DelayEffect final : public NativeEffectBase {
public:
    DelayEffect() { params_[0] = 0.3f; params_[1] = 0.35f; params_[2] = 0.3f; }
    const char* name() const override { return "Delay"; }

protected:
    void resetImpl() override {
        const auto size = static_cast<std::size_t>(sampleRate_ * 2.0);
        line_.assign(size, 0.0f);
        writeIndex_ = 0;
    }

    void processImpl(float* const* channels, int channelCount, std::uint32_t frames) override {
        if (line_.empty()) return;
        const float time = clampf(param(0, 0.3f), 0.01f, 1.9f);
        const float feedback = clampf(param(1, 0.35f), 0.0f, 0.95f);
        const float mix = clampf(param(2, 0.3f), 0.0f, 1.0f);
        const auto delayFrames = static_cast<std::size_t>(time * sampleRate_);
        float* left = channels[0];
        float* right = channelCount > 1 ? channels[1] : nullptr;
        for (std::uint32_t i = 0; i < frames; ++i) {
            const std::size_t readIndex = (writeIndex_ + line_.size() - delayFrames) % line_.size();
            const float delayed = line_[readIndex];
            const float input = (left[i] + (right ? right[i] : left[i])) * 0.5f;
            line_[writeIndex_] = input + delayed * feedback;
            writeIndex_ = (writeIndex_ + 1) % line_.size();
            left[i] = left[i] * (1.0f - mix) + delayed * mix;
            if (right) right[i] = right[i] * (1.0f - mix) + delayed * mix;
        }
    }

private:
    std::vector<float> line_;
    std::size_t writeIndex_{0};
};

// ─────────────────────────── filter ───────────────────────────
class FilterEffect final : public NativeEffectBase {
public:
    FilterEffect() { params_[0] = 1200; params_[1] = 0.7f; params_[2] = 0; }
    const char* name() const override { return "Filter"; }

protected:
    void resetImpl() override { filter_.reset(); }
    void processImpl(float* const* channels, int channelCount, std::uint32_t frames) override {
        filter_.design(3 + (std::max)(0, (std::min)(2, static_cast<int>(param(2, 0)))), sampleRate_,
                       param(0, 1200), (std::max)(0.1f, param(1, 0.7f)), 0.0);
        for (int c = 0; c < (std::min)(2, channelCount); ++c) {
            float* plane = channels[c];
            for (std::uint32_t i = 0; i < frames; ++i) plane[i] = filter_.process(plane[i]);
        }
    }

private:
    Biquad filter_;
};

// ──────────────────────── distortion ────────────────────────
class DistortionEffect final : public NativeEffectBase {
public:
    DistortionEffect() { params_[0] = 8; params_[1] = 1.0f; }
    const char* name() const override { return "Distortion"; }

protected:
    void processImpl(float* const* channels, int channelCount, std::uint32_t frames) override {
        const float drive = (std::max)(1.0f, param(0, 8));
        const float mix = clampf(param(1, 1.0f), 0.0f, 1.0f);
        const float norm = 1.0f / std::tanh(drive);
        for (int c = 0; c < (std::min)(2, channelCount); ++c) {
            float* plane = channels[c];
            for (std::uint32_t i = 0; i < frames; ++i) {
                const float wet = std::tanh(plane[i] * drive) * norm;
                plane[i] = plane[i] * (1.0f - mix) + wet * mix;
            }
        }
    }
};

// ─────────────────────────── chorus ───────────────────────────
class ChorusEffect final : public NativeEffectBase {
public:
    ChorusEffect() { params_[0] = 0.8f; params_[1] = 0.004f; params_[2] = 0.4f; }
    const char* name() const override { return "Chorus"; }

protected:
    void resetImpl() override {
        const auto size = static_cast<std::size_t>(sampleRate_ * 0.1);
        line_.assign(size, 0.0f);
        writeIndex_ = 0;
        phase_ = 0.0f;
    }

    void processImpl(float* const* channels, int channelCount, std::uint32_t frames) override {
        if (line_.empty()) return;
        const float rate = clampf(param(0, 0.8f), 0.05f, 8.0f);
        const float depth = clampf(param(1, 0.004f), 0.0f, 0.02f);
        const float mix = clampf(param(2, 0.4f), 0.0f, 1.0f);
        const float increment = rate / static_cast<float>(sampleRate_);
        float* left = channels[0];
        float* right = channelCount > 1 ? channels[1] : nullptr;
        for (std::uint32_t i = 0; i < frames; ++i) {
            phase_ += increment;
            if (phase_ >= 1.0f) phase_ -= 1.0f;
            const float lfo = std::sin(phase_ * 2.0f * kPi);
            const auto offset = static_cast<std::size_t>((0.02f + lfo * depth) * sampleRate_);
            const std::size_t readIndex = (writeIndex_ + line_.size() - offset) % line_.size();
            const float delayed = line_[readIndex];
            line_[writeIndex_] = (left[i] + (right ? right[i] : left[i])) * 0.5f;
            writeIndex_ = (writeIndex_ + 1) % line_.size();
            left[i] = left[i] * (1.0f - mix) + delayed * mix;
            if (right) right[i] = right[i] * (1.0f - mix) + delayed * mix;
        }
    }

private:
    std::vector<float> line_;
    std::size_t writeIndex_{0};
    float phase_{0};
};

// ─────────────────────────── stereo ───────────────────────────
class StereoEffect final : public NativeEffectBase {
public:
    StereoEffect() { params_[0] = 1.0f; params_[1] = 0.0f; }
    const char* name() const override { return "Stereo"; }

protected:
    void processImpl(float* const* channels, int channelCount, std::uint32_t frames) override {
        if (channelCount < 2) return;
        const float width = clampf(param(0, 1.0f), 0.0f, 2.0f);
        const float pan = clampf(param(1, 0.0f), -1.0f, 1.0f);
        float* left = channels[0];
        float* right = channels[1];
        for (std::uint32_t i = 0; i < frames; ++i) {
            const float mid = (left[i] + right[i]) * 0.5f;
            const float side = (left[i] - right[i]) * 0.5f * width;
            left[i] = (mid + side) * (pan <= 0 ? 1.0f : 1.0f - pan);
            right[i] = (mid - side) * (pan >= 0 ? 1.0f : 1.0f + pan);
        }
    }
};

// ─────────────────────────── catalog ───────────────────────────
const char* const kEqParams[] = {"Low", "Mid", "High", "Mid frequency"};
const char* const kEqUnits[] = {"dB", "dB", "dB", "Hz"};
const char* const kCompParams[] = {"Threshold", "Ratio", "Attack", "Release", "Makeup"};
const char* const kCompUnits[] = {"dB", ":", "ms", "ms", "dB"};
const char* const kLimiterParams[] = {"Ceiling", "Release"};
const char* const kLimiterUnits[] = {"", "ms"};
const char* const kReverbParams[] = {"Size", "Mix", "Damping"};
const char* const kReverbUnits[] = {"", "", ""};
const char* const kDelayParams[] = {"Time", "Feedback", "Mix"};
const char* const kDelayUnits[] = {"s", "", ""};
const char* const kFilterParams[] = {"Cutoff", "Resonance", "Type"};
const char* const kFilterUnits[] = {"Hz", "", "0 LP / 1 HP / 2 BP"};
const char* const kDistParams[] = {"Drive", "Mix"};
const char* const kDistUnits[] = {"", ""};
const char* const kChorusParams[] = {"Rate", "Depth", "Mix"};
const char* const kChorusUnits[] = {"Hz", "s", ""};
const char* const kStereoParams[] = {"Width", "Pan"};
const char* const kStereoUnits[] = {"", ""};

const NativeEffectDescriptor kCatalog[] = {
    {NativeEffectKind::Eq, "eq", "Parametric EQ", 4, kEqParams, kEqUnits},
    {NativeEffectKind::Compressor, "compressor", "Compressor", 5, kCompParams, kCompUnits},
    {NativeEffectKind::Limiter, "limiter", "Limiter", 2, kLimiterParams, kLimiterUnits},
    {NativeEffectKind::Reverb, "reverb", "Reverb", 3, kReverbParams, kReverbUnits},
    {NativeEffectKind::Delay, "delay", "Delay", 3, kDelayParams, kDelayUnits},
    {NativeEffectKind::Filter, "filter", "Filter", 3, kFilterParams, kFilterUnits},
    {NativeEffectKind::Distortion, "distortion", "Distortion", 2, kDistParams, kDistUnits},
    {NativeEffectKind::Chorus, "chorus", "Chorus", 3, kChorusParams, kChorusUnits},
    {NativeEffectKind::Stereo, "stereo", "Stereo width", 2, kStereoParams, kStereoUnits},
};

} // namespace

const NativeEffectDescriptor* nativeEffectCatalog(int& count) {
    count = static_cast<int>(sizeof(kCatalog) / sizeof(kCatalog[0]));
    return kCatalog;
}

InsertProcessor* createNativeEffect(NativeEffectKind kind, double sampleRate, int maxFrames) {
    InsertProcessor* effect = nullptr;
    switch (kind) {
        case NativeEffectKind::Eq: effect = new EqEffect(); break;
        case NativeEffectKind::Compressor: effect = new CompressorEffect(); break;
        case NativeEffectKind::Limiter: effect = new LimiterEffect(); break;
        case NativeEffectKind::Reverb: effect = new ReverbEffect(); break;
        case NativeEffectKind::Delay: effect = new DelayEffect(); break;
        case NativeEffectKind::Filter: effect = new FilterEffect(); break;
        case NativeEffectKind::Distortion: effect = new DistortionEffect(); break;
        case NativeEffectKind::Chorus: effect = new ChorusEffect(); break;
        case NativeEffectKind::Stereo: effect = new StereoEffect(); break;
    }
    if (effect != nullptr) effect->reset(sampleRate, static_cast<std::uint32_t>(maxFrames));
    return effect;
}

} // namespace cashout
