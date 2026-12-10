#include "vst_insert.h"

#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace cashout {

namespace {

constexpr std::uint32_t kSandboxMagic = 0x43535633u; // "CSV3"
constexpr std::uint32_t kSandboxVersion = 1u;
constexpr int kMaxChannels = 8;
constexpr std::uint32_t kMaxFrames = 4096;
constexpr int kMaxPendingParams = 128;
constexpr int kMaxNoteEvents = 256;
constexpr int kMaxCcEvents = 64;
constexpr int kMaxExprEvents = 64;
constexpr int kMaxMetaParams = 1024;
constexpr int kMaxMetaExprs = 32;
constexpr std::size_t kMaxStateHex = 2 * 1024 * 1024;

enum class SandboxOp : std::int32_t {
    None = 0,
    Load = 1,
    Process = 2,
    Reset = 3,
    GetState = 4,
    SetState = 5,
    QueryParamById = 6,
    QueryParamByIndex = 7,
    Probe = 8,
    CrashForTest = 9,
    Shutdown = 10,
};

struct SandboxShared {
    std::uint32_t magic;
    std::uint32_t version;
    SandboxOp op;
    std::int32_t ok;
    char error[512];

    char path[1024];
    double sampleRate;
    std::uint32_t maxFrames;

    std::int32_t channels;
    std::uint32_t frames;
    float audio[kMaxChannels][kMaxFrames];

    struct ParamChange {
        std::uint32_t id;
        double value;
        std::int32_t offset;
        std::int32_t isIndex;
    };
    std::int32_t paramCount;
    ParamChange paramsIn[kMaxPendingParams];

    struct NoteEvent {
        std::uint8_t kind; // 0 = noteOn, 1 = noteOff, 2 = noteOnAt
        std::int32_t channel;
        std::int32_t key;
        std::int32_t offset;
        std::int32_t length;
        float velocity;
    };
    std::int32_t noteCount;
    NoteEvent notesIn[kMaxNoteEvents];

    struct CcEvent {
        std::int32_t channel;
        std::int32_t controller;
        float value;
    };
    std::int32_t ccCount;
    CcEvent ccsIn[kMaxCcEvents];

    struct ExprEvent {
        std::int32_t channel;
        std::int32_t key;
        std::int32_t typeId;
        std::int32_t offset;
        double value;
    };
    std::int32_t exprCount;
    ExprEvent exprsIn[kMaxExprEvents];

    // Mirrored counters from worker after Process/Probe
    std::int32_t processCalls;
    std::int32_t changeBlocks;
    std::uint32_t lastChangeId;
    std::int32_t lastProcessResult;

    // Metadata populated on Load / Probe
    char name[256];
    std::int32_t latencySamples;
    std::int32_t controllerParameterCount;
    std::int32_t componentParameterCount;
    std::int32_t componentStateResult;
    std::int32_t hostRequests;
    std::int32_t hostCreated;
    std::int32_t unitCount;
    std::int32_t programListCount;
    char hostRequestCid[64];
    char vtableModule[256];
    char slot0[256];
    char slot8[256];

    struct ParamMeta {
        std::uint32_t id;
        char name[128];
        float value;
    };
    std::int32_t totalParams;
    ParamMeta metaParams[kMaxMetaParams];

    struct ExprMeta {
        std::int32_t typeId;
        char title[128];
        double minimum;
        double maximum;
        double defaultValue;
    };
    std::int32_t totalExprs;
    ExprMeta metaExprs[kMaxMetaExprs];

    // Query / Probe scratch
    std::uint32_t queryId;
    std::int32_t queryIndex;
    double queryValue;
    double probeBefore;
    double probeAfter;

