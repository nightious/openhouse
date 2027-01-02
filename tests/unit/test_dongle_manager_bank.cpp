// Standalone Linux gtest with the manager's dongle.cpp. Fake HID calls hold the worker in
// OpenControl until the test has queued its updates, then disconnect on the first write.
// From the repo root, with lh_i18n built (combine these lines):
// c++ -std=c++20 -ffunction-sections -Wl,--gc-sections -Iinclude -Isrc -Isrc/transport/usb -Ithird_party/hidapi
// tests/unit/test_dongle_manager_bank.cpp apps/doorman-dongle-manager/dongle.cpp src/transport/usb/device_config.cpp
// -L<build-dir> -llh_i18n -lz -lgtest_main -lgtest -pthread -o test_dongle_manager_bank
#include <gtest/gtest.h>
#include <hidapi/hidapi.h>
#include <latch>

#include "../../apps/doorman-dongle-manager/dongle.hpp"

struct hid_device_ {
  std::latch open{1}, closed{1};
  bool failOpen = false;
};
static hid_device* radio;

extern "C" {
hid_device* HID_API_CALL hid_open_path(const char*) {
  radio->open.wait();
  return radio->failOpen ? nullptr : radio;
}
int HID_API_CALL hid_set_nonblocking(hid_device*, int) { return 0; }
int HID_API_CALL hid_write(hid_device*, const unsigned char*, size_t) { return -1; }
int HID_API_CALL hid_read_timeout(hid_device*, unsigned char*, size_t, int) { return -1; }
int HID_API_CALL hid_read(hid_device*, unsigned char*, size_t) { return -1; }
void HID_API_CALL hid_close(hid_device* d) { d->closed.count_down(); }
}

namespace {
using openhouse::dongle::Dongle;

TEST(DongleManagerBankTest, DisconnectFailsActiveQueuedAndLateUpdatesOnceEach) {
  hid_device device;
  radio = &device;
  int active = 0, queued = 0, late = 0;
  {
    Dongle dongle({"fake"}, "second");
    auto failed = [&](int& count) {
      return [&](bool ok, const std::string& message) {
        EXPECT_FALSE(ok);
        EXPECT_FALSE(message.empty());
        EXPECT_EQ(dongle.Snapshot().serial, "second");  // callbacks may take the dongle lock
        ++count;
      };
    };
    auto progress = [](float) { ADD_FAILURE() << "No write succeeded"; };
    dongle.BankUpdate({1}, progress, failed(active));
    dongle.BankUpdate({2}, progress, failed(queued));
    device.open.count_down();
    device.closed.wait();
    ASSERT_FALSE(dongle.Alive());
    // A receiver chain still has this radio when the preceding radio completes.
    dongle.BankUpdate({3}, progress, failed(late));
    EXPECT_EQ(late, 1);
  }
  EXPECT_EQ(active, 1);
  EXPECT_EQ(queued, 1);
  EXPECT_EQ(late, 1);
}

TEST(DongleManagerBankTest, FailedOpenCompletesPendingUpdate) {
  hid_device device;
  device.failOpen = true;
  radio = &device;
  int calls = 0;
  {
    Dongle dongle({"fake"}, "second");
    dongle.BankUpdate({1}, {}, [&](bool ok, const std::string&) {
      EXPECT_FALSE(ok);
      ++calls;
    });
    device.open.count_down();
  }
  EXPECT_EQ(calls, 1);
}

TEST(DongleManagerBankTest, StopRejectsNewWorkAndCancelsQueuedWork) {
  hid_device device;
  radio = &device;
  int queued = 0, late = 0;
  {
    Dongle dongle({"fake"}, "second");
    dongle.BankUpdate({1}, {}, [&](bool ok, const std::string&) { EXPECT_FALSE(ok); ++queued; });
    dongle.RequestStop();
    dongle.BankUpdate({2}, {}, [&](bool ok, const std::string&) { EXPECT_FALSE(ok); ++late; });
    EXPECT_EQ(late, 1);
    device.open.count_down();
  }
  EXPECT_EQ(queued, 1);
  EXPECT_EQ(late, 1);
}
}  // namespace
