// Valve's radios (the Index HMD's, a NekoVR receiver's) through Valve's serial-DFU bootloader: the installer's
// Doorman install and restore, and the updater's move of an older Doorman radio onto the bank build.
#include "common/valve_radio.hpp"

#include "common/i18n.hpp"
#include "common/nordic_dfu.hpp"

#include <hidapi/hidapi.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

namespace lh::valve_radio {
namespace {

constexpr uint16_t kValve = 0x28de, kWatchmanV2 = 0x2102;
constexpr uint32_t kIndexAppBase = 0x26000, kIndexHw = 0x2102;   // S140 6.1.1 layout; Valve's radio hardware id

void Sleep(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

std::string Narrow(const wchar_t* w) {
  std::string s;
  if (w) for (; *w; ++w) s += *w < 0x80 ? char(*w) : '?';
  return s;
}

std::string Upper(std::string s) {
  for (auto& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

std::string g_dfuWhy;  // why TriggerIndexRadioDfu got nowhere, for FlashIndexRadio's error
}  // namespace

std::string Chip(const std::string& serial) { return Upper(serial.substr(0, serial.find('-'))); }

std::string IndexRadioPackage(const std::string& steamvrRoot) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path dir = fs::path(std::u8string(steamvrRoot.begin(), steamvrRoot.end())) / "drivers" / "indexhmd" / "resources" / "firmware" / "radio";
  fs::path best;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    const std::string name = e.path().filename().string();
    // gd_<unix time>_dfu.zip: the newest has the highest time
    if (name.rfind("gd_", 0) == 0 && name.size() > 4 && name.substr(name.size() - 4) == ".zip" &&
        (best.empty() || name > best.filename().string()))
      best = e.path();
  }
  const auto u8 = best.u8string();
  return std::string(u8.begin(), u8.end());
}

bool TriggerIndexRadioDfu(const std::string& serial) {
  // Valve's "reboot into ISP" feature report; it can live on any of the radio's interfaces. Windows takes a
  // feature report only at the length the interface declares for it, which isn't the same on every radio:
  // sent at 64 bytes and at 65.
  uint8_t report[65]{0xFF, 0x90, 0x04, 'z', 'o', 't', '!'};
  bool sent = false;
  int found = 0, opened = 0;
  std::string refused;
  hid_device_info* list = hid_enumerate(kValve, kWatchmanV2);
  for (hid_device_info* d = list; d && !sent; d = d->next) {
    if (Upper(Narrow(d->serial_number)) != Upper(serial)) continue;
    ++found;
    hid_device* h = hid_open_path(d->path);
    if (!h) continue;
    ++opened;
    for (size_t size : {size_t(64), size_t(65)}) {
      if (hid_send_feature_report(h, report, size) >= 0) { sent = true; break; }   // it resets: an error proves nothing
      if (const wchar_t* e = hid_error(h)) refused = Narrow(e);
    }
    hid_close(h);
  }
  hid_free_enumeration(list);
  g_dfuWhy = sent ? "" : found == 0 ? "not found" : opened == 0 ? "in use" : "refused" + (refused.empty() ? "" : ": " + refused);
  // The radio resets into its bootloader as it takes the command, often before the request completes: Windows then
  // fails it ("a device attached to the system is not functioning", 0x1F). Reached is enough; whether it worked
  // is whether the bootloader shows up (FlashIndexRadio waits for it).
  return sent || opened > 0;
}

bool FlashIndexRadio(const std::string& radio, const EnterDfu& enterDfu, bool restore, const std::string& imagePath,
                     const std::string& package, const Progress& progress, std::string* error,
                     const std::function<std::set<std::string>()>& receiverHubs, const ImageFor& imageFor) {
  namespace dfu = lh::dfu;
  // The reference init packet and the stock application: the package's application entry (manifest.json).
  std::vector<uint8_t> manifest, dat;
  std::string datName = "temp_app_stamped.dat", binName = "temp_app_stamped.bin";
  if (dfu::ReadZipEntry(package, "manifest.json", &manifest)) {
    try {
      const auto j = nlohmann::json::parse(manifest.begin(), manifest.end());
      datName = j.at("manifest").at("application").at("dat_file").get<std::string>();
      binName = j.at("manifest").at("application").at("bin_file").get<std::string>();
    } catch (...) {}
  }
  // The application image, linked for 0x26000: ours (none there: nothing is touched), or for a restore the stock one.
  // With imageFor it's picked once the bootloader says what it holds (read below), from a file or ("") the package.
  dfu::Image image;
  image.base = kIndexAppBase;
  const auto load = [&](bool stock, const std::string& path) {
    image.data.clear();
    if (stock) {
      if (!dfu::ReadZipEntry(package, binName, &image.data)) { *error = TR("SteamVR's Index radio package wasn't found"); return false; }
    } else {
      std::ifstream in(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
      image.data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
      if (image.data.size() < 1024) { *error = TR("firmware not found in the firmwares folder"); return false; }
    }
    image.data.resize((image.data.size() + 3) & ~size_t(3), 0xFF);
    return true;
  };
  if (!imageFor && !load(restore, imagePath)) return false;
  if (package.empty() || !dfu::ReadZipEntry(package, datName, &dat)) { *error = TR("SteamVR's Index radio package wasn't found"); return false; }

  std::string serial = radio;   // enterDfu may name the bootloader
  const auto before = dfu::FindValveBootloaders();
  // Any new bootloader, but never one on a NekoVR receiver's hub (the 3-radio set the Index page leaves out): a headset
  // image there would erase NekoVR's firmware for good. Taken once enterDfu named none.
  std::set<std::string> receivers;
  const auto match = [&](const dfu::ValvePort& p) {
    if (!serial.empty()) return Chip(p.serial) == Chip(serial);
    std::string hub;
    if (lh::dfu::NekoVrHubPort(0x28DE, 0x2104, p.serial, &hub) && receivers.count(hub)) return false;
    return std::none_of(before.begin(), before.end(), [&](const dfu::ValvePort& b) { return b.port == p.port; });
  };
  std::string port;
  for (const auto& p : before)
    if (!serial.empty() && match(p)) port = p.port;   // already in its bootloader
  // %s in the errors below: TriggerIndexRadioDfu's English diagnostic, " (in use)", or nothing.
  const auto detail = [] { return g_dfuWhy.empty() ? std::string() : " (" + g_dfuWhy + ")"; };
  if (port.empty()) {
    progress(0, "Restarting the radio into its bootloader");
    g_dfuWhy.clear();
    std::string why;
    if (!enterDfu(serial, &why)) {
      *error = !why.empty() ? why : lh::i18n::Fmt(TR("couldn't reach the radio%s, close SteamVR and try again"), detail().c_str());
      return false;
    }
    if (serial.empty() && receiverHubs) receivers = receiverHubs();
    for (int i = 0; i < 60 && port.empty(); ++i) {
      Sleep(250);
      for (const auto& p : dfu::FindValveBootloaders())
        if (match(p)) port = p.port;
    }
    if (port.empty()) {
      *error = lh::i18n::Fmt(TR("the radio didn't come up in its bootloader%s, unplug it (or power cycle the headset), plug it back in and try again"),
                             detail().c_str());
      return false;
    }
    Sleep(500);   // let the port settle
  }
  // Only an Index radio: its bootloader's application starts at 0x26000 and the reference is Valve's radio.
  // A "no answer" failure while still enumerated: its USB wedged (NekoVR's hub), it didn't go away. Others keep their text.
  const auto wedged = [&] {
    const auto ports = dfu::FindValveBootloaders();
    const bool noAnswer = *error == "the dongle went away" || *error == "the bootloader didn't answer" ||
                          *error == "the bootloader on " + port + " didn't answer";
    if (noAnswer && std::any_of(ports.begin(), ports.end(), [&](const dfu::ValvePort& p) { return p.port == port; }))
      *error = TR("the radio stopped answering: unplug it (or power cycle the headset), plug it back in, then try again");
  };
  uint32_t version = 0, appBase = 0, hw = 0;
  if (!dfu::ValveBootloaderInfo(port, &version, &appBase, error)) { wedged(); dfu::ValveBootloaderExit(port); return false; }
  if (imageFor) {   // nothing written yet: a missing file leaves the radio's application as it was
    const std::string path = imageFor(version);
    if (path == "-") *error = TR("firmware not found in the firmwares folder");   // nothing to write: never opened as a file
    if (path == "-" || !load(path.empty(), path)) { dfu::ValveBootloaderExit(port); return false; }
  }
  std::vector<uint8_t> packet;
  if (!dfu::ValveInitPacket(dat, version, image.data, &packet, &hw, error)) { dfu::ValveBootloaderExit(port); return false; }
  if (appBase != kIndexAppBase || hw != kIndexHw) {
    dfu::ValveBootloaderExit(port);
    *error = lh::i18n::Fmt(TR("this isn't an Index radio (application at 0x%X, hardware 0x%X), nothing was written"), unsigned(appBase), unsigned(hw));
    return false;
  }
  // The version it holds: the bootloader takes the same or newer.
  progress(0, "Flashing");
  if (!dfu::Flash(port, image, [&](float f) { progress(f, "Flashing"); }, error, &packet)) {
    wedged();
    return false;
  }
  return true;
}

}  // namespace lh::valve_radio
