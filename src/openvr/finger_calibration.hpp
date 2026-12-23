#pragma once
#include <algorithm>
#include <cmath>
#include "runtime/finger_reports.hpp"

namespace lh::openvr {

using FingerValues = std::array<double, 4>;

inline bool UnitReading(double x) { return std::isfinite(x) && x >= 0 && x <= 1; }

struct FingerProfile {
  FingerValues open{}, rest{}, closed{};
  bool operator==(const FingerProfile&) const = default;

  int InvalidFinger(const FingerValues& width = {}) const {
    for (int i = 0; i < 4; ++i)
      if (!UnitReading(open[i]) || !UnitReading(rest[i]) || !UnitReading(closed[i]) ||
          !UnitReading(width[i]) || width[i] > .060000001 ||
          closed[i] - open[i] + 1e-9 < std::max(.20, 5 * width[i]) ||
          rest[i] < open[i] - .060000001 || rest[i] > closed[i] + .060000001) return i;
    return -1;
  }

  std::array<float, 4> Targets(FingerValues p) const {
    std::array<float, 4> result;
    for (int i = 0; i < 4; ++i)
      result[i] = UnitReading(p[i]) ? float(std::clamp((p[i] - open[i]) / (closed[i] - open[i]), 0., 1.)) : 0;
    return result;
  }
};

// Steps 0..2 measure rest, open, closed. Each lift is followed by a return hold.
struct FingerCalibration {
  static constexpr int kVerified = 11;
  FingerProfile candidate;
  FingerValues widths{}, raw{};
  std::array<float, 4> initial{1, 1, 1, 1};
  int step = 0, failedFinger = -1;
  unsigned neighbours = 0;
  const char* error = "";
  bool measuring = false, haveRaw = false, preview = false;
  size_t count = 0;
  double start = 0, first = 0, last = 0, rawTime = 0;
  uint64_t sequence = 0;
  std::array<FingerValues, 1024> samples;

  void Begin(double now) {
    measuring = true;
    error = "";
    failedFinger = -1;
    count = 0;
    start = now;
  }

  void Reject(const char* reason, int finger = -1) {
    error = reason;
    failedFinger = finger;
    measuring = false;
  }

  void Tick(double now) {
    if (measuring && now - start >= 4) Reject("sparse");
  }

  bool Receive(const runtime::FingerReport& r) {
    if (!std::isfinite(r.time) || r.time < last) return false;
    last = r.time;
    if (r.sequence && r.sequence <= sequence) return true;
    if (r.sequence) {
      sequence = r.sequence;
      raw = r.proximity;
      rawTime = r.time;
      haveRaw = std::all_of(raw.begin(), raw.end(), UnitReading);
    }
    if (!measuring || r.time - start < .3 - 1e-9) return true;
    if (r.time - start > 4) Reject("sparse");
    else if (r.triggerUnknown || !UnitReading(r.trigger) || r.trigger > .05 || r.click) Reject("trigger");
    else if (r.sequence) {
      // Only A1 reports refresh trigger touch and grip force.
      if (step == 1 && r.triggerTouch) Reject("trigger");
      else if (!UnitReading(r.grip) || r.grip > .35) Reject("grip");
      else if (!haveRaw || count == samples.size()) Reject("invalid");
      else {
        if (!count) first = r.time;
        samples[count++] = raw;
        if (count >= 5 && r.time - first >= .5 - 1e-9) Finish();
      }
    }
    return true;
  }

 private:
  void Finish() {
    FingerValues median, variation;
    std::array<double, 1024> values;
    auto percentile = [&](double fraction) {
      const double index = fraction * (count - 1);
      return std::lerp(values[size_t(index)], values[size_t(std::ceil(index))], index - std::floor(index));
    };
    for (int i = 0; i < 4; ++i) {
      for (size_t j = 0; j < count; ++j) values[j] = samples[j][i];
      std::sort(values.begin(), values.begin() + count);
      median[i] = percentile(.5);
      variation[i] = percentile(.9) - percentile(.1);
      if (variation[i] > .060000001) return Reject("unstable", i);
    }
    if (step < 3) {
      auto next = widths;
      for (int i = 0; i < 4; ++i) next[i] = std::max(next[i], variation[i]);
      if (step == 0) candidate.rest = median;
      if (step == 1) candidate.open = median;
      if (step == 2) {
        candidate.closed = median;
        int bad = candidate.InvalidFinger(next);
        if (bad >= 0) return Reject("range", bad);
      }
      widths = next;
    } else {
      const int finger = (step - 3) / 2;
      const auto curl = candidate.Targets(median);
      if (step % 2) {
        const float drop = initial[finger] - curl[finger];
        if (drop < .4f - 1e-6f) return Reject("lift", finger);
        for (int i = 0; i < 4; ++i)
          if (std::abs(i - finger) == 1 && std::abs(initial[i] - curl[i]) > .5f * drop + 1e-6f) neighbours |= 1u << i;
      } else {
        if (std::abs(initial[finger] - curl[finger]) > .15f + 1e-6f) return Reject("return", finger);
        // The return hold is also the starting grip for the next lift.
        if (finger < 3 && curl[finger+1] < .4f) return Reject("return", finger+1);
        initial = curl;
      }
    }
    measuring = false;
    ++step;
  }
};

}  // namespace lh::openvr
