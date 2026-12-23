#include "openvr/index_splay_estimation.hpp"
#include "runtime/index_input.hpp"
#include "openvr/finger_calibration.hpp"
#include "transport/usb/report_parser.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>
#include <random>

using namespace lh;
using namespace lh::openvr::index_splay_estimation;
using lh::runtime::ControllerInputDecoder;

static bool Near(float a, float b, float e=1e-5f) { return std::abs(a-b)<e; }

struct Sink : InputSinkBase {
  ControllerInputDecoder decoder;
  int reports = 0;
  void OnInput(const DeviceId&, const InputReport& r) override {
    decoder.Apply(r,++reports);
  }
};

static ControllerInput Decode(uint8_t index, uint8_t middle, uint8_t ring, uint8_t pinky,
                              uint8_t flags=0, uint8_t trigger=0, uint8_t force=0) {
  // Synthetic 0x0700 report in the exact layout Doorman's 'n' path forwards.
  Sink sink;
  auto device = std::make_shared<usb::DeviceState>();
  device->id = "test";
  usb::ButtonsReportParser parser(device,&sink);
  std::array<uint8_t,64> report{};
  report[0]=1; report[2]=7; report[12]=trigger;
  report[20]=0xa1; report[21]=flags;
  report[22]=middle; report[23]=ring; report[24]=pinky; report[25]=index;
  report[26]=force;
  assert(parser.Parse(0,report.data(),report.size()));
  assert(sink.reports==1);
  return sink.decoder.State();
}

static void DecodeAndFan() {
  const auto open = Decode(0,0,0,0);
  assert(open.fingerIndex==0 && open.fingerPinky==0);
  const auto full = Decode(255,255,255,255);
  Solver s;
  auto o=s.Update(open,0.01f);
  assert(o.splay[0]<-0.15f && o.splay[3]>0.15f);
  assert(o.splay[1]<0 && o.splay[2]>0);
  for (int k=0;k<200;++k) o=s.Update(full,0.01f);
  for (int f=0;f<4;++f) assert(Near(o.curl[f],1) && Near(o.splay[f],0));
  const auto p=Decode(0,255,255,255);
  for (int k=0;k<200;++k) o=s.Update(p,0.01f);
  assert(Near(o.curl[0],0) && Near(o.splay[0],0)); // pointing
  const auto mixed=Decode(30,60,90,120,0x01|0x10,120,40);
  assert(Near(float(mixed.fingerIndex),30.f/255.f));
  assert(Near(float(mixed.fingerMiddle),60.f/255.f));
  assert(Near(float(mixed.fingerRing),90.f/255.f));
  assert(Near(float(mixed.fingerPinky),120.f/255.f));
  assert(mixed.triggerTouch && mixed.aTouch && !mixed.bTouch);
  assert(Near(float(mixed.trigger),120.f/255.f));
  assert(Near(float(mixed.gripForce),40.f/255.f));
  // Trigger touch narrows the fan even with identical finger proximities.
  Solver untouched,touched;
  const auto u=untouched.Update(open,0.01f), t=touched.Update(Decode(0,0,0,0,1),0.01f);
  assert(std::abs(t.splay[0])<std::abs(u.splay[0])*0.5f);
  assert((Solver{}.Update(open,0.01f,0.4f,0).splay==std::array<float,4>{}));
}

static void RatioThumbAndIndex() {
  const auto a=Decode(20,40,0,0,0x10), b=Decode(40,20,0,0,0x20);
  assert(FanRatio(a)>FanRatio(b));
  // Splay can change below the curl deadzones, without changing curl.
  const auto lowA=Decode(3,9,0,0), lowB=Decode(26,3,0,0);
  assert(Curls(lowA)==Curls(lowB));
  assert(Solver{}.Update(lowA,0.01f).splay != Solver{}.Update(lowB,0.01f).splay);

  assert(Solver{}.Update(a,0.01f).thumbTip==1);
  assert(Solver{}.Update(b,0.01f).thumbTip==0);
  assert(Solver{}.Update(Decode(0,0,0,0,0x30),0.01f).thumbTip==0.5f);
  assert(Solver{}.Update(Decode(0,0,0,0,0x50),0.01f).thumbWeight==0);
  assert(Solver{}.Update(Decode(20,0,0,0),0.01f).curl[0]==0);
  const auto partial=Solver{}.Update(Decode(120,0,0,0),0.01f);
  assert(partial.curl[0]>0 && partial.curl[0]<1);
  const auto pull=Solver{}.Update(Decode(0,0,0,0,1,100),0.01f);
  assert(pull.curl[0]>0 && pull.curl[0]<1);
}

static void LiveCaptureFanCue() {
  // Proximity samples from closer and wider hand poses in a recording.
  // Check estimates against each other, not against measured angles.
  const auto close=Decode(36,1,3,0), spread=Decode(7,1,3,3);
  auto c=OpenHandFanCue(close), o=OpenHandFanCue(spread);
  assert(c.weight>.95f && o.weight>.95f && c.ratio<.30f && o.ratio>.95f);
  Solver v1,v2;
  const auto near1=v1.Update(close,.01f,0.f,1.f,false), far1=v1.Update(spread,.01f,0.f,1.f,false);
  const auto near2=v2.Update(close,.01f,0.f), far2=v2.Update(spread,.01f,0.f);
  assert(near1.curl==near2.curl && far1.curl==far2.curl);
  const auto gap=[](const Sample& s){return s.splay[3]-s.splay[0];};
  assert(gap(far2)-gap(near2)>0.25f); // >14 degrees of additional estimated fan separation
  assert(gap(far2)-gap(near2)>3.f*(gap(far1)-gap(near1)));
  // Curl, trigger contact and grip disable the open-hand cue.
  for (const auto& in : {Decode(0,0,0,180),Decode(36,1,3,0,1),Decode(36,1,3,0,0,140),
                         Decode(36,1,3,0,0,0,160),Decode(180,180,180,180)}) {
    auto cue=OpenHandFanCue(in);
    assert(Near(cue.weight,0.f) && Near(cue.ratio,FanRatio(in)));
    auto a=Solver{}.Update(in,.01f,0.f,1.f,false), b=Solver{}.Update(in,.01f,0.f);
    assert(a.curl==b.curl && a.splay==b.splay);
  }
  // Check that the estimate moves smoothly and settles.
  Solver live;
  auto a=live.Update(close,.01f);
  auto b=live.Update(spread,.01f);
  assert(gap(b)>gap(a) && gap(b)<gap(far2));
  for(int i=0;i<200;++i) b=live.Update(spread,.01f);
  assert(Near(gap(b),gap(far2),.001f));
}

