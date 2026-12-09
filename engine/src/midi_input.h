// Native MIDI input.
//
// The device layer is Windows MIDI (WinMM): enumeration, open/start/stop and
// a callback the driver runs on its own thread. The callback does the minimum
// possible work - copy three bytes into a lock-free queue - and the audio
// thread drains it inside the device callback. Nothing in this path
// allocates, locks or touches the UI.
//
// The browser is not involved: Web MIDI is a presentation convenience, not a
// DAW dependency.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "lockfree.h"

namespace cashout {

struct RawMidi {
    std::uint8_t status{0};
    std::uint8_t data1{0};
    std::uint8_t data2{0};
};

// A normalized message the engine routes to instruments.
struct MidiEvent {
    enum Type : int {
        NoteOn = 0,
        NoteOff = 1,
        ControlChange = 2,
        PitchBend = 3,
        Aftertouch = 4,
    };
    int type{NoteOn};
    int channel{0};
    int note{60};
    int controller{0};
    /** Velocity / CC / aftertouch: 0..1. Pitch bend: -1..1. */
    float value{0.0f};
};

// False for clock, sysex and anything the DAW does not route.
bool parseMidi(const RawMidi& raw, MidiEvent& event);

struct MidiDeviceInfo {
    int index{0};
    std::string name;
};

class MidiInput {
public:
    MidiInput();
    ~MidiInput();
    MidiInput(const MidiInput&) = delete;
    MidiInput& operator=(const MidiInput&) = delete;

    std::vector<MidiDeviceInfo> devices() const;

    // Control thread.
    bool open(int device, std::string& error);
    void close();
    bool isOpen() const { return handle_ != nullptr; }
    int device() const { return device_; }
    std::string name() const { return name_; }

    // Audio thread: one message, or false when the queue is empty.
    bool pop(RawMidi& raw);
    int dropped() const { return dropped_.load(std::memory_order_relaxed); }

    // Deterministic test/development source. It enters the same queue as the
    // driver, so routing is tested without hardware. Only use it when no
    // device is open: the queue has one producer by design.
    void inject(std::uint8_t status, std::uint8_t data1, std::uint8_t data2);

    // Called by the WinMM callback thunk. Public so the free callback can
    // reach it; not part of the app-facing API.
    void onDriverMessage(unsigned message, std::uintptr_t param1);

private:
    SpscQueue<RawMidi, 1024> queue_;
    std::atomic<int> dropped_{0};
    void* handle_{nullptr};
    int device_{-1};
    std::string name_;
};

} // namespace cashout
