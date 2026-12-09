#include "midi_input.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>
#endif

namespace cashout {

bool parseMidi(const RawMidi& raw, MidiEvent& event) {
    const int status = raw.status & 0xF0;
    const int channel = raw.status & 0x0F;
    event.channel = channel;
    switch (status) {
        case 0x90: // note on, velocity 0 means off
            event.type = raw.data2 == 0 ? MidiEvent::NoteOff : MidiEvent::NoteOn;
            event.note = raw.data1;
            event.value = static_cast<float>(raw.data2) / 127.0f;
            return true;
        case 0x80:
            event.type = MidiEvent::NoteOff;
            event.note = raw.data1;
            event.value = static_cast<float>(raw.data2) / 127.0f;
            return true;
        case 0xB0:
            event.type = MidiEvent::ControlChange;
            event.controller = raw.data1;
            event.value = static_cast<float>(raw.data2) / 127.0f;
            return true;
        case 0xE0: {
            const int value = ((raw.data2 & 0x7F) << 7) | (raw.data1 & 0x7F);
            event.type = MidiEvent::PitchBend;
            event.value = static_cast<float>(value - 8192) / 8192.0f;
            return true;
        }
        case 0xD0:
            event.type = MidiEvent::Aftertouch;
            event.value = static_cast<float>(raw.data1) / 127.0f;
            return true;
        default:
            return false; // clock, system messages, sysex
    }
}

#if defined(_WIN32)
namespace {
void CALLBACK winmmThunk(HMIDIIN, UINT message, DWORD_PTR instance, DWORD_PTR param1, DWORD_PTR) {
    if (auto* self = reinterpret_cast<MidiInput*>(instance)) {
        self->onDriverMessage(message, static_cast<std::uintptr_t>(param1));
    }
}

std::string narrow(const char* text) {
    return text != nullptr ? std::string(text) : std::string();
}

std::string narrow(const wchar_t* text) {
    if (text == nullptr || *text == 0) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string out(static_cast<std::size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    return out;
}
} // namespace
#endif

MidiInput::MidiInput() = default;

MidiInput::~MidiInput() { close(); }

std::vector<MidiDeviceInfo> MidiInput::devices() const {
    std::vector<MidiDeviceInfo> result;
#if defined(_WIN32)
    const UINT count = midiInGetNumDevs();
    for (UINT i = 0; i < count; ++i) {
        MIDIINCAPS caps{};
        if (midiInGetDevCaps(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            result.push_back({static_cast<int>(i), narrow(caps.szPname)});
        }
    }
#endif
    return result;
}

bool MidiInput::open(int device, std::string& error) {
#if defined(_WIN32)
    close();
    HMIDIIN handle = nullptr;
    const MMRESULT result = midiInOpen(
        &handle, static_cast<UINT>(device),
        reinterpret_cast<DWORD_PTR>(&winmmThunk),
        reinterpret_cast<DWORD_PTR>(this),
        CALLBACK_FUNCTION);
    if (result != MMSYSERR_NOERROR) {
        error = "could not open MIDI device " + std::to_string(device) + " (error " + std::to_string(result) + ")";
        return false;
    }
    midiInStart(handle);
    handle_ = handle;
    device_ = device;
    for (const auto& info : devices()) {
        if (info.index == device) name_ = info.name;
    }
    return true;
#else
    (void) device;
    error = "MIDI input is only implemented on Windows";
    return false;
#endif
}

void MidiInput::close() {
#if defined(_WIN32)
    if (handle_ != nullptr) {
        auto handle = static_cast<HMIDIIN>(handle_);
        midiInStop(handle);
        midiInReset(handle);
        midiInClose(handle);
    }
#endif
    handle_ = nullptr;
    device_ = -1;
    name_.clear();
}

bool MidiInput::pop(RawMidi& raw) { return queue_.pop(raw); }

void MidiInput::inject(std::uint8_t status, std::uint8_t data1, std::uint8_t data2) {
    RawMidi raw{status, data1, data2};
    if (!queue_.push(raw)) dropped_.fetch_add(1, std::memory_order_relaxed);
}

void MidiInput::onDriverMessage(unsigned message, std::uintptr_t param1) {
#if defined(_WIN32)
    if (message == MIM_DATA) {
        RawMidi raw;
        raw.status = static_cast<std::uint8_t>(param1 & 0xFF);
        raw.data1 = static_cast<std::uint8_t>((param1 >> 8) & 0x7F);
        raw.data2 = static_cast<std::uint8_t>((param1 >> 16) & 0x7F);
        if (!queue_.push(raw)) dropped_.fetch_add(1, std::memory_order_relaxed);
    } else if (message == MIM_CLOSE) {
        // The device disappeared. The engine treats 0xFF as a panic so no
        // note is left held.
        RawMidi raw;
        raw.status = 0xFF;
        queue_.push(raw);
    }
#else
    (void) message;
    (void) param1;
#endif
}

} // namespace cashout