static void FilterAndBounds() {
  Axis x;
  assert(x.Sample(0,0.01f)==0);
  assert(x.Sample(1,0.01f,0.4f)<0.2f); // one-sample spike
  for (int k=0;k<200;++k) x.Sample(1,0.01f);
  assert(x.output==1);
  assert(x.Sample(0.25f,0.25f)==0.25f); // long gap reset
  assert(x.Sample(0.77f,0.01f,0)==0.77f); // bypass
  assert(x.Sample(0.75f,std::numeric_limits<float>::quiet_NaN())==0.75f);
  Solver left,right,legacy;
  left.Update(Decode(255,255,255,255),0.01f);
  legacy.Update(Decode(255,255,255,255),0.01f,0.4f,1.f,false);
  assert(right.Update(Decode(0,0,0,0),0.01f).curl[0]==0); // isolated state
  std::mt19937 rng(217u);
  std::uniform_real_distribution<double> input(-0.2,1.2);
  for(int n=0;n<10000;++n) {
    ControllerInput in;
    in.fingerIndex=input(rng); in.fingerMiddle=input(rng);
    in.fingerRing=input(rng); in.fingerPinky=input(rng);
    in.trigger=input(rng); in.gripForce=input(rng);
    if(n%31==0) in.fingerIndex=std::numeric_limits<double>::quiet_NaN();
    auto sample=left.Update(in,0.01f,0.4f,2.f);
    auto old=legacy.Update(in,0.01f,0.4f,2.f,false);
    assert(sample.curl==old.curl && sample.thumbTip==old.thumbTip && sample.thumbWeight==old.thumbWeight);
    for(int f=0;f<4;++f) {
      assert(std::isfinite(sample.curl[f]) && sample.curl[f]>=0 && sample.curl[f]<=1);
      assert(std::isfinite(sample.splay[f]) && std::abs(sample.splay[f])<=0.42f);
    }
  }
}

static void Calibration() {
  ControllerInputDecoder d;
  InputReport packet;
  packet.hasTrigger = true;
  d.Apply(packet, 0);
  assert(!d.FingerSequence());
  packet.hasExtended = true;
  packet.extended[0] = 0xa1;
  d.Apply(packet, 1);
  assert(!d.Apply(packet, 2) && d.FingerSequence() == 2);
  packet.hasExtended = false;
  d.Apply(packet, 3);
  assert(d.FingerSequence() == 2);

  openvr::FingerCalibration c;
  runtime::FingerReport r{};
  auto hold = [&](double value, int lifted = -1) {
    c.Begin(r.time + .1);
    r.proximity.fill(value);
    if (lifted >= 0) r.proximity[lifted] = .1;
    for (int i = 0; i < 5; ++i) {
      ++r.sequence;
      r.time = c.start + .3 + .125*i;
      assert(c.Receive(r) && c.Receive(r));
      assert(c.count == size_t(i+1));
    }
  };
  c.Begin(0);
  r.time = .4;
  assert(c.Receive(r) && !c.count);
  c.Tick(4);
  assert(c.measuring);
  c.Tick(8);
  assert(!c.measuring && c.step == 0);
  hold(.5);
  hold(0);
  hold(.15);
  assert(c.step == 2 && c.failedFinger == 0 && c.measuring);
  hold(.8);
  hold(.8);
  assert(c.step == 3);
  for (int i = 0; i < 4; ++i) {
    hold(.8, i);
    hold(.8);
  }
  assert(c.step == c.kVerified && !c.neighbours);
  assert(!c.Receive({}));
  c = {};
  for (double invalid : {NAN, INFINITY, -1.f, 2.f}) {
    c.Begin(r.time);
    ++r.sequence;
    r.time += .4;
    r.proximity[1] = invalid;
    assert(c.Receive(r) && c.measuring && !c.count && !c.haveRaw);
  }
  c.Begin(r.time);
  for (int i = 0; i < 6; ++i) {
    r.proximity[1] = i % 2;
    ++r.sequence;
    r.time += .2;
    assert(c.Receive(r));
  }
  assert(c.failedFinger == 1);
}

int main() {
  Calibration();
  DecodeAndFan(); std::cout<<"PASS: native 0x0700 parser -> Index decoder -> fan (synthetic Doorman-format reports)\n";
  RatioThumbAndIndex(); std::cout<<"PASS: ratio, continuous index, thumb distal targets and touch gating\n";
  LiveCaptureFanCue(); std::cout<<"PASS: capture-derived open-hand cue, preserved curl, fallback and smoothing\n";
  FilterAndBounds(); std::cout<<"PASS: Index Splay Estimation filter spike/settle/reset, independent state, 10,000 random samples\n";
}
