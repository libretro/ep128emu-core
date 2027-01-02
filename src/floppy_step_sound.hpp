#ifndef EP128EMU_FLOPPY_STEP_SOUND_HPP
#define EP128EMU_FLOPPY_STEP_SOUND_HPP
#include <stdint.h>
#include "floppy_sound_samples.hpp"

namespace Ep128Emu {
// Cosmetic PCM only. No FDC timing or guest state depends on playback.
class FloppyStepSound {
  static const uint32_t end_ = 240U << 16;
  static const uint32_t loopEnd_ = 4800U << 16;
  uint32_t phase_[5], increment_, motorPhase_, motorGain_, attack_, release_, motorHold_, motorHoldLimit_;
  bool variant_[5], longSeek_[5], nextVariant_, enabled_, motorActive_;
  static uint32_t value(const uint16_t* wave,unsigned size,uint32_t phase,bool loop){
    unsigned n=phase>>16;
    const uint32_t f=phase&65535U,a=wave[n],b=n+1<size?wave[n+1]:(loop?wave[0]:0);
    return (a*(65536U-f)+b*f)>>16;
  }
public:
  FloppyStepSound():increment_(3145),attack_(13),release_(2),motorHoldLimit_(900000),enabled_(false){clear();}
  void clear(){
    for(unsigned i=0;i<5;++i){phase_[i]=end_;variant_[i]=longSeek_[i]=false;}
    nextVariant_=false;motorPhase_=motorGain_=motorHold_=0;motorActive_=false;
  }
  void setEnabled(bool value){if(value!=enabled_)clear();enabled_=value;}
  void setClock(uint32_t hz){
    if(!hz)return;
    const uint32_t next=uint32_t((uint64_t(24000)<<16)/hz);
    if(next!=increment_){increment_=next;clear();}
    attack_=uint32_t(6553600U/hz);if(!attack_)attack_=1;
    release_=uint32_t(1092267U/hz);if(!release_)release_=1;
    // Nominal nine 200ms revolutions after last busy command, PCM only.
    motorHoldLimit_=uint32_t(uint64_t(hz)*18/10);
  }
  void setMotorActive(bool active){
    active=enabled_&&active;
    if(motorActive_&&!active)motorHold_=motorHoldLimit_;
    else if(active&&!motorActive_)motorHold_=0;
    motorActive_=active;
  }
  void pulse(bool longSeek=false){
    if(!enabled_)return;
    unsigned oldest=0;
    for(unsigned i=1;i<5;++i)if(phase_[i]>phase_[oldest])oldest=i;
    phase_[oldest]=0;variant_[oldest]=nextVariant_;longSeek_[oldest]=longSeek;nextVariant_=!nextVariant_;
  }
  bool active()const{
    if(!enabled_)return false;
    if(motorActive_||motorHold_||motorGain_)return true;
    for(unsigned i=0;i<5;++i)if(phase_[i]<end_)return true;
    return false;
  }
  uint32_t mix(uint32_t raw){
    if(!active())return raw;
    uint32_t sum=0;
    for(unsigned i=0;i<5;++i){
      if(phase_[i]>=end_)continue;
      const uint16_t* wave=longSeek_[i]?(variant_[i]?floppySeekB:floppySeekA):(variant_[i]?floppyClickB:floppyClickA);
      sum+=value(wave,240,phase_[i],false);
      phase_[i]+=increment_;
      if(phase_[i]>=end_)phase_[i]=end_;
    }
    if(motorActive_||motorHold_){
      if(!motorActive_)--motorHold_;
      motorGain_+=attack_;if(motorGain_>65536U)motorGain_=65536U;
    }else if(motorGain_>release_)motorGain_-=release_;else motorGain_=0;
    if(motorGain_){
      sum+=(value(floppyMotorLoop,4800,motorPhase_,true)*motorGain_)>>16;
      motorPhase_+=increment_;if(motorPhase_>=loopEnd_)motorPhase_-=loopEnd_;
    }
    uint32_t l=(raw&65535U)+sum,r=(raw>>16)+sum;
    if(l>65535U)l=65535U;if(r>65535U)r=65535U;
    return l|(r<<16);
  }
};
}
#endif
