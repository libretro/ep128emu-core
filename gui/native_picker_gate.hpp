// One shared native chooser may be configured/shown/read by only one caller.
// The UI thread alone invokes native show(); worker waits for its result.
#ifndef EP128EMU_NATIVE_PICKER_GATE_HPP
#define EP128EMU_NATIVE_PICKER_GATE_HPP
#include <atomic>
namespace Ep128EmuNativePicker {
class Gate {
  std::atomic<bool> busy_;
  bool showing_; // UI thread only, while FLTK owns the GUI lock
public:
  Gate():busy_(false),showing_(false){}
  bool busy() const {return busy_.load(std::memory_order_acquire);}
  bool showing() const {return showing_;}
  class Lease {
    Gate& g_;bool owned_;
  public:
    explicit Lease(Gate& g):g_(g),owned_(false) {
      bool expected=false;
      owned_=g_.busy_.compare_exchange_strong(expected,true,std::memory_order_acq_rel);
    }
    ~Lease(){if(owned_)g_.busy_.store(false,std::memory_order_release);}
    bool owned() const{return owned_;}
    Lease(const Lease&)=delete;
    Lease& operator=(const Lease&)=delete;
  };
  class Show {
    Gate& g_;bool owned_;
  public:
    explicit Show(Gate& g):g_(g),owned_(g.busy()&&!g.showing_) {
      if(owned_)g_.showing_=true;
    }
    ~Show(){if(owned_)g_.showing_=false;}
    bool owned() const{return owned_;}
    Show(const Show&)=delete;
    Show& operator=(const Show&)=delete;
  };
};
}
#endif
