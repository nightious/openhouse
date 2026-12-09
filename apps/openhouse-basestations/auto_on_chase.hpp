// The turn-on at start, and the stations it missed looked for again (openhouse-basestations).
//
// Only the decisions: which stations are turned on, when the next scan is due, what a command that came in
// while scanning cancels. The scans and the commands themselves stay in main.cpp.
//
//   Begin(targets)      the stations to turn on (room serials, or a station's id when it's no room's)
//   (commands queued while scanning: Config / PowerRequested; nothing is sent to what they cancel)
//   Sent(key, ok)       each command's result: a station turned on leaves the list
//   StartChase(now)     any left: a 5 s scan at once, then 5 s rest and a 5 s scan again, for a minute
#pragma once

#include <chrono>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace openhouse::basestations {

using ChaseClock = std::chrono::steady_clock;

// A station heard in a scan, for the turn-on when the room has no stations yet.
struct FoundStation {
  std::string key;        // what it's turned on by (its Bluetooth id)
  std::string unchecked;  // the room serial in "noAutoOn" it is, "" none
  int version = 0;        // 1, 2; 0 not a base station
};

// What the turn-on at start goes to: the room's stations with "Turn on automatically" checked (found or not:
// the ones not found are looked for), or with no room yet, every station heard but those unchecked.
inline std::vector<std::string> AutoOnTargets(const std::vector<std::pair<std::string, bool>>& roomBases,
                                              const std::vector<FoundStation>& found,
                                              const std::set<std::string>& noAutoOn) {
  std::vector<std::string> out;
  if (!roomBases.empty()) {
    for (const auto& [serial, autoOn] : roomBases)
      if (autoOn && !noAutoOn.count(serial)) out.push_back(serial);
    return out;
  }
  for (const auto& s : found)
    if (s.version && s.unchecked.empty()) out.push_back(s.key);
  return out;
}

class AutoOnChase {
 public:
  static constexpr auto kRest = std::chrono::seconds(5);
  static constexpr auto kLimit = std::chrono::minutes(1);

  void Begin(const std::vector<std::string>& targets) {
    pending_ = std::set<std::string>(targets.begin(), targets.end());
    active_ = false;
  }
  // After the first sends: the ones left looked for (false: none left, nothing to do).
  bool StartChase(ChaseClock::time_point now) {
    active_ = !pending_.empty();
    since_ = nextScan_ = now;
    return active_;
  }
  bool Active() const { return active_; }
  const std::set<std::string>& Pending() const { return pending_; }

  bool ScanDue(ChaseClock::time_point now) const { return active_ && now >= nextScan_; }
  void Scanned(ChaseClock::time_point now) { nextScan_ = now + kRest; }
  bool Expired(ChaseClock::time_point now) const { return active_ && now - since_ >= kLimit; }
  bool Done() const { return pending_.empty(); }
  void Finish() {
    pending_.clear();
    active_ = false;
  }

  // Of the stations still to turn on, the ones heard in the last scan.
  std::vector<std::string> ToSend(const std::set<std::string>& heard) const {
    std::vector<std::string> out;
    for (const auto& k : pending_)
      if (heard.count(k)) out.push_back(k);
    return out;
  }
  // A command's result (the turn-on's own, or one sent by hand): on, it's done.
  void Sent(const std::string& key, bool ok) {
    if (ok) pending_.erase(key);
    if (pending_.empty()) active_ = false;
  }

  // Cancels, from the commands (also those that came in while scanning).
  void Cancel(const std::string& key) {
    pending_.erase(key);
    if (pending_.empty()) active_ = false;
  }
  void CancelAll() { Finish(); }
  // Turned off or to standby by hand: left alone.
  void PowerRequested(const std::string& key, const std::string& state) {
    if (state != "on") Cancel(key);
  }
  // Management or power with openhouse off: all of it stops. A station unchecked: that one.
  void Config(bool manage, bool autoPower, const std::set<std::string>& noAutoOn) {
    if (!manage || !autoPower) { CancelAll(); return; }
    for (const auto& k : noAutoOn) Cancel(k);
  }

 private:
  std::set<std::string> pending_;
  bool active_ = false;
  ChaseClock::time_point since_{}, nextScan_{};
};

}  // namespace openhouse::basestations
