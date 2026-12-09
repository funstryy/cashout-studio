// Audio input: the ring between a capture thread and the audio thread, and
// the ring that carries recorded audio back to the control thread.
//
// Same discipline as the rest of the engine: single producer, single
// consumer, fixed capacity, no allocation or locks on either side once
// prepared. The capture device (WASAPI input) is one producer; the audio
// callback is the consumer for monitoring, and the producer of the recording
// ring that the control thread drains when a take ends.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <vector>

namespace cashout {

// Interleaved float ring. `write` is the producer side, `read` the consumer.
class FloatRing {
public:
    void reset(std::size_t capacityFrames, int channels) {
        channels_ = channels > 0 ? channels : 1;
        capacity_ = capacityFrames > 0 ? capacityFrames : 1;
        data_.assign(capacity_ * static_cast<std::size_t>(channels_), 0.0f);
        read_.store(0, std::memory_order_relaxed);
        written_.store(0, std::memory_order_relaxed);
    }

    std::size_t write(const float* source, std::size_t frames) {
        if (data_.empty() || source == nullptr) return 0;
        const std::uint64_t w = written_.load(std::memory_order_relaxed);
        const std::uint64_t r = read_.load(std::memory_order_acquire);
        const auto used = static_cast<std::size_t>(w - r);
        const std::size_t freeFrames = capacity_ - (std::min)(capacity_, used);
        const std::size_t n = (std::min)(frames, freeFrames);
        for (std::size_t i = 0; i < n; ++i) {
            float* target = &data_[((w + i) % capacity_) * static_cast<std::uint64_t>(channels_)];
            const float* line = source + i * static_cast<std::size_t>(channels_);
            for (int c = 0; c < channels_; ++c) target[c] = line[c];
        }
        written_.store(w + n, std::memory_order_release);
        return n;
    }

    std::size_t read(float* destination, std::size_t frames) {
        if (data_.empty() || destination == nullptr) return 0;
        const std::uint64_t r = read_.load(std::memory_order_relaxed);
        const std::uint64_t w = written_.load(std::memory_order_acquire);
        const std::size_t n = (std::min)(frames, static_cast<std::size_t>(w - r));
        for (std::size_t i = 0; i < n; ++i) {
            const float* source = &data_[((r + i) % capacity_) * static_cast<std::uint64_t>(channels_)];
            float* line = destination + i * static_cast<std::size_t>(channels_);
            for (int c = 0; c < channels_; ++c) line[c] = source[c];
        }
        read_.store(r + n, std::memory_order_release);
        return n;
    }

    std::size_t capacityFrames() const { return capacity_; }
    int channels() const { return channels_; }
    std::size_t available() const {
        return static_cast<std::size_t>(written_.load(std::memory_order_acquire) -
                                        read_.load(std::memory_order_acquire));
    }

private:
    std::vector<float> data_;
    std::size_t capacity_{0};
    int channels_{2};
    std::atomic<std::uint64_t> written_{0};
    std::atomic<std::uint64_t> read_{0};
};

// Owns the input ring, the recording ring and the block scratch used to move
// audio between them without allocating.
class InputCapture {
public:
    void prepare(double sampleRate, std::uint32_t maxFrames) {
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000.0;
        input_.reset(static_cast<std::size_t>(sampleRate_ * 10.0), 2);   // 10 s of live input
        recorded_.reset(static_cast<std::size_t>(sampleRate_ * 60.0), 2); // 60 s per take
        scratch_.assign(static_cast<std::size_t>(maxFrames) * 2, 0.0f);
        recording_.store(false, std::memory_order_relaxed);
    }

    FloatRing& input() { return input_; }
    FloatRing& recorded() { return recorded_; }
    float* scratch() { return scratch_.data(); }
    double sampleRate() const { return sampleRate_; }

    void setRecording(bool recording) { recording_.store(recording, std::memory_order_release); }
    bool recording() const { return recording_.load(std::memory_order_acquire); }

private:
    FloatRing input_;
    FloatRing recorded_;
    std::vector<float> scratch_;
    std::atomic<bool> recording_{false};
    double sampleRate_{48000.0};
};

} // namespace cashout
