#ifndef EP128EMU_CBM1541_DEBUG_GATE_HPP
#define EP128EMU_CBM1541_DEBUG_GATE_HPP
#include <condition_variable>
#include <mutex>
#include <cstdint>

namespace Ep128 {
  // A real 1541 opcode/watchpoint callback suspends the entire VM at the
  // same IEC cycle. Only the GUI owner may release or change the selection.
  class Cbm1541DebugGate {
   public:
    struct Event {
      unsigned unit;
      int type;
      uint16_t address;
      uint8_t value;
      uint64_t serial;
    };
   private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    unsigned unit_=0;
    bool stopped_=false;
    Event event_={0,0,0,0,0};
   public:
    void arm(unsigned unit) {
      std::unique_lock<std::mutex> l(mutex_);
      unit_=unit; stopped_=false; cv_.notify_all();
    }
    void release() {
      std::unique_lock<std::mutex> l(mutex_);
      stopped_=false;cv_.notify_all();
    }
    void disarm() { arm(0); }
    bool stopped() const {
      std::lock_guard<std::mutex> l(mutex_);return stopped_;
    }
    bool event(Event& out) const {
      std::lock_guard<std::mutex> l(mutex_);
      if(!stopped_)return false;out=event_;return true;
    }
    static void callback(void* owner,int context,int type,uint16_t address,uint8_t value) {
      auto& g=*static_cast<Cbm1541DebugGate*>(owner);
      const unsigned unit=context>=1 && context<=4?unsigned(context+7):0;
      std::unique_lock<std::mutex> l(g.mutex_);
      if(!unit || g.unit_!=unit)return;
      g.event_={unit,type,address,value,g.event_.serial+1};
      g.stopped_=true;
      g.cv_.wait(l,[&]{return !g.stopped_ || g.unit_!=unit;});
    }
  };
}
#endif