    // State hex transfer
    std::uint32_t stateSize;
    char stateHex[kMaxStateHex];
};

void copyStr(char* dst, std::size_t cap, const std::string& src) {
    if (cap == 0) return;
    const std::size_t n = (std::min)(src.size(), cap - 1);
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

// SEH-guarded in-process loader for the worker process.
VstInsert* loadInProcessRaw(const std::string& path, double rate, std::uint32_t frames,
                            std::string& error) {
    return VstInsert::loadInProcess(path, rate, frames, error).release();
}

VstInsert* loadInProcessGuarded(const std::string& path, double rate, std::uint32_t frames,
                                std::string& error) {
#if defined(_MSC_VER) || defined(__clang__)
    __try {
        return loadInProcessRaw(path, rate, frames, error);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        error = "the plugin raised a structured exception while loading";
        return nullptr;
    }
#else
    return loadInProcessRaw(path, rate, frames, error);
#endif
}

class SandboxedVstInsert final : public VstInsert {
public:
    SandboxedVstInsert() = default;
    ~SandboxedVstInsert() override { shutdown(); }

    static std::unique_ptr<VstInsert> create(const std::string& path, double sampleRate,
                                             std::uint32_t maxFrames, std::string& error) {
        static std::atomic<std::uint64_t> seq{0};
        const DWORD pid = GetCurrentProcessId();
        const std::uint64_t id = ++seq;
        char prefix[128];
        std::snprintf(prefix, sizeof(prefix), "CashoutVstSandbox_%lu_%llu",
                      static_cast<unsigned long>(pid), static_cast<unsigned long long>(id));

        auto insert = std::make_unique<SandboxedVstInsert>();
        insert->prefix_ = prefix;
        insert->sampleRate_ = sampleRate > 0 ? sampleRate : 48000.0;
        insert->maxFrames_ = (std::min)((std::max)(maxFrames, 64u), kMaxFrames);

        const std::string shmName = insert->prefix_ + "_shm";
        const std::string reqName = insert->prefix_ + "_req";
        const std::string respName = insert->prefix_ + "_resp";

        insert->hMap_ = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                           0, static_cast<DWORD>(sizeof(SandboxShared)),
                                           shmName.c_str());
        if (!insert->hMap_) {
            error = "failed to create sandbox shared memory";
            return nullptr;
        }
        insert->shm_ = static_cast<SandboxShared*>(
            MapViewOfFile(insert->hMap_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SandboxShared)));
        if (!insert->shm_) {
            error = "failed to map sandbox shared memory";
            return nullptr;
        }
        std::memset(insert->shm_, 0, sizeof(SandboxShared));
        insert->shm_->magic = kSandboxMagic;
        insert->shm_->version = kSandboxVersion;

        insert->hReq_ = CreateEventA(nullptr, FALSE, FALSE, reqName.c_str());
        insert->hResp_ = CreateEventA(nullptr, FALSE, FALSE, respName.c_str());
        if (!insert->hReq_ || !insert->hResp_) {
            error = "failed to create sandbox IPC events";
            return nullptr;
        }

        char exePath[MAX_PATH] = {};
        if (GetModuleFileNameA(nullptr, exePath, MAX_PATH) == 0) {
            error = "failed to locate engine executable for sandbox worker";
            return nullptr;
        }

        std::string cmdLine = std::string("\"") + exePath + "\" --vst-worker " +
                              insert->prefix_ + " " + std::to_string(static_cast<unsigned long>(pid));
        std::vector<char> cmdBuf(cmdLine.begin(), cmdLine.end());
        cmdBuf.push_back('\0');

        STARTUPINFOA si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessA(exePath, cmdBuf.data(), nullptr, nullptr, FALSE,
                            CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            error = "failed to launch VST3 sandbox worker";
            return nullptr;
        }
        CloseHandle(pi.hThread);
        insert->hProcess_ = pi.hProcess;
        insert->workerPid_ = static_cast<std::uint32_t>(pi.dwProcessId);

        copyStr(insert->shm_->path, sizeof(insert->shm_->path), path);
        insert->shm_->sampleRate = insert->sampleRate_;
        insert->shm_->maxFrames = insert->maxFrames_;
        if (!insert->transact(SandboxOp::Load, 30000, error)) {
            if (error.empty()) error = "plugin worker failed during load";
            return nullptr;
        }

        insert->cacheMetadata();
        error.clear();
        return insert;
    }

