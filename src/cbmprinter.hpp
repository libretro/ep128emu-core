// CBM-MFT unit-4 IEC printer listener. Q32 emulated time.
// The VM owns the raw byte sink; this device never performs host I/O.
#pragma once
#include <cstdint>
#include <cstddef>
namespace Ep128 {
struct CbmPrinter {
 enum Phase {Idle,WaitLow,WaitReady,Ready,EOIPulse,BitLow,BitHigh};
 static const uint64_t us=uint64_t(1)<<32;
 Plus4::SerialBus& bus; Phase phase=Idle; bool enabled=false,atn=true,clk=true,selected=false,secondaryValid=false,held=false,eoi=false;
 unsigned bits=0,secondary=0;uint8_t value=0;uint64_t remaining=0;typedef bool (*Sink)(void*,uint16_t); Sink sink=0; void* sinkOwner=0;
 explicit CbmPrinter(Plus4::SerialBus& b):bus(b){}
 void configure(Sink target,void* owner,bool resetHeld){
  if(enabled){reset(true);enabled=false;}
  sink=target;sinkOwner=owner;enabled=bool(target);
  if(enabled)reset(resetHeld);
 }
 void data(bool high){bus.setDATA(4,high);}
 bool needsClock()const{return enabled&&!held&&remaining!=0;}
 void reset(bool asserted){if(!enabled)return;held=asserted;phase=Idle;selected=secondaryValid=eoi=false;bits=0;remaining=0;data(true);atn=bool(bus.getATN());clk=bool(bus.getCLK());if(!held&&!atn){data(false);phase=clk?WaitLow:WaitReady;}}
 void complete(){bool ack=true;remaining=0;if(!atn){if(value==0x3f||value==0x5f){ack=selected;selected=secondaryValid=false;}else if((value&0xe0)==0x20){selected=value==0x24;secondaryValid=false;ack=selected;}else if((value&0xe0)==0x40){selected=secondaryValid=false;ack=false;}else if(selected&&(value&0xf0)==0x60){secondary=value&15;secondaryValid=true;if(secondary==10||secondary==13){ack=sink(sinkOwner,uint16_t(0x1000U|secondary));secondaryValid=ack;}}else if(selected&&(value&0xf0)==0xe0){secondaryValid=false;}else ack=selected;}
  else if(selected&&secondaryValid){ack=sink(sinkOwner,uint16_t((secondary<<8)|value));}else ack=false;
  data(!ack);phase=WaitReady;bits=0;value=0;eoi=false;
 }
 void pins(){if(!enabled||held)return;bool a=bool(bus.getATN()),c=bool(bus.getCLK());bool rise=c&&!clk,fall=!c&&clk;
  if(a!=atn){atn=a;remaining=0;if(!a){bits=0;value=0;eoi=false;data(false);phase=c?WaitLow:WaitReady;}else if(!selected){data(true);phase=Idle;}else if(phase==Idle){data(false);phase=c?WaitLow:WaitReady;}else if(phase==Ready&&!eoi)remaining=200*us;clk=c;return;}
  if(phase==WaitLow&&!c){phase=WaitReady;}
  else if(phase==WaitReady&&rise){data(true);phase=Ready;eoi=false;remaining=atn&&selected?200*us:0;}
  else if(phase==Ready&&fall){remaining=0;phase=BitLow;bits=0;value=0;}
  else if(phase==BitLow&&rise){if(bus.getDATA())value|=uint8_t(1u<<bits);++bits;phase=BitHigh;}
  else if(phase==BitHigh&&fall){if(bits==8)complete();else phase=BitLow;}
  clk=c;
 }
 // Called on host edges immediately; while attached drives run, only observe
 // an actual resolved CLK edge or an armed EOI countdown. Idle is untimed.
 void tick(uint64_t delta){if(!enabled||held)return;if(phase!=Idle&&bool(bus.getCLK())!=clk)pins();if(!remaining)return;if(delta<remaining){remaining-=delta;return;}remaining=0;
  if(phase==Ready&&atn&&selected&&!eoi){data(false);phase=EOIPulse;eoi=true;remaining=60*us;}
  else if(phase==EOIPulse){data(true);phase=Ready;}
 }
};
}
