
// ep128emu -- portable Enterprise 128 emulator
// Copyright (C) 2026 zoltanvb
// https://github.com/libretro/ep128emu-core/
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA


#ifndef EP128EMU_TVC256_CARD_HPP
#define EP128EMU_TVC256_CARD_HPP
#include "ep128emu.hpp"
#include "fileio.hpp"
#include "tvc256_registers.hpp"
#include "tvc256_functions.hpp"
#include "tvc256_hostio.hpp"
#include <cstddef>
#include <memory>
#ifdef ENABLE_RESID
#include "resid/sid.hpp"
#endif
namespace TVC64 {
class Memory;
class TVC256Card {
  Memory* hostMem;
  uint8_t namedPortValues[256], io_port_values[16];
  bool anyGfxEnabled, functionResultDelay, scrollBorderX, scrollBorderY;
  uint8_t lastFunctionResult, lastMultiFunctionResult;
  size_t curLine, curLineOrig, scrollX, scrollY;
  uint8_t overlayBuffer[16], overlayBufferPrev[16];
  uint16_t backgr_active_pixels, sprite_active_pixels[16];
  uint8_t buf_[48*17], iomemRAM[2048];
  TVC256FunctionState fnState;
  TVC256HostIO hostIO;
  bool parameterRange(uint32_t&,size_t&) const;
  uint8_t runFunction(uint8_t,uint32_t,size_t,size_t&);
  int mouseX, mouseY; uint8_t mouseButtons, mouseWheel;
  float mouse_speed;
#ifdef ENABLE_RESID
  int32_t sidOut=0,sidVolL=1040,sidVolR=1040;
  uint32_t sidPhase=0;
  uint8_t sidModel=0;bool sidActive=false;
  std::unique_ptr<Ep128::SID> sid;
#endif
  void updateMouseSpeed(uint8_t); void updateAnyGfxEnabled();
  uint8_t i4ToTVCRGB(uint8_t,uint8_t);
  uint8_t i4ToTVCRGB_coll(uint8_t,uint8_t,uint16_t*,size_t);
  void updateSlotWithSprite(uint8_t*,uint8_t,size_t);
  void updateSlotWithGfx(size_t,uint8_t);
  uint8_t readNamedPort(bool); void writeNamedPort(bool,uint8_t);
  void executeFunction(uint8_t,bool); void executeMultiFunction(uint8_t);
public:
  explicit TVC256Card(Memory&);
  void reset(bool cold);
  void bindVM(Ep128Emu::VirtualMachine* vm){hostIO.bind(vm);}
  bool hasHostIO()const{return hostIO.active();}
  uint64_t hostEpoch()const{return hostIO.epoch();}
  void closeHostIO(){hostIO.close();}
#ifdef ENABLE_RESID
  void configureSID(int model,double left,double right);
  void clockSID(size_t crtcFrequency);
  uint32_t mixSID(uint32_t mono) const;
#endif
  uint8_t reg(uint8_t n) const { return namedPortValues[n]; }
  uint8_t readPort(uint8_t p); uint8_t debugPort(uint8_t p) const;
  void writePort(uint8_t p,uint8_t v);
  void setBorder(uint8_t v) { namedPortValues[REG_SCREEN_BORDER_COLOR]=v&15; }
  void mouse(int8_t dx,int8_t dy,uint8_t buttons,uint8_t wheel);
  uint8_t readIOMEM(uint16_t a) const;
  void writeIOMEM(uint16_t a,uint8_t v);
  const uint8_t* combineLine(const uint8_t*,size_t*,uint8_t,uint8_t*);
  void save(Ep128Emu::File::Buffer&) const;
  void load(Ep128Emu::File::Buffer&);
};
}
#endif