    void process(float* const* channels, int channelCount, std::uint32_t frames) override {
        if (dead_.load(std::memory_order_acquire)) {
            zeroOutput(channels, channelCount, frames);
            return;
        }
        std::unique_lock<std::mutex> lock(ipcMutex_, std::try_to_lock);
        if (!lock.owns_lock()) {
            zeroOutput(channels, channelCount, frames);
            return;
        }
        if (dead_.load(std::memory_order_acquire) || !shm_) {
            zeroOutput(channels, channelCount, frames);
            return;
        }

        const std::uint32_t useFrames = (std::min)(frames, maxFrames_);
        const int useChannels = (std::min)(channelCount, kMaxChannels);
        shm_->channels = useChannels;
        shm_->frames = useFrames;
        for (int c = 0; c < useChannels; ++c) {
            std::memcpy(shm_->audio[c], channels[c], sizeof(float) * useFrames);
        }

        drainPendingToShm();

        std::string err;
        if (!transact(SandboxOp::Process, 2000, err)) {
            zeroOutput(channels, channelCount, frames);
            return;
        }

        for (int c = 0; c < useChannels; ++c) {
            std::memcpy(channels[c], shm_->audio[c], sizeof(float) * useFrames);
        }
        processCalls_.store(shm_->processCalls, std::memory_order_relaxed);
        changeBlocks_.store(shm_->changeBlocks, std::memory_order_relaxed);
        lastChangeId_.store(shm_->lastChangeId, std::memory_order_relaxed);
        lastProcessResult_.store(shm_->lastProcessResult, std::memory_order_relaxed);
    }

    void reset(double sampleRate, std::uint32_t maxFrames) override {
        std::lock_guard<std::mutex> lock(ipcMutex_);
        if (dead_.load(std::memory_order_acquire) || !shm_) return;
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000.0;
        maxFrames_ = (std::min)((std::max)(maxFrames, 64u), kMaxFrames);
        shm_->sampleRate = sampleRate_;
        shm_->maxFrames = maxFrames_;
        std::string err;
        transact(SandboxOp::Reset, 5000, err);
    }

    const char* name() const override { return name_.c_str(); }

    void setParameter(int index, float value) override {
        setParameterAt(index, value, 0);
    }

    void setParameterAt(int index, float value, int sampleOffset) override {
        if (audioParamCount_ < kMaxPendingParams) {
            audioParams_[audioParamCount_++] = {
                static_cast<std::uint32_t>(index), static_cast<double>(value), sampleOffset, 1};
        }
    }

    void noteOn(int channel, int key, float velocity) override {
        if (audioNoteCount_ < kMaxNoteEvents) {
            audioNotes_[audioNoteCount_++] = {0, channel, key, 0, -1, velocity};
        }
    }

    void noteOff(int channel, int key) override {
        if (audioNoteCount_ < kMaxNoteEvents) {
            audioNotes_[audioNoteCount_++] = {1, channel, key, 0, 0, 0.0f};
        }
    }

    void noteOnAt(int channel, int key, float velocity, int sampleOffset, int lengthFrames) override {
        if (audioNoteCount_ < kMaxNoteEvents) {
            audioNotes_[audioNoteCount_++] = {2, channel, key, sampleOffset, lengthFrames, velocity};
        }
    }

    void controlChange(int channel, int controller, float value) override {
        if (audioCcCount_ < kMaxCcEvents) {
            audioCcs_[audioCcCount_++] = {channel, controller, value};
        }
    }

    void noteExpression(int channel, int key, int typeId, double value, int sampleOffset) override {
        if (audioExprCount_ < kMaxExprEvents) {
            audioExprs_[audioExprCount_++] = {channel, key, typeId, sampleOffset, value};
        }
    }

    void setParameter(std::uint32_t id, double normalised) override {
        setParameterAt(id, normalised, 0);
    }

    void setParameterAt(std::uint32_t id, double normalised, int sampleOffset) override {
        for (int i = 0; i < kMaxPendingParams; ++i) {
            if (!ctrlPending_[i].set.load(std::memory_order_acquire)) {
                ctrlPending_[i].id = id;
                ctrlPending_[i].value = normalised;
                ctrlPending_[i].offset = sampleOffset;
                ctrlPending_[i].set.store(true, std::memory_order_release);
                return;
            }
        }
    }

    int parameterCount() const override { return static_cast<int>(params_.size()); }
    int controllerParameterCount() const override { return controllerParameterCount_; }
    int componentStateResult() const override { return componentStateResult_; }
    int unitCount() const override { return unitCount_; }
    int programListCount() const override { return programListCount_; }
    int componentParameterCount() const override { return componentParameterCount_; }
    int hostRequests() const override { return hostRequests_; }
    int hostCreated() const override { return hostCreated_; }
    std::string hostRequestCid() const override { return hostRequestCid_; }
    int processCalls() const override { return processCalls_.load(std::memory_order_relaxed); }
    int changeBlocks() const override { return changeBlocks_.load(std::memory_order_relaxed); }
    int lastChangeId() const override { return static_cast<int>(lastChangeId_.load(std::memory_order_relaxed)); }
    int lastProcessResult() const override { return lastProcessResult_.load(std::memory_order_relaxed); }

