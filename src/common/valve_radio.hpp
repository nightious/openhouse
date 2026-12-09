// Valve's radios (the Index HMD's, a NekoVR receiver's) through Valve's serial-DFU bootloader (nRF5 SDK 15.2,
// ai/doorman/index-radio.md): flashing Doorman on, or SteamVR's stock radio firmware back. The installer and the
// updater share it.
#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>
#include <set>
#include <string>

namespace lh::valve_radio {

// "CEE3A511F0-RYB": the chip part (uppercase), the same in the application and the bootloader.
std::string Chip(const std::string& serial);
// SteamVR's newest Index radio package (its signed init packet is the reference), "" none.
std::string IndexRadioPackage(const std::string& steamvrRoot);
// A stock radio into its bootloader (Valve's "reboot into ISP" feature report).
bool TriggerIndexRadioDfu(const std::string& serial);

using Progress = std::function<void(float, const std::string&)>;  // 0..1, and what's happening
// enterDfu puts the radio in Valve's bootloader (a stock radio: TriggerIndexRadioDfu; Doorman: cmd 0x10), after
// everything is loaded; it may set the bootloader's serial when it knows it (a NekoVR radio: the one on its hub port),
// and why when it fails (shown instead of the generic error).
using EnterDfu = std::function<bool(std::string& serial, std::string* why)>;
// Flashes the image file (linked for 0x26000) onto the radio, or with restore SteamVR's stock firmware out of the
// package (image unused); either way signed at the version the bootloader holds. A missing image fails before the
// radio is touched. serial: its USB serial, "" to take the bootloader that appears; receiverHubs: the NekoVR
// receivers' hubs, whose bootloaders such a one never takes (a headset image there would erase NekoVR's firmware).
// imageFor: the image picked by the application version the bootloader holds (read before anything is written):
// a file, "" for SteamVR's stock firmware out of the package, or "-" for none (fails as a missing file, nothing written,
// the bootloader exited). It replaces image and restore. It may raise version
// (the held one going in) to sign at a newer one (NekoSignVersion).
using ImageFor = std::function<std::string(uint32_t& version)>;
bool FlashIndexRadio(const std::string& serial, const EnterDfu& enterDfu, bool restore, const std::string& image,
                     const std::string& package, const Progress& progress, std::string* error,
                     const std::function<std::set<std::string>()>& receiverHubs = {}, const ImageFor& imageFor = {});

// The application version a synced NekoVR receiver's radios ship with (the Valve VR Radio sync build,
// firmwares/radio/valve-vr-radio-sync.bin). Valve's bootloader keeps it through Doorman installs (they're signed at
// the version it holds), so it tells a synced receiver's radio from an Index HMD one whatever it runs now.
inline constexpr uint32_t kNekoSyncVersion = 1619830293;
// The version to sign a NekoVR radio's install at: a synced receiver's radio gets kNekoSyncVersion back (the bootloader
// takes the same or newer, and anything when it has no valid application); an Index HMD one's keeps what it holds.
inline uint32_t NekoSignVersion(bool sync, uint32_t held) { return sync ? std::max(held, kNekoSyncVersion) : held; }

}  // namespace lh::valve_radio
