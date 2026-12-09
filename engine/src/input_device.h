// The input device.
//
// The capture side of the studio: WASAPI in shared mode, event driven, on its
// own thread. It is the single producer of the mixer's input ring; the audio
// callback is the consumer (monitoring and recording). Nothing here touches
// the render thread, and the render thread never waits on it.
//
// Formats: the device mix format is honored as delivered - 32-bit float,
// 16-bit PCM or 32-bit PCM, any channel count - and reduced to the stereo
// interleaved float the ring stores.
#pragma once

#include <atomic>
#include <string>
#include <vector>

#include "device.h"
#include "input_capture.h"

namespace cashout {

std::vector<DeviceInfo> enumerateInputDevices();

class AudioInputDevice {
public:
    AudioInputDevice();
    ~AudioInputDevice();

    AudioInputDevice(const AudioInputDevice&) = delete;
    AudioInputDevice& operator=(const AudioInputDevice&) = delete;

    // `ring` must outlive the device (it is the mixer's). Empty deviceId means
    // the system default capture endpoint.
    bool open(const std::string& deviceId, FloatRing& ring, std::string& error);
    void close();

    bool isOpen() const { return running_.load(std::memory_order_acquire); }
    std::string name() const;

private:
    void threadMain();

    struct Impl;
    Impl* impl_;
    std::atomic<bool> running_{false};
};

} // namespace cashout
