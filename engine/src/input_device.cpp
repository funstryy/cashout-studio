#include "input_device.h"

#include <windows.h>
#include <initguid.h>
#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <thread>

namespace cashout {
namespace {

std::string toUtf8(const wchar_t* wide) {
    if (wide == nullptr) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string out(static_cast<std::size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring toWide(const std::string& narrow) {
    if (narrow.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, narrow.c_str(), -1, nullptr, 0);
    std::wstring out(static_cast<std::size_t>(size > 0 ? size - 1 : 0), L'\0');
    if (size > 1) MultiByteToWideChar(CP_UTF8, 0, narrow.c_str(), -1, out.data(), size);
    return out;
}

std::string friendlyName(IMMDevice* device) {
    if (device == nullptr) return {};
    IPropertyStore* store = nullptr;
    std::string name;
    if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &store)) && store != nullptr) {
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR) {
            name = toUtf8(value.pwszVal);
        }
        PropVariantClear(&value);
        store->Release();
    }
    return name;
}

bool isFloatFormat(const WAVEFORMATEX* format) {
    if (format == nullptr) return false;
    if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
    if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format);
        return IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) != 0;
    }
    return false;
}

// Reduces the device format to stereo interleaved float. Mono is duplicated;
// anything past the first two channels is dropped rather than guessed at.
void convertToStereo(const BYTE* source, UINT32 frames, int channels, bool float32,
                     int bytesPerSample, float* destination) {
    if (source == nullptr || channels <= 0) return;
    const int right = channels > 1 ? 1 : 0;
    if (float32 && bytesPerSample == 4) {
        const auto* samples = reinterpret_cast<const float*>(source);
        for (UINT32 i = 0; i < frames; ++i) {
            destination[i * 2] = samples[i * channels];
            destination[i * 2 + 1] = samples[i * channels + right];
        }
    } else if (bytesPerSample == 2) {
        const auto* samples = reinterpret_cast<const std::int16_t*>(source);
        for (UINT32 i = 0; i < frames; ++i) {
            destination[i * 2] = samples[i * channels] / 32768.0f;
            destination[i * 2 + 1] = samples[i * channels + right] / 32768.0f;
        }
    } else if (bytesPerSample == 4) {
        const auto* samples = reinterpret_cast<const std::int32_t*>(source);
        for (UINT32 i = 0; i < frames; ++i) {
            destination[i * 2] = static_cast<float>(samples[i * channels] / 2147483648.0);
            destination[i * 2 + 1] = static_cast<float>(samples[i * channels + right] / 2147483648.0);
        }
    } else if (bytesPerSample == 3) {
        for (UINT32 i = 0; i < frames; ++i) {
            for (int side = 0; side < 2; ++side) {
                const BYTE* p = source + (i * channels + (side == 0 ? 0 : right)) * 3;
                const std::int32_t value = (p[0] << 8) | (p[1] << 16) | (p[2] << 24);
                destination[i * 2 + side] = static_cast<float>(value / 2147483648.0);
            }
        }
    }
}

} // namespace

struct AudioInputDevice::Impl {
    IMMDeviceEnumerator* enumerator{nullptr};
    IMMDevice* device{nullptr};
    IAudioClient* client{nullptr};
    IAudioCaptureClient* capture{nullptr};
    HANDLE event{nullptr};
    WAVEFORMATEX* format{nullptr};
    FloatRing* ring{nullptr};
    std::thread thread;
    std::wstring deviceId;
    std::string name;
    std::string error;
};

AudioInputDevice::AudioInputDevice() : impl_(new Impl()) {}

AudioInputDevice::~AudioInputDevice() { close(); }

std::vector<DeviceInfo> enumerateInputDevices() {
    std::vector<DeviceInfo> result;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* enumerator = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator)))) {
        return result;
    }
    IMMDeviceCollection* collection = nullptr;
    if (SUCCEEDED(enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &collection)) && collection) {
        UINT count = 0;
        collection->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* device = nullptr;
            if (FAILED(collection->Item(i, &device)) || device == nullptr) continue;
            DeviceInfo info;
            LPWSTR id = nullptr;
            if (SUCCEEDED(device->GetId(&id)) && id) {
                info.id = toUtf8(id);
                CoTaskMemFree(id);
            }
            info.name = friendlyName(device);
            IAudioClient* probe = nullptr;
            if (SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                           reinterpret_cast<void**>(&probe))) && probe) {
                WAVEFORMATEX* mix = nullptr;
                if (SUCCEEDED(probe->GetMixFormat(&mix)) && mix) {
                    info.mixRate = mix->nSamplesPerSec;
                    info.mixChannels = mix->nChannels;
                    CoTaskMemFree(mix);
                }
                probe->Release();
            }
            result.push_back(info);
            device->Release();
        }
        collection->Release();
    }
    enumerator->Release();
    return result;
}

