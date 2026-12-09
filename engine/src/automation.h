// Automation: parameter values that follow the transport.
//
// A lane is a target plus a clip of points. The points are normalized inside
// the clip (0..1), so resizing a clip stretches its shape instead of moving
// every point, which is what every DAW does and what makes a drawn curve
// survive an edit.
//
// Evaluation is a pure function (evaluateAutomation) so it can be tested
// exactly, and the state is a fixed array of plain data so the audio thread
// can apply it without allocating. Targets are resolved by the mixer, which
// is the only place that knows about tracks, inserts and instrument channels.
#pragma once

#include <cmath>
#include <cstdint>

namespace cashout {

enum class AutomationTargetKind : int {
    Instrument = 0, // track = channel, param = InstrumentParam
    Effect = 1,     // track = mixer track, slot = insert slot, param = effect parameter
    MixerVolume = 2, // track
    MixerPan = 3,    // track
    InsertBypass = 4, // track, slot
};

enum class AutomationCurve : int {
    Step = 0,
    Linear = 1,
    Smooth = 2,
};

constexpr int kMaxAutomationLanes = 64;
constexpr int kMaxAutomationPoints = 64;

struct AutomationPoint {
    /** 0..1 inside the clip. */
    double position{0.0};
    float value{0.0f};
    /** Curve from this point to the next one. */
    AutomationCurve curve{AutomationCurve::Linear};
};

struct AutomationLane {
    int id{-1};
    AutomationTargetKind kind{AutomationTargetKind::Instrument};
    int track{0};
    int slot{0};
    int param{0};
    double startSeconds{0.0};
    double lengthSeconds{10.0};
    bool loop{true};
    bool enabled{true};
    AutomationPoint points[kMaxAutomationPoints];
    int pointCount{0};
};

struct AutomationState {
    AutomationLane lanes[kMaxAutomationLanes];
    int laneCount{0};

    AutomationLane* find(int id) {
        for (int i = 0; i < laneCount; ++i) {
            if (lanes[i].id == id) return &lanes[i];
        }
        return nullptr;
    }

    AutomationLane* upsert(int id) {
        if (auto* existing = find(id)) return existing;
        if (laneCount >= kMaxAutomationLanes) return nullptr;
        auto& lane = lanes[laneCount++];
        lane = AutomationLane{};
        lane.id = id;
        return &lane;
    }

    void clear() { laneCount = 0; }
};

// Keeps points ordered; called when a point is added (on the audio thread,
// but bounded by 64 and only on a command).
inline void sortAutomationPoints(AutomationLane& lane) {
    for (int i = 1; i < lane.pointCount; ++i) {
        AutomationPoint key = lane.points[i];
        int j = i - 1;
        while (j >= 0 && lane.points[j].position > key.position) {
            lane.points[j + 1] = lane.points[j];
            --j;
        }
        lane.points[j + 1] = key;
    }
}

inline float interpolateValue(float from, float to, double t, AutomationCurve curve) {
    const auto clamped = static_cast<float>((std::max)(0.0, (std::min)(1.0, t)));
    switch (curve) {
        case AutomationCurve::Step:
            return from;
        case AutomationCurve::Smooth: {
            // Smoothstep: zero slope at both ends, so a curve that meets a
            // held value does not kink.
            const float s = clamped * clamped * (3.0f - 2.0f * clamped);
            return from + (to - from) * s;
        }
        case AutomationCurve::Linear:
        default:
            return from + (to - from) * clamped;
    }
}

/**
 * The lane's value at an absolute project time.
 *
 * Returns false when the lane is disabled, has no points, or the time is
 * outside the clip (a non-looping clip does not hold its last value forever:
 * after its end the parameter is left alone, which is what lets a second clip
 * take over).
 */
inline bool evaluateAutomation(const AutomationLane& lane, double seconds, float& value) {
    if (!lane.enabled || lane.pointCount == 0 || lane.lengthSeconds <= 0.0) return false;

    double local = seconds - lane.startSeconds;
    if (local < 0.0) return false;
    if (lane.loop) {
        local = std::fmod(local, lane.lengthSeconds);
        if (local < 0.0) local += lane.lengthSeconds;
    } else if (local > lane.lengthSeconds) {
        return false;
    }

    const double t = local / lane.lengthSeconds;
    const AutomationPoint& first = lane.points[0];
    if (t <= first.position) {
        value = first.value;
        return true;
    }
    for (int i = 0; i + 1 < lane.pointCount; ++i) {
        const AutomationPoint& a = lane.points[i];
        const AutomationPoint& b = lane.points[i + 1];
        if (t <= b.position) {
            const double span = b.position - a.position;
            const double inner = span > 0.0 ? (t - a.position) / span : 1.0;
            value = interpolateValue(a.value, b.value, inner, a.curve);
            return true;
        }
    }
    value = lane.points[lane.pointCount - 1].value;
    return true;
}

} // namespace cashout