    std::string getState() override {
        std::lock_guard<std::mutex> lock(ipcMutex_);
        if (dead_.load(std::memory_order_acquire) || !shm_) return {};
        int pCount = 0;
        for (int i = 0; i < kMaxPendingParams; ++i) {
            if (!ctrlPending_[i].set.load(std::memory_order_acquire)) continue;
            if (pCount < kMaxPendingParams) {
                shm_->paramsIn[pCount++] = {
                    ctrlPending_[i].id, ctrlPending_[i].value, ctrlPending_[i].offset, 0};
            }
            ctrlPending_[i].set.store(false, std::memory_order_release);
        }
        shm_->paramCount = pCount;
        std::string err;
        if (!transact(SandboxOp::GetState, 5000, err)) return {};
        const std::size_t n = (std::min)(static_cast<std::size_t>(shm_->stateSize), kMaxStateHex - 1);
        return std::string(shm_->stateHex, n);
    }

    bool setState(const std::string& hex) override {
        std::lock_guard<std::mutex> lock(ipcMutex_);
        if (dead_.load(std::memory_order_acquire) || !shm_) return false;
        if (hex.size() >= kMaxStateHex) return false;
        std::memcpy(shm_->stateHex, hex.data(), hex.size());
        shm_->stateHex[hex.size()] = '\0';
        shm_->stateSize = static_cast<std::uint32_t>(hex.size());
        std::string err;
        if (!transact(SandboxOp::SetState, 5000, err)) return false;
        return shm_->ok != 0;
    }

    int expressionCount() const override { return static_cast<int>(exprs_.size()); }

    bool expressionInfo(int index, int& typeId, std::string& title, double& minimum,
                        double& maximum, double& defaultValue) const override {
        if (index < 0 || index >= static_cast<int>(exprs_.size())) return false;
        const auto& e = exprs_[static_cast<std::size_t>(index)];
        typeId = e.typeId;
        title = e.title;
        minimum = e.minimum;
        maximum = e.maximum;
        defaultValue = e.defaultValue;
        return true;
    }

    std::uint32_t parameterId(int index) const override {
        if (index < 0 || index >= static_cast<int>(params_.size())) return 0;
        return params_[static_cast<std::size_t>(index)].id;
    }

    std::string parameterName(int index) const override {
        if (index < 0 || index >= static_cast<int>(params_.size())) return {};
        return params_[static_cast<std::size_t>(index)].name;
    }

    float parameterValue(int index) const override {
        std::lock_guard<std::mutex> lock(ipcMutex_);
        if (dead_.load(std::memory_order_acquire) || !shm_) {
            if (index >= 0 && index < static_cast<int>(params_.size())) {
                return params_[static_cast<std::size_t>(index)].value;
            }
            return 0.0f;
        }
        shm_->queryIndex = index;
        std::string err;
        if (!transact(SandboxOp::QueryParamByIndex, 2000, err)) return 0.0f;
        return static_cast<float>(shm_->queryValue);
    }

    int latencySamples() const override { return latencySamples_; }

    double parameterValueById(std::uint32_t id) const override {
        std::lock_guard<std::mutex> lock(ipcMutex_);
        if (dead_.load(std::memory_order_acquire) || !shm_) return 0.0;
        int pCount = 0;
        for (int i = 0; i < kMaxPendingParams; ++i) {
            if (!ctrlPending_[i].set.load(std::memory_order_acquire)) continue;
            if (pCount < kMaxPendingParams) {
                shm_->paramsIn[pCount++] = {
                    ctrlPending_[i].id, ctrlPending_[i].value, ctrlPending_[i].offset, 0};
            }
            ctrlPending_[i].set.store(false, std::memory_order_release);
        }
        shm_->paramCount = pCount;
        shm_->queryId = id;
        std::string err;
        if (!transact(SandboxOp::QueryParamById, 2000, err)) return 0.0;
        return shm_->queryValue;
    }

    std::string vtableModule() const override { return vtableModule_; }

    std::string vtableEntry(int index) const override {
        if (index == 0) return slot0_;
        if (index == 8) return slot8_;
        return {};
    }