bool AudioInputDevice::open(const std::string& deviceId, FloatRing& ring, std::string& error) {
    if (running_.load(std::memory_order_acquire)) {
        error = "an input device is already open";
        return false;
    }
    impl_->ring = &ring;
    impl_->deviceId = toWide(deviceId);
    impl_->error.clear();
    running_.store(true, std::memory_order_release);
    impl_->thread = std::thread([this] { threadMain(); });
    // The thread reports its own failure through impl_->error; give it a
    // moment to either come up or fail, so callers get a real answer.
    for (int i = 0; i < 100 && running_.load(std::memory_order_acquire) && impl_->error.empty() && impl_->capture == nullptr; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (!impl_->error.empty()) {
        close();
        error = impl_->error;
        return false;
    }
    return true;
}

void AudioInputDevice::close() {
    const bool wasRunning = running_.exchange(false, std::memory_order_acq_rel);
    if (impl_->event != nullptr) SetEvent(impl_->event);
    if (impl_->thread.joinable()) impl_->thread.join();
    if (!wasRunning && impl_->client == nullptr) return;

    if (impl_->client != nullptr) {
        impl_->client->Stop();
        impl_->client->Reset();
    }
    if (impl_->capture != nullptr) { impl_->capture->Release(); impl_->capture = nullptr; }
    if (impl_->client != nullptr) { impl_->client->Release(); impl_->client = nullptr; }
    if (impl_->device != nullptr) { impl_->device->Release(); impl_->device = nullptr; }
    if (impl_->enumerator != nullptr) { impl_->enumerator->Release(); impl_->enumerator = nullptr; }
    if (impl_->format != nullptr) { CoTaskMemFree(impl_->format); impl_->format = nullptr; }
    if (impl_->event != nullptr) { CloseHandle(impl_->event); impl_->event = nullptr; }
}

std::string AudioInputDevice::name() const { return impl_->name; }

void AudioInputDevice::threadMain() {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInitialized = SUCCEEDED(hr);
    auto fail = [this](const char* message) {
        impl_->error = message;
        running_.store(false, std::memory_order_release);
    };

    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&impl_->enumerator)))) {
        fail("could not start the Windows audio device enumerator");
        if (comInitialized) CoUninitialize();
        return;
    }

    IMMDevice* device = nullptr;
    if (!impl_->deviceId.empty()) {
        if (FAILED(impl_->enumerator->GetDevice(impl_->deviceId.c_str(), &device)) || device == nullptr) {
            fail("the selected input device was not found");
            if (comInitialized) CoUninitialize();
            return;
        }
    } else {
        // No explicit id: the default capture endpoint.
        if (FAILED(impl_->enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &device)) || device == nullptr) {
            fail("no audio input device is available");
            if (comInitialized) CoUninitialize();
            return;
        }
    }
    impl_->device = device;
    impl_->name = friendlyName(device);

    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void**>(&impl_->client))) || impl_->client == nullptr) {
        fail("the input device could not be opened");
        if (comInitialized) CoUninitialize();
        return;
    }
    if (FAILED(impl_->client->GetMixFormat(&impl_->format)) || impl_->format == nullptr) {
        fail("the input device reported no mix format");
        if (comInitialized) CoUninitialize();
        return;
    }

    impl_->event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (impl_->event == nullptr) {
        fail("could not create the input event");
        if (comInitialized) CoUninitialize();
        return;
    }
    if (FAILED(impl_->client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                        0, 0, impl_->format, nullptr))) {
        fail("the input device refused the shared-mode stream");
        if (comInitialized) CoUninitialize();
        return;
    }
    impl_->client->SetEventHandle(impl_->event);
    if (FAILED(impl_->client->GetService(__uuidof(IAudioCaptureClient),
                                         reinterpret_cast<void**>(&impl_->capture))) || impl_->capture == nullptr) {
        fail("the input device exposes no capture client");
        if (comInitialized) CoUninitialize();
        return;
    }
    if (FAILED(impl_->client->Start())) {
        fail("the input device would not start");
        if (comInitialized) CoUninitialize();
        return;
    }

    const int channels = static_cast<int>(impl_->format->nChannels);
    const int bytesPerSample = static_cast<int>(impl_->format->wBitsPerSample / 8);
    const bool float32 = isFloatFormat(impl_->format);
    float converted[512 * 2];

    while (running_.load(std::memory_order_acquire)) {
        if (WaitForSingleObject(impl_->event, 200) != WAIT_OBJECT_0) continue;
        UINT32 packet = 0;
        if (FAILED(impl_->capture->GetNextPacketSize(&packet))) break;
        while (packet > 0 && running_.load(std::memory_order_acquire)) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            UINT64 position = 0;
            if (FAILED(impl_->capture->GetBuffer(&data, &frames, &flags, &position, nullptr))) {
                packet = 0;
                break;
            }
            std::uint32_t done = 0;
            while (done < frames) {
                const UINT32 n = (std::min)(UINT32{512}, frames - done);
                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0) {
                    for (UINT32 i = 0; i < n; ++i) converted[i * 2] = converted[i * 2 + 1] = 0.0f;
                } else {
                    convertToStereo(data + static_cast<std::size_t>(done) * channels * bytesPerSample,
                                    n, channels, float32, bytesPerSample, converted);
                }
                impl_->ring->write(converted, n);
                done += n;
            }
            impl_->capture->ReleaseBuffer(frames);
            if (FAILED(impl_->capture->GetNextPacketSize(&packet))) break;
        }
    }

    if (impl_->client != nullptr) {
        impl_->client->Stop();
        impl_->client->Reset();
    }
    if (comInitialized) CoUninitialize();
    running_.store(false, std::memory_order_release);
}

} // namespace cashout
