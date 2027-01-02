#pragma once

#include <memory>
#include <string>

#include "../doorman-dongle-manager/dongle.hpp"
#include "common/i18n.hpp"

namespace openhouse::updater {

// The dongle's own firmware update outlives the run that queued it.
struct DongleJob {
  std::string state;   // "", "holding" (the driver letting go of it), "writing", "restarting", "done", "failed"
  float progress = 0;
  std::string error;
  double startT = 0;
  bool held = false;   // asked the driver to let go of it (given back when it's over)
  bool valve = false;  // an Index or NekoVR radio moving onto its bank build through Valve's bootloader
  std::shared_ptr<dongle::BankResult> bank{};

  bool Busy() const { return state == "holding" || state == "writing" || state == "restarting"; }

  bool TryStart(double now, bool hold) {
    if (Busy()) return false;
    *this = {hold ? "holding" : "writing", 0, "", now, hold};
    return true;
  }

  void PollBank(double now) {
    if (!bank) return;
    const bool ready = bank->ready;
    progress = bank->progress;
    if (!ready) return;
    state = bank->ok ? "restarting" : "failed";
    if (!bank->ok) error = bank->message;
    startT = now;
    bank.reset();
  }

  bool TakeRelease(bool missing) {
    if (state == "holding" && missing) {
      state = "failed";
      error = TR("Dongle unplugged.");
    }
    if (!held || (state != "done" && state != "failed")) return false;
    held = false;
    return true;
  }
};

}  // namespace openhouse::updater