    bool isSandboxed() const override { return true; }
    bool isDead() const override { return dead_.load(std::memory_order_acquire); }
    std::uint32_t workerPid() const override { return workerPid_; }
    std::string crashError() const override {
        std::lock_guard<std::mutex> lock(ipcMutex_);
        return crashError_;
    }

    void crashForTest() override {
        std::lock_guard<std::mutex> lock(ipcMutex_);
        if (dead_.load(std::memory_order_acquire) || !shm_) return;
        std::string err;
        transact(SandboxOp::CrashForTest, 2000, err);
    }

private:
    static void zeroOutput(float* const* channels, int channelCount, std::uint32_t frames) {
        for (int c = 0; c < channelCount; ++c) {
            if (channels[c]) std::memset(channels[c], 0, sizeof(float) * frames);
        }
    }

    void drainPendingToShm() {
        int pCount = 0;
        for (int i = 0; i < kMaxPendingParams; ++i) {
            if (!ctrlPending_[i].set.load(std::memory_order_acquire)) continue;
            if (pCount < kMaxPendingParams) {
                shm_->paramsIn[pCount++] = {
                    ctrlPending_[i].id, ctrlPending_[i].value, ctrlPending_[i].offset, 0};
            }
            ctrlPending_[i].set.store(false, std::memory_order_release);
        }
        for (int i = 0; i < audioParamCount_ && pCount < kMaxPendingParams; ++i) {
            shm_->paramsIn[pCount++] = audioParams_[i];
        }
        audioParamCount_ = 0;
        shm_->paramCount = pCount;

        shm_->noteCount = (std::min)(audioNoteCount_, kMaxNoteEvents);
        if (shm_->noteCount > 0) {
            std::memcpy(shm_->notesIn, audioNotes_,
                        sizeof(SandboxShared::NoteEvent) * static_cast<std::size_t>(shm_->noteCount));
        }
        audioNoteCount_ = 0;

        shm_->ccCount = (std::min)(audioCcCount_, kMaxCcEvents);
        if (shm_->ccCount > 0) {
            std::memcpy(shm_->ccsIn, audioCcs_,
                        sizeof(SandboxShared::CcEvent) * static_cast<std::size_t>(shm_->ccCount));
        }
        audioCcCount_ = 0;

        shm_->exprCount = (std::min)(audioExprCount_, kMaxExprEvents);
        if (shm_->exprCount > 0) {
            std::memcpy(shm_->exprsIn, audioExprs_,
                        sizeof(SandboxShared::ExprEvent) * static_cast<std::size_t>(shm_->exprCount));
        }
        audioExprCount_ = 0;
    }

    bool transact(SandboxOp op, DWORD timeoutMs, std::string& error) const {
        if (dead_.load(std::memory_order_acquire) || !shm_ || !hReq_ || !hResp_ || !hProcess_) {
            error = crashError_.empty() ? "sandbox worker is not running" : crashError_;
            return false;
        }
        shm_->op = op;
        shm_->ok = 0;
        shm_->error[0] = '\0';
        if (!SetEvent(hReq_)) {
            error = "failed to signal sandbox worker";
            return false;
        }
        HANDLE waits[2] = {hResp_, hProcess_};
        const DWORD w = WaitForMultipleObjects(2, waits, FALSE, timeoutMs);
        if (w == WAIT_OBJECT_0) {
            if (shm_->ok == 0 && shm_->error[0] != '\0') {
                error = shm_->error;
                return false;
            }
            return shm_->ok != 0;
        }
        if (w == WAIT_OBJECT_0 + 1) {
            DWORD exitCode = 0;
            GetExitCodeProcess(hProcess_, &exitCode);
            char buf[128];
            std::snprintf(buf, sizeof(buf), "plugin worker crashed (exit code 0x%lx)",
                          static_cast<unsigned long>(exitCode));
            crashError_ = buf;
            dead_.store(true, std::memory_order_release);
            error = crashError_;
            return false;
        }
        // Timeout: kill hung worker so it cannot linger.
        crashError_ = "plugin worker timed out";
        dead_.store(true, std::memory_order_release);
        TerminateProcess(hProcess_, 1);
        error = crashError_;
        return false;
    }

