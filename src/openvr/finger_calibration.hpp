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
  FingerValues widths{}, restWidths{}, raw{};
  std::array<float, 4> initial{1, 1, 1, 1};
  int step = 0, failedFinger = -1;
  unsigned neighbours = 0;
  const char* error = "";
  const char* guidance = "";
  bool measuring = false, haveRaw = false, preview = false;
  size_t head = 0, count = 0;
  double start = 0, last = 0, rawTime = 0;
  uint64_t sequence = 0;
  struct Sample { double time; FingerValues values; };
  std::array<Sample, 1024> samples;

  void Begin(double now) {
    measuring = true;
    error = guidance = "";
    failedFinger = -1;
    count = 0;
    start = now;
  }

  double Stability() const {
    return measuring && count ? std::min({1., count / 5., (rawTime - samples[head].time) / .5}) : 0;
  }

  void Tick(double now) {
    if (measuring && now - start >= 8) {
      error = *guidance ? guidance : "sparse";
      measuring = false;
    }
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
    if (r.time - start > 8) Tick(r.time);
    if (*error || step == kVerified || (measuring && r.time - start < .3 - 1e-9)) return true;
    if (r.triggerUnknown || !UnitReading(r.trigger)) ResetWindow("trigger");
    else if (r.trigger > .05 || r.click) ResetWindow("release");
    else if (r.sequence) {
      // Only A1 reports refresh trigger touch and grip force.
      if (step == 1 && r.triggerTouch) ResetWindow("release", 0);
      else if (!UnitReading(r.grip) || r.grip > .35) ResetWindow("grip");
      else if (!haveRaw) ResetWindow("invalid");
      else if (measuring) AddSample();
      else CheckPose(raw, widths);
    }
    return true;
  }

 private:
  void ResetWindow(const char* reason, int finger = -1) {
    guidance = reason;
    failedFinger = finger;
    count = 0;
  }

  const Sample& At(size_t i) const { return samples[(head + i) % samples.size()]; }

  void AddSample() {
    // Retain the sample bracketing the start of the last half second, even at irregular report rates.
    while (count == samples.size() || (count > 1 && rawTime - At(1).time >= .5 - 1e-9)) {
      head = (head + 1) % samples.size();
      --count;
    }
    if (count && rawTime - At(count - 1).time > .5) ResetWindow("sparse");
    if (count) {
      for (int i = 0; i < 4; ++i)
        if (std::abs(raw[i] - At(count - 1).values[i]) > .060000001) {
          ResetWindow("unstable", i);
          break;
        }
    }
    samples[(head + count++) % samples.size()] = {rawTime, raw};
    if (count < 5 || rawTime - At(0).time < .5 - 1e-9) return;

    FingerValues median, variation;
    std::array<double, 1024> values;
    auto percentile = [&](double fraction) {
      const double index = fraction * (count - 1);
      return std::lerp(values[size_t(index)], values[size_t(std::ceil(index))], index - std::floor(index));
    };
    for (int i = 0; i < 4; ++i) {
      for (size_t j = 0; j < count; ++j) values[j] = At(j).values[i];
      std::sort(values.begin(), values.begin() + count);
      median[i] = percentile(.5);
      variation[i] = percentile(.9) - percentile(.1);
      if (variation[i] > .060000001) {
        // Retain the stable tail so a slow drift need not cost another full window.
        while (count > 1 && std::abs(At(0).values[i] - raw[i]) > .060000001) {
          head = (head + 1) % samples.size();
          --count;
        }
        guidance = "unstable";
        failedFinger = i;
        return;
      }
    }
    auto next = widths;
    for (int i = 0; i < 4; ++i) next[i] = std::max(next[i], variation[i]);
    if (!CheckPose(median, next)) return;
    if (step < 3) {
      if (step == 0) { candidate.rest = median; restWidths = next; }
      if (step == 1) candidate.open = median;
      if (step == 2) candidate.closed = median;
      widths = next;
    } else {
      const int finger = (step - 3) / 2;
      const auto curl = candidate.Targets(median);
      if (step % 2) {
        const float drop = initial[finger] - curl[finger];
        for (int i = 0; i < 4; ++i)
          if (std::abs(i - finger) == 1 && std::abs(initial[i] - curl[i]) > .5f * drop + 1e-6f) neighbours |= 1u << i;
      } else initial = curl;
    }
    measuring = false;
    ++step;
  }

  bool CheckPose(const FingerValues& p, const FingerValues& width) {
    guidance = "";
    failedFinger = -1;
    auto correct = [&](const char* reason, int i) {
      guidance = reason;
      failedFinger = i;
      return false;
    };
    if (step == 1) {
      for (int i = 0; i < 4; ++i) {
        if (1 - p[i] + 1e-9 < std::max(.20, 5 * width[i]) || p[i] > candidate.rest[i] + .060000001)
          return correct("open", i);
      }
    } else if (step == 2) {
      auto test = candidate;
      test.closed = p;
      const int bad = test.InvalidFinger(width);
      if (bad >= 0) return correct(p[bad] <= test.open[bad] ? "redo" : "range", bad);
    } else if (step >= 3) {
      const int finger = (step - 3) / 2;
      const auto curl = candidate.Targets(p);
      if (step % 2) {
        if (initial[finger] - curl[finger] < .4f - 1e-6f) return correct("lift", finger);
      } else {
        if (std::abs(initial[finger] - curl[finger]) > .15f + 1e-6f) return correct("return", finger);
        if (finger < 3 && curl[finger+1] < .4f) return correct("return", finger+1);
      }
    }
    return true;
  }
};

}  // namespace lh::openvr
