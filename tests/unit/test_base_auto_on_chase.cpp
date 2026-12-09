// openhouse-basestations' turn-on at start and the stations it missed (apps/openhouse-basestations/auto_on_chase.hpp).
#include <gtest/gtest.h>

#include "auto_on_chase.hpp"

namespace {
using openhouse::basestations::AutoOnChase;
using openhouse::basestations::AutoOnTargets;
using openhouse::basestations::ChaseClock;
using openhouse::basestations::FoundStation;
using std::chrono::seconds;

const ChaseClock::time_point t0{};

TEST(BaseAutoOn, TargetsTheCheckedRoomStationsFoundOrNot) {
  const std::vector<std::pair<std::string, bool>> room = {{"LHB-A", true}, {"LHB-B", false}, {"LHB-C", true}};
  const std::vector<FoundStation> found = {{"id-a", "", 2}};
  EXPECT_EQ(AutoOnTargets(room, found, {}), (std::vector<std::string>{"LHB-A", "LHB-C"}));
  EXPECT_EQ(AutoOnTargets(room, found, {"LHB-C"}), (std::vector<std::string>{"LHB-A"}));
}

TEST(BaseAutoOn, WithoutARoomTurnsOnWhatIsHeardButTheUncheckedOnes) {
  // no room saved: no room serials to go by, so the "noAutoOn" list sent with the config decides
  const std::vector<FoundStation> found = {{"id-a", "", 2}, {"id-b", "LHB-B", 2}, {"id-x", "", 0}, {"id-c", "", 1}};
  EXPECT_EQ(AutoOnTargets({}, found, {"LHB-B"}), (std::vector<std::string>{"id-a", "id-c"}));
}

TEST(BaseAutoOn, ChaseScansAtOnceThenRestsAndGivesUpAfterAMinute) {
  AutoOnChase c;
  c.Begin({"LHB-A", "LHB-B"});
  c.Sent("LHB-A", true);
  ASSERT_TRUE(c.StartChase(t0));
  EXPECT_TRUE(c.ScanDue(t0));
  c.Scanned(t0 + seconds(5));  // a 5 s scan
  EXPECT_FALSE(c.ScanDue(t0 + seconds(9)));
  EXPECT_TRUE(c.ScanDue(t0 + seconds(10)));
  EXPECT_FALSE(c.Expired(t0 + seconds(59)));
  EXPECT_TRUE(c.Expired(t0 + seconds(60)));
}

TEST(BaseAutoOn, NoChaseWhenEverythingTurnedOn) {
  AutoOnChase c;
  c.Begin({"LHB-A"});
  c.Sent("LHB-A", true);
  EXPECT_FALSE(c.StartChase(t0));
  EXPECT_FALSE(c.ScanDue(t0));
}

TEST(BaseAutoOn, SendsToTheOnesHeardAndEndsWhenAllAreOn) {
  AutoOnChase c;
  c.Begin({"LHB-A", "LHB-B"});
  c.StartChase(t0);
  EXPECT_EQ(c.ToSend({"LHB-B", "LHB-Z"}), (std::vector<std::string>{"LHB-B"}));
  c.Sent("LHB-B", false);  // failed: still looked for
  EXPECT_TRUE(c.Pending().count("LHB-B"));
  c.Sent("LHB-B", true);
  c.Sent("LHB-A", true);
  EXPECT_TRUE(c.Done());
  EXPECT_FALSE(c.Active());
}

TEST(BaseAutoOn, CommandsQueuedWhileScanningCancelBeforeAnythingIsSent) {
  AutoOnChase c;
  c.Begin({"LHB-A", "LHB-B", "LHB-C"});
  c.PowerRequested("LHB-A", "standby");
  c.PowerRequested("LHB-B", "on");      // turning on by hand doesn't cancel it
  c.Config(true, true, {"LHB-C"});      // unchecked
  EXPECT_EQ(c.ToSend({"LHB-A", "LHB-B", "LHB-C"}), (std::vector<std::string>{"LHB-B"}));
  c.PowerRequested("LHB-B", "off");
  EXPECT_TRUE(c.ToSend({"LHB-A", "LHB-B", "LHB-C"}).empty());
}

TEST(BaseAutoOn, ManagementOrPowerOffOrExitStopsEverything) {
  for (int how = 0; how < 3; ++how) {
    AutoOnChase c;
    c.Begin({"LHB-A", "LHB-B"});
    c.StartChase(t0);
    if (how == 0) c.Config(false, true, {});
    else if (how == 1) c.Config(true, false, {});
    else c.CancelAll();  // exit
    EXPECT_FALSE(c.Active());
    EXPECT_TRUE(c.ToSend({"LHB-A", "LHB-B"}).empty());
  }
}

TEST(BaseAutoOn, TurnedOnByHandLeavesTheChase) {
  AutoOnChase c;
  c.Begin({"LHB-A", "LHB-B"});
  c.StartChase(t0);
  c.Sent("LHB-A", true);  // the overlay's On, done
  EXPECT_EQ(c.Pending(), (std::set<std::string>{"LHB-B"}));
  EXPECT_TRUE(c.Active());
}

}  // namespace
