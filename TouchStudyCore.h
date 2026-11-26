#pragma once
// RainbowOS Touch Study, portable measurement model. No UI, Wi-Fi or Arduino dependency.
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <string.h>

namespace TouchStudy {
static constexpr uint16_t TRIALS = 50;
static constexpr uint16_t MAX_EXTRAS = 48;
static constexpr uint16_t CORRECT_RADIUS = 18; // <= 18px
static constexpr uint16_t NEAR_RADIUS = 45;    // 19..45px; >45 missed
static constexpr uint32_t MAGIC = 0x52545331;  // RTS1
static constexpr uint16_t VERSION = 1;
enum Category : uint8_t { CORRECT = 0, NEAR = 1, MISSED = 2 };

#pragma pack(push, 1)
struct Trial {
  uint16_t targetX, targetY, touchX, touchY;
  uint16_t distancePx;
  uint32_t sinceStartMs, reactionMs;
  uint8_t fingerId, category;
};
struct ExtraTouch {
  uint16_t x, y;
  uint32_t sinceStartMs;
  uint8_t fingerId, trialIndex, zone, reserved;
};
struct Session {
  uint32_t magic;
  uint16_t version, length;
  uint32_t sessionId, startEpoch;
  uint8_t touchMode, trialCount, extraCount, overflowCount;
  uint16_t correct, near, missed;
  Trial trials[TRIALS];
  ExtraTouch extras[MAX_EXTRAS];
  uint32_t checksum;
};
#pragma pack(pop)

inline uint32_t checksum(const Session& s) {
  // Fixed layout on both host and ESP32, with a trailing integrity field.
  const uint8_t* p = reinterpret_cast<const uint8_t*>(&s);
  uint32_t h = 2166136261u;
  for(size_t i=0; i<sizeof(Session)-sizeof(uint32_t); ++i) { h ^= p[i]; h *= 16777619u; }
  return h;
}
inline bool valid(const Session& s) {
  return s.magic == MAGIC && s.version == VERSION && s.length == sizeof(Session) &&
         s.trialCount == TRIALS && s.extraCount <= MAX_EXTRAS &&
         s.correct + s.near + s.missed == TRIALS && s.checksum == checksum(s);
}
inline uint16_t distance(uint16_t x, uint16_t y, uint16_t tx, uint16_t ty) {
  const int32_t dx=(int32_t)x-tx, dy=(int32_t)y-ty;
  return (uint16_t)(sqrtf((float)(dx*dx+dy*dy)) + 0.5f);
}
inline Category classify(uint16_t distancePx) {
  return distancePx <= CORRECT_RADIUS ? CORRECT :
         (distancePx <= NEAR_RADIUS ? NEAR : MISSED);
}

class Recorder {
public:
  void start(uint32_t sessionId, uint32_t epoch, uint8_t mode, uint32_t seed) {
    memset(&data_, 0, sizeof(data_));
    data_.magic=MAGIC; data_.version=VERSION; data_.length=sizeof(data_);
    data_.sessionId=sessionId; data_.startEpoch=epoch; data_.touchMode=mode;
    for(int i=0;i<TRIALS;i++) order_[i]=(uint8_t)i;
    // Randomised order over a balanced 5-column x 10-row spatial grid.
    uint32_t r=seed ? seed : 0x83CB12A9u;
    for(int i=TRIALS-1;i>0;--i) {
      r=1664525u*r+1013904223u;
      int j=(int)(r%(uint32_t)(i+1));
      const uint8_t v=order_[i]; order_[i]=order_[j]; order_[j]=v;
    }
  }
  const Session& data() const { return data_; }
  uint8_t count() const { return data_.trialCount; }
  bool finished() const { return data_.trialCount==TRIALS; }
  uint16_t targetX() const { const uint8_t v=order_[data_.trialCount<TRIALS?data_.trialCount:TRIALS-1]; return (uint16_t)(70+(v%5)*85); }
  uint16_t targetY() const { const uint8_t v=order_[data_.trialCount<TRIALS?data_.trialCount:TRIALS-1]; return (uint16_t)(168+(v/5)*21); }
  bool record(uint16_t x,uint16_t y,uint8_t finger,uint32_t sinceStartMs,uint32_t reactionMs) {
    if(finished()) return false;
    Trial& t=data_.trials[data_.trialCount];
    t.targetX=targetX(); t.targetY=targetY(); t.touchX=x; t.touchY=y;
    t.distancePx=distance(x,y,t.targetX,t.targetY);
    t.sinceStartMs=sinceStartMs; t.reactionMs=reactionMs;
    t.fingerId=finger; t.category=(uint8_t)classify(t.distancePx);
    if(t.category==CORRECT) ++data_.correct;
    else if(t.category==NEAR) ++data_.near;
    else ++data_.missed;
    ++data_.trialCount;
    return true;
  }
  // Logs other contacts, including multi-touch and non-target study touches.
  // On overflow, increment the saturated counter; do not pretend logging was complete.
  void extra(uint16_t x,uint16_t y,uint8_t finger,uint32_t t,uint8_t zone) {
    if(data_.extraCount>=MAX_EXTRAS) { if(data_.overflowCount<255) ++data_.overflowCount; return; }
    ExtraTouch& e=data_.extras[data_.extraCount++];
    e.x=x; e.y=y; e.sinceStartMs=t; e.fingerId=finger;
    e.trialIndex=data_.trialCount; e.zone=zone; e.reserved=0;
  }
  void seal() { data_.checksum=checksum(data_); }
private:
  Session data_{};
  uint8_t order_[TRIALS]{};
};
} // namespace TouchStudy
