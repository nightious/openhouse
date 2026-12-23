#pragma once
#include <future>
#include <memory>
#include "finger_profiles.hpp"
#include "hand_skeleton.hpp"

namespace lh::openvr {

// A mapping change or any failed free-hand submission invalidates the last captured frame.
struct FingerFrame {
  uint64_t sequence = 0;
  double time = -1;
  std::optional<FingerProfile> profile{};
  bool pending = false, reconnect = false, wantJoints = false;

  void SetProfile(std::optional<FingerProfile> next) {
    profile = next;
    pending = true;
    time = -1;
  }
  void Reset() {
    reconnect = true;
    time = -1;
  }
  // Activation may still be loading the skeleton. Apply changes only at submission.
  void Apply(HandSkeleton& hand, bool ready) {
    if (!pending && !reconnect) return;
    hand.SetProfile(ready ? profile : std::nullopt, reconnect);
    pending = reconnect = false;
  }

  void Submit(double now, bool captured, bool success) {
    wantJoints = false;
    if (!success) time = -1;
    else if (captured) { time = now; ++sequence; }
  }
  bool Fresh(double now) const { return time >= 0 && now >= time && now - time <= .25; }
};

// Driver thread only. The overlay can request transitions, never supply endpoints.
struct FingerSetup {
  using json = nlohmann::json;
  std::string serial;
  uint64_t client = 0, generation = 1;
  double renewed = 0, lastPreview = 0;
  FingerCalibration hold{};

  std::future<FingerSnapshot> write;
  std::shared_ptr<std::atomic_flag> claimed;
  std::string editing;
  uint64_t writer = 0;

  void Persist(const std::filesystem::path& path, FingerEdit edit, uint64_t sender) {
    claimed = std::make_shared<std::atomic_flag>();
    editing = edit.serial;
    writer = sender;
    write = std::async(std::launch::async, [path, edit, flag = claimed] {
      return ReadFingerProfiles(path, &edit, flag.get());
    });
  }

  void Discard(const FingerProfiles& profiles, FingerFrame* frame) {
    if (hold.preview && frame) frame->SetProfile(ProfileFor(profiles, serial));
    hold = {};
    ++generation;
  }

  void Cancel(runtime::FingerSource& source, const FingerProfiles& profiles, FingerFrame* frame) {
    if (write.valid()) claimed->test_and_set();
    source.SelectFingers({}, 0);
    Discard(profiles, frame);
    serial.clear();
    client = 0;
  }

  void Poll(runtime::FingerSource& source, double now, double clock, const FingerProfiles& profiles, FingerFrame& frame) {
    if (!client) return;
    if (hold.preview) {
      // Allow a brief handoff, but keepAlive cannot sustain a preview without free-hand output.
      if (frame.Fresh(now)) lastPreview = frame.time;
      if (now < lastPreview || now - lastPreview >= .5) return Cancel(source, profiles, &frame);
    }
    runtime::FingerBatch batch;
    if (clock < renewed || clock - renewed >= 3 || !source.TakeFingers(serial, batch) ||
        batch.overflow || now < hold.last) return Cancel(source, profiles, &frame);
    for (size_t i = 0; i < batch.count; ++i)
      if (!hold.Receive(batch.reports[i])) return Cancel(source, profiles, &frame);
    hold.Tick(now);
  }

  static const std::string* CommandSerial(const json& j) {
    auto it = j.find("serial");
    return it == j.end() ? nullptr : it->get_ptr<const std::string*>();
  }

  bool Command(const json& j, uint64_t sender, double now, double clock, bool enabled,
               runtime::FingerSource& source, const std::filesystem::path& path, const FingerProfiles& profiles,
               FingerFrame& frame, const runtime::FingerConnection& connection, bool active) {
    const auto* name = CommandSerial(j);
    if (!name || name->empty() || !j.contains("generation") || !j.at("generation").is_number_unsigned() ||
        j.at("generation") != generation || !j.contains("action")) return false;
    const auto& id = *name;
    const auto& action = j.at("action");
    if (!sender || (!active && action != "reset") || (write.valid() && action != "keepAlive" && action != "cancel") ||
        !connection.attached || source.Fingers(id) != connection) return false;
    if (!client) {
      if (!j.contains("epoch") || !j.at("epoch").is_number_unsigned() || j.at("epoch") != connection.epoch) return false;
      if (action == "reset" && profiles.count(id)) {
        Persist(path, {id, profiles.at(id), {}}, sender);
        return true;
      } else if (action == "start" && enabled && frame.Fresh(now) && source.SelectFingers(id, connection.epoch)) {
        serial = id;
        client = sender;
        renewed = clock;
      } else return false;
      ++generation;
      return true;
    }
    if (client != sender || serial != id || clock < renewed || clock - renewed >= 3) return false;
    if (action == "cancel") {
      if (write.valid() && claimed->test_and_set()) return false;
      Cancel(source, profiles, &frame);
      return true;
    }
    if (!enabled) return false;
    if (action == "keepAlive") { renewed = clock; return true; }
    if (!j.contains("step") || !j.at("step").is_number_unsigned()) return false;
    // A hold can finish while Start over is in flight. It still targets the same draft.
    if (action == "retry" && (j.at("step") == hold.step || (hold.step && j.at("step") == hold.step - 1))) {
      Discard(profiles, &frame);
      renewed = clock;
    } else if (j.at("step") != hold.step) return false;
    else if (action == "redoOpen" && hold.step >= 2 && !hold.measuring) {
      const auto rest = hold.candidate.rest, widths = hold.restWidths;
      Discard(profiles, &frame);
      hold.candidate.rest = rest;
      hold.widths = hold.restWidths = widths;
      hold.step = 1;
      renewed = clock;
    } else if (action == "capture" && !hold.measuring && hold.step < hold.kVerified) {
      hold.Begin(now);
    } else if (action == "preview" && hold.step == hold.kVerified && !hold.preview) {
      frame.SetProfile(hold.candidate);
      frame.wantJoints = true;  // The previous telemetry request may already have been consumed.
      lastPreview = now;
      hold.preview = true;
    } else if (action == "save" && hold.preview && frame.Fresh(now)) {
      Persist(path, {serial, ProfileFor(profiles, serial), hold.candidate}, sender);
      renewed = clock;
    } else return false;
    return true;
  }

  json Status(const std::string& id, double now, bool saved, bool fileError, const FingerFrame& frame = {}) const {
    json status{{"saved", saved}, {"fileError", fileError}, {"generation", generation}, {"busy", client != 0 || write.valid()}};
    if (id != serial || !client) return status;
    status["step"] = hold.step;
    status["preview"] = hold.preview && frame.Fresh(now);
    status["previewPending"] = hold.preview && !frame.Fresh(now);
    status["measuring"] = hold.measuring;
    status["count"] = hold.count;
    status["elapsed"] = hold.measuring ? std::clamp(now - hold.start, 0., 8.) : 0;
    status["guidance"] = hold.guidance;
    status["stability"] = hold.Stability();
    status["canRedoOpen"] = hold.step >= 2 && !hold.measuring;
    status["error"] = hold.error;
    status["failedFinger"] = hold.failedFinger;
    status["neighbours"] = hold.neighbours;
    if (hold.haveRaw && now >= hold.rawTime && now - hold.rawTime <= .25) status["raw"] = hold.raw;
    return status;
  }
};

}  // namespace lh::openvr