    void cacheMetadata() {
        name_ = shm_->name;
        latencySamples_ = shm_->latencySamples;
        controllerParameterCount_ = shm_->controllerParameterCount;
        componentParameterCount_ = shm_->componentParameterCount;
        componentStateResult_ = shm_->componentStateResult;
        hostRequests_ = shm_->hostRequests;
        hostCreated_ = shm_->hostCreated;
        unitCount_ = shm_->unitCount;
        programListCount_ = shm_->programListCount;
        hostRequestCid_ = shm_->hostRequestCid;
        vtableModule_ = shm_->vtableModule;
        slot0_ = shm_->slot0;
        slot8_ = shm_->slot8;

        params_.clear();
        const int nParams = (std::min)(shm_->totalParams, kMaxMetaParams);
        for (int i = 0; i < nParams; ++i) {
            params_.push_back({shm_->metaParams[i].id, shm_->metaParams[i].name,
                               shm_->metaParams[i].value});
        }

        exprs_.clear();
        const int nExprs = (std::min)(shm_->totalExprs, kMaxMetaExprs);
        for (int i = 0; i < nExprs; ++i) {
            exprs_.push_back({shm_->metaExprs[i].typeId, shm_->metaExprs[i].title,
                              shm_->metaExprs[i].minimum, shm_->metaExprs[i].maximum,
                              shm_->metaExprs[i].defaultValue});
        }
    }

    void shutdown() {
        std::lock_guard<std::mutex> lock(ipcMutex_);
        if (hProcess_ && shm_ && hReq_ && hResp_ && !dead_.load(std::memory_order_acquire)) {
            shm_->op = SandboxOp::Shutdown;
            SetEvent(hReq_);
            WaitForSingleObject(hProcess_, 500);
        }
        if (hProcess_) {
            if (WaitForSingleObject(hProcess_, 0) != WAIT_OBJECT_0) {
                TerminateProcess(hProcess_, 0);
            }
            CloseHandle(hProcess_);
            hProcess_ = nullptr;
        }
        if (hReq_) { CloseHandle(hReq_); hReq_ = nullptr; }
        if (hResp_) { CloseHandle(hResp_); hResp_ = nullptr; }
        if (shm_) { UnmapViewOfFile(shm_); shm_ = nullptr; }
        if (hMap_) { CloseHandle(hMap_); hMap_ = nullptr; }
    }

    struct CtrlPending {
        std::atomic<bool> set{false};
        std::uint32_t id{0};
        double value{0.0};
        int offset{0};
    };

    struct ParamEntry {
        std::uint32_t id;
        std::string name;
        float value;
    };
    struct ExprEntry {
        int typeId;
        std::string title;
        double minimum;
        double maximum;
        double defaultValue;
    };

    std::string prefix_;
    double sampleRate_{48000.0};
    std::uint32_t maxFrames_{1024};

    HANDLE hMap_{nullptr};
    mutable SandboxShared* shm_{nullptr};
    HANDLE hReq_{nullptr};
    HANDLE hResp_{nullptr};
    HANDLE hProcess_{nullptr};
    std::uint32_t workerPid_{0};

    mutable std::mutex ipcMutex_;
    mutable std::atomic<bool> dead_{false};
    mutable std::string crashError_;

    std::atomic<int> processCalls_{0};
    std::atomic<int> changeBlocks_{0};
    std::atomic<std::uint32_t> lastChangeId_{0};
    std::atomic<int> lastProcessResult_{-999};

    mutable CtrlPending ctrlPending_[kMaxPendingParams];
    SandboxShared::ParamChange audioParams_[kMaxPendingParams]{};
    int audioParamCount_{0};
    SandboxShared::NoteEvent audioNotes_[kMaxNoteEvents]{};
    int audioNoteCount_{0};
    SandboxShared::CcEvent audioCcs_[kMaxCcEvents]{};
    int audioCcCount_{0};
    SandboxShared::ExprEvent audioExprs_[kMaxExprEvents]{};
    int audioExprCount_{0};

    std::string name_{"plugin"};
    int latencySamples_{0};
    int controllerParameterCount_{-1};
    int componentParameterCount_{-1};
    int componentStateResult_{-1};
    int hostRequests_{0};
    int hostCreated_{0};
    int unitCount_{-1};
    int programListCount_{-1};
    std::string hostRequestCid_;
    std::string vtableModule_;
    std::string slot0_;
    std::string slot8_;
    std::vector<ParamEntry> params_;
    std::vector<ExprEntry> exprs_;
};

} // namespace

