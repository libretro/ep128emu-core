#ifndef EP128EMU_TAPE_RELAY_SOUND_HPP
#define EP128EMU_TAPE_RELAY_SOUND_HPP
#include <stdint.h>
#include "tape_relay_click_sample.hpp"

namespace Ep128Emu {
// Host PCM only: bounded overlap and no work while idle.
class TapeRelaySound {
  static const uint32_t end_ = 1680U << 16;
  uint32_t phase_[4], increment_, count_;
  unsigned activeMask_;
  bool enabled_;
public:
  TapeRelaySound():increment_(3145),count_(0),enabled_(false){clear();}
  void clear(){activeMask_=0;for(unsigned i=0;i<4;++i)phase_[i]=end_;}
  void setEnabled(bool value){if(value!=enabled_)clear();enabled_=value;}
  void setClock(uint32_t hz){
    if(!hz)return;
    const uint32_t next=uint32_t((uint64_t(24000U)<<16)/hz);
    if(next!=increment_){increment_=next?next:1;clear();}
  }
  void pulse(){
    if(!enabled_)return;
    unsigned oldest=0;
    for(unsigned i=1;i<4;++i)if(phase_[i]>phase_[oldest])oldest=i;
    phase_[oldest]=0;activeMask_|=1U<<oldest;++count_;
  }
  bool active()const{return activeMask_!=0;}
  uint32_t count()const{return count_;}
  uint32_t mix(uint32_t raw){
    if(!activeMask_)return raw;
    uint32_t sum=0;
    for(unsigned i=0;i<4;++i){
      if(!(activeMask_&(1U<<i)))continue;
      unsigned n=phase_[i]>>16;uint32_t f=phase_[i]&65535U;
      uint32_t a=tapeRelayClickSample[n];
      uint32_t b=n+1<1680?tapeRelayClickSample[n+1]:0;
      sum+=(a*(65536U-f)+b*f)>>16;
      phase_[i]+=increment_;
      if(phase_[i]>=end_){phase_[i]=end_;activeMask_&=~(1U<<i);}
    }
    uint32_t l=(raw&65535U)+sum,r=(raw>>16)+sum;
    if(l>65535U)l=65535U;if(r>65535U)r=65535U;
    return l|(r<<16);
  }
};
}
#endif