std::unique_ptr<VstInsert> VstInsert::load(const std::string& path, double sampleRate,
                                           std::uint32_t maxFrames, std::string& error) {
    return SandboxedVstInsert::create(path, sampleRate, maxFrames, error);
}

int runVstSandboxWorker(const std::string& prefix, unsigned long parentPid) {
    // Suppress Windows Error Reporting popups so a crashing plugin exits cleanly
    // and the parent engine detects it immediately without UI freeze.
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    OleInitialize(nullptr);

    const std::string shmName = prefix + "_shm";
    const std::string reqName = prefix + "_req";
    const std::string respName = prefix + "_resp";

    HANDLE hMap = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, shmName.c_str());
    if (!hMap) return 2;
    auto* shm = static_cast<SandboxShared*>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SandboxShared)));
    if (!shm || shm->magic != kSandboxMagic || shm->version != kSandboxVersion) {
        if (shm) UnmapViewOfFile(shm);
        CloseHandle(hMap);
        return 3;
    }

    HANDLE hReq = OpenEventA(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, reqName.c_str());
    HANDLE hResp = OpenEventA(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, respName.c_str());
    HANDLE hParent = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(parentPid));
    if (!hReq || !hResp || !hParent) {
        if (hReq) CloseHandle(hReq);
        if (hResp) CloseHandle(hResp);
        if (hParent) CloseHandle(hParent);
        UnmapViewOfFile(shm);
        CloseHandle(hMap);
        return 4;
    }

    std::unique_ptr<VstInsert> insert;
    float* channelPtrs[kMaxChannels]{};

    for (;;) {
        HANDLE waits[2] = {hReq, hParent};
        const DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
        if (w != WAIT_OBJECT_0) {
            // Parent exited or wait failed -> exit cleanly with no orphans.
            break;
        }

        shm->ok = 0;
        shm->error[0] = '\0';
        const SandboxOp op = shm->op;

        if (op == SandboxOp::Shutdown) {
            shm->ok = 1;
            SetEvent(hResp);
            break;
        }

        if (op == SandboxOp::CrashForTest) {
            // Deliberate unhandled access violation to verify parent survival.
            volatile int* bad = nullptr;
            *bad = 1;
        }

        if (op == SandboxOp::Load) {
            std::string err;
            insert.reset(loadInProcessGuarded(shm->path, shm->sampleRate, shm->maxFrames, err));
            if (!insert) {
                copyStr(shm->error, sizeof(shm->error), err);
                shm->ok = 0;
            } else {
                copyStr(shm->name, sizeof(shm->name), insert->name());
                shm->latencySamples = insert->latencySamples();
                shm->controllerParameterCount = insert->controllerParameterCount();
                shm->componentParameterCount = insert->componentParameterCount();
                shm->componentStateResult = insert->componentStateResult();
                shm->hostRequests = insert->hostRequests();
                shm->hostCreated = insert->hostCreated();
                shm->unitCount = insert->unitCount();
                shm->programListCount = insert->programListCount();
                copyStr(shm->hostRequestCid, sizeof(shm->hostRequestCid), insert->hostRequestCid());
                copyStr(shm->vtableModule, sizeof(shm->vtableModule), insert->vtableModule());
                copyStr(shm->slot0, sizeof(shm->slot0), insert->vtableEntry(0));
                copyStr(shm->slot8, sizeof(shm->slot8), insert->vtableEntry(8));

                const int nParams = (std::min)(insert->parameterCount(), kMaxMetaParams);
                shm->totalParams = nParams;
                for (int i = 0; i < nParams; ++i) {
                    shm->metaParams[i].id = insert->parameterId(i);
                    copyStr(shm->metaParams[i].name, sizeof(shm->metaParams[i].name),
                            insert->parameterName(i));
                    shm->metaParams[i].value = insert->parameterValue(i);
                }

                const int nExprs = (std::min)(insert->expressionCount(), kMaxMetaExprs);
                shm->totalExprs = nExprs;
                for (int i = 0; i < nExprs; ++i) {
                    int typeId = 0;
                    std::string title;
                    double mn = 0, mx = 0, def = 0;
                    if (insert->expressionInfo(i, typeId, title, mn, mx, def)) {
                        shm->metaExprs[i].typeId = typeId;
                        copyStr(shm->metaExprs[i].title, sizeof(shm->metaExprs[i].title), title);
                        shm->metaExprs[i].minimum = mn;
                        shm->metaExprs[i].maximum = mx;
                        shm->metaExprs[i].defaultValue = def;
                    }
                }
                shm->ok = 1;
            }
        } else if (!insert) {
            copyStr(shm->error, sizeof(shm->error), "no plugin loaded in worker");
        } else if (op == SandboxOp::Process) {
            const int nParams = (std::min)(shm->paramCount, kMaxPendingParams);
            for (int i = 0; i < nParams; ++i) {
                const auto& p = shm->paramsIn[i];
                if (p.isIndex) {
                    insert->setParameterAt(static_cast<int>(p.id), static_cast<float>(p.value), p.offset);
                } else {
                    insert->setParameterAt(p.id, p.value, p.offset);
                }
            }
            const int nNotes = (std::min)(shm->noteCount, kMaxNoteEvents);
            for (int i = 0; i < nNotes; ++i) {
                const auto& n = shm->notesIn[i];
                if (n.kind == 0) insert->noteOn(n.channel, n.key, n.velocity);
                else if (n.kind == 1) insert->noteOff(n.channel, n.key);
                else if (n.kind == 2) insert->noteOnAt(n.channel, n.key, n.velocity, n.offset, n.length);
            }
            const int nCcs = (std::min)(shm->ccCount, kMaxCcEvents);
            for (int i = 0; i < nCcs; ++i) {
                const auto& c = shm->ccsIn[i];
                insert->controlChange(c.channel, c.controller, c.value);
            }
            const int nExprs = (std::min)(shm->exprCount, kMaxExprEvents);
            for (int i = 0; i < nExprs; ++i) {
                const auto& e = shm->exprsIn[i];
                insert->noteExpression(e.channel, e.key, e.typeId, e.value, e.offset);
            }

            const int ch = (std::min)(shm->channels, kMaxChannels);
            const std::uint32_t fr = (std::min)(shm->frames, kMaxFrames);
            for (int c = 0; c < ch; ++c) channelPtrs[c] = shm->audio[c];
            insert->process(channelPtrs, ch, fr);
            shm->processCalls = insert->processCalls();
            shm->changeBlocks = insert->changeBlocks();
            shm->lastChangeId = static_cast<std::uint32_t>(insert->lastChangeId());
            shm->lastProcessResult = insert->lastProcessResult();
            shm->ok = 1;
        } else if (op == SandboxOp::Reset) {
            insert->reset(shm->sampleRate, shm->maxFrames);
            shm->ok = 1;
        } else if (op == SandboxOp::GetState) {
            const int nParams = (std::min)(shm->paramCount, kMaxPendingParams);
            for (int i = 0; i < nParams; ++i) {
                const auto& p = shm->paramsIn[i];
                insert->setParameterAt(p.id, p.value, p.offset);
            }
            const std::string hex = insert->getState();
            const std::size_t n = (std::min)(hex.size(), kMaxStateHex - 1);
            if (n > 0) std::memcpy(shm->stateHex, hex.data(), n);
            shm->stateHex[n] = '\0';
            shm->stateSize = static_cast<std::uint32_t>(n);
            shm->ok = 1;
        } else if (op == SandboxOp::SetState) {
            const std::size_t n = (std::min)(static_cast<std::size_t>(shm->stateSize), kMaxStateHex - 1);
            const bool restored = insert->setState(std::string(shm->stateHex, n));
            shm->ok = restored ? 1 : 0;
        } else if (op == SandboxOp::QueryParamById) {
            const int nParams = (std::min)(shm->paramCount, kMaxPendingParams);
            for (int i = 0; i < nParams; ++i) {
                const auto& p = shm->paramsIn[i];
                insert->setParameterAt(p.id, p.value, p.offset);
            }
            shm->queryValue = insert->parameterValueById(shm->queryId);
            shm->ok = 1;
        } else if (op == SandboxOp::QueryParamByIndex) {
            shm->queryValue = static_cast<double>(insert->parameterValue(shm->queryIndex));
            shm->ok = 1;
        }

        SetEvent(hResp);
    }

    insert.reset();
    CloseHandle(hParent);
    CloseHandle(hResp);
    CloseHandle(hReq);
    UnmapViewOfFile(shm);
    CloseHandle(hMap);
    return 0;
}

} // namespace cashout
