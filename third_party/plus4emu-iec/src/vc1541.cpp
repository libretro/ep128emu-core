
// plus4emu -- portable Commodore Plus/4 emulator
// Copyright (C) 2003-2017 Istvan Varga <istvanv@users.sourceforge.net>
// https://github.com/istvan-v/plus4emu/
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

#include "plus4emu.hpp"
#include "cpu.hpp"
#include "via6522.hpp"
#include "serial.hpp"
#include "p4floppy.hpp"
#include "d64image.hpp"
#include "vc1541.hpp"
#include <cstring>

static void defaultBreakPointCallback(void *userData,
                                      int debugContext_, int type,
                                      uint16_t addr, uint8_t value)
{
  (void) userData;
  (void) debugContext_;
  (void) type;
  (void) addr;
  (void) value;
}

namespace Plus4 {

  VC1541::M7501_::M7501_(VC1541& vc1541_)
    : M7501(),
      vc1541(vc1541_)
  {
    // initialize memory map
    setMemoryCallbackUserData((void *) &vc1541_);
    for (uint16_t i = 0x0000; i <= 0x7FFF; i++) {
      switch (i & 0x1C00) {
      case 0x0000:
      case 0x0400:
        if (i < 0x0800) {
          setMemoryReadCallback(i, &VC1541::readMemory_RAM_0000_07FF);
          setMemoryWriteCallback(i, &VC1541::writeMemory_RAM_0000_07FF);
        }
        else {
          setMemoryReadCallback(i, &VC1541::readMemory_RAM);
          setMemoryWriteCallback(i, &VC1541::writeMemory_RAM);
        }
        break;
      case 0x1800:
        setMemoryReadCallback(i, &VC1541::readMemory_VIA1);
        setMemoryWriteCallback(i, &VC1541::writeMemory_VIA1);
        break;
      case 0x1C00:
        setMemoryReadCallback(i, &VC1541::readMemory_VIA2);
        setMemoryWriteCallback(i, &VC1541::writeMemory_VIA2);
        break;
      default:
        setMemoryReadCallback(i, &VC1541::readMemory_Dummy);
        setMemoryWriteCallback(i, &VC1541::writeMemory_Dummy);
        break;
      }
    }
    for (uint32_t i = 0x8000; i <= 0xFFFF; i++) {
      setMemoryReadCallback(uint16_t(i), &VC1541::readMemory_Dummy);
      setMemoryWriteCallback(uint16_t(i), &VC1541::writeMemory_Dummy);
    }
  }

  VC1541::M7501_::~M7501_()
  {
  }

  void VC1541::M7501_::breakPointCallback(int type,
                                          uint16_t addr, uint8_t value)
  {
    vc1541.breakPointCallback(vc1541.breakPointCallbackUserData,
                              (vc1541.deviceNumber & 3) + 1, type, addr, value);
  }

  VC1541::VIA6522_::VIA6522_(VC1541& vc1541_)
    : VIA6522(),
      vc1541(vc1541_),
      interruptFlag(false)
  {
  }

  VC1541::VIA6522_::~VIA6522_()
  {
  }

  void VC1541::VIA6522_::irqStateChangeCallback(bool newState)
  {
    interruptFlag = newState;
    vc1541.cpu.interruptRequest(vc1541.via1.interruptFlag
                                | vc1541.via2.interruptFlag);
  }

  // --------------------------------------------------------------------------

  PLUS4EMU_REGPARM2 uint8_t VC1541::readMemory_RAM_0000_07FF(
      void *userData, uint16_t addr)
  {
    VC1541& vc1541 = *(reinterpret_cast<VC1541 *>(userData));
    vc1541.dataBusState = vc1541.memory_ram[addr];
    return vc1541.dataBusState;
  }

  PLUS4EMU_REGPARM2 uint8_t VC1541::readMemory_RAM(
      void *userData, uint16_t addr)
  {
    VC1541& vc1541 = *(reinterpret_cast<VC1541 *>(userData));
    vc1541.dataBusState = vc1541.memory_ram[addr & 0x07FF];
    return vc1541.dataBusState;
  }

  PLUS4EMU_REGPARM2 uint8_t VC1541::readMemory_Dummy(
      void *userData, uint16_t addr)
  {
    (void) addr;
    VC1541& vc1541 = *(reinterpret_cast<VC1541 *>(userData));
    return vc1541.dataBusState;
  }

  PLUS4EMU_REGPARM2 uint8_t VC1541::readMemory_VIA1(
      void *userData, uint16_t addr)
  {
    VC1541& vc1541 = *(reinterpret_cast<VC1541 *>(userData));
    if (vc1541.idleSeen) ++vc1541.idleOther;
    uint8_t serialBusInput = uint8_t((vc1541.serialBus.getDATA() & 0x01)
                                     | (vc1541.serialBus.getCLK() & 0x04)
                                     | (vc1541.serialBus.getATN() & 0x80));
    vc1541.via1.setPortB(serialBusInput ^ vc1541.via1PortBInput);
    vc1541.dataBusState = vc1541.via1.readRegister(addr & 0x000F);
    return vc1541.dataBusState;
  }

  PLUS4EMU_REGPARM2 uint8_t VC1541::readMemory_VIA2(
      void *userData, uint16_t addr)
  {
    VC1541& vc1541 = *(reinterpret_cast<VC1541 *>(userData));
    if (vc1541.idleSeen) { if ((addr&15)==0) ++vc1541.idleRead; else ++vc1541.idleOther; }
    vc1541.dataBusState = vc1541.via2.readRegister(addr & 0x000F);
    return vc1541.dataBusState;
  }

  PLUS4EMU_REGPARM2 uint8_t VC1541::readMemory_ROM_8000_BFFF(
      void *userData, uint16_t addr)
  {
    VC1541& vc1541 = *(reinterpret_cast<VC1541 *>(userData));
    vc1541.dataBusState = vc1541.memory_rom[addr | 0x4000];
    return vc1541.dataBusState;
  }

  PLUS4EMU_REGPARM2 uint8_t VC1541::readMemory_ROM_C000_FFFF(
      void *userData, uint16_t addr)
  {
    VC1541& vc1541 = *(reinterpret_cast<VC1541 *>(userData));
    vc1541.dataBusState = vc1541.memory_rom[addr];
    return vc1541.dataBusState;
  }

  PLUS4EMU_REGPARM3 void VC1541::writeMemory_RAM_0000_07FF(
      void *userData, uint16_t addr, uint8_t value)
  {
    VC1541& vc1541 = *(reinterpret_cast<VC1541 *>(userData));
    vc1541.dataBusState = value & 0xFF;
    vc1541.memory_ram[addr] = vc1541.dataBusState;
  }

  PLUS4EMU_REGPARM3 void VC1541::writeMemory_RAM(
      void *userData, uint16_t addr, uint8_t value)
  {
    VC1541& vc1541 = *(reinterpret_cast<VC1541 *>(userData));
    vc1541.dataBusState = value & 0xFF;
    vc1541.memory_ram[addr & 0x07FF] = vc1541.dataBusState;
  }

  PLUS4EMU_REGPARM3 void VC1541::writeMemory_Dummy(
      void *userData, uint16_t addr, uint8_t value)
  {
    (void) addr;
    VC1541& vc1541 = *(reinterpret_cast<VC1541 *>(userData));
    vc1541.dataBusState = value & 0xFF;
  }

  PLUS4EMU_REGPARM3 void VC1541::writeMemory_VIA1(
      void *userData, uint16_t addr, uint8_t value)
  {
    VC1541& vc1541 = *(reinterpret_cast<VC1541 *>(userData));
    if (vc1541.idleSeen) ++vc1541.idleOther;
    vc1541.dataBusState = value & 0xFF;
    addr = addr & 0x000F;
    vc1541.via1.writeRegister(addr, vc1541.dataBusState);
    vc1541.via1PortBOutputChangeFlag = true;
  }

  PLUS4EMU_REGPARM3 void VC1541::writeMemory_VIA2(
      void *userData, uint16_t addr, uint8_t value)
  {
    VC1541& vc1541 = *(reinterpret_cast<VC1541 *>(userData));
    if (vc1541.idleSeen) { if ((addr&15)==0) ++vc1541.idleWrite; else ++vc1541.idleOther; }
    vc1541.dataBusState = value & 0xFF;
    addr = addr & 0x000F;
    vc1541.via2.writeRegister(addr, vc1541.dataBusState);
  }

  // --------------------------------------------------------------------------

  bool VC1541::updateMotors()
  {
    if (writebackFailed) return false;
    int     prvTrackPosFrac = currentTrackFrac;
    // 16 * (65536 / 128) cycles / 1000000 Hz = ~8.2 ms seek time
    currentTrackFrac = currentTrackFrac + (steppingDirection * 128);
    currentTrackFrac = currentTrackFrac & (~(int(127)));
    if (((currentTrackFrac ^ prvTrackPosFrac) & 0xC000) == 0x4000) {
      if (steppingDirection > 0)
        currentTrackStepperMotorPhase = (currentTrackStepperMotorPhase + 1) & 3;
      else
        currentTrackStepperMotorPhase = (currentTrackStepperMotorPhase + 3) & 3;
    }
    uint8_t stepperMotorPhase = via2.getPortB() & 3;
    switch ((stepperMotorPhase - currentTrackStepperMotorPhase) & 3) {
    case 1:
      steppingDirection = 1;    // stepping in
      break;
    case 3:
      steppingDirection = -1;   // stepping out
      break;
    default:                    // not stepping
      if (!(currentTrackFrac & 0x4000))
        steppingDirection = (!(currentTrackFrac & 0x7FFF) ? 0 : -1);
      else
        steppingDirection = 1;
      break;
    }
    if (currentTrackFrac <= -65536 || currentTrackFrac >= 65536) {
      // done stepping one track
      if (!setCurrentTrack(currentTrack + (currentTrackFrac > 0 ? 1 : -1)))
        return false;
    }
    if (diskChangeCnt) {
      diskChangeCnt--;
      if (diskChangeCnt == 0) {
        // write protect sense input is inverted for 0.25 seconds after
        // disk change
        via2PortBInput = uint8_t(writeProtectFlag ? (via2PortBInput & 0xEF)
                                                    : (via2PortBInput | 0x10));
        via2.setPortB(via2PortBInput);
        spindleMotorSpeed = 0;
      }
      return false;
    }
    // update spindle motor speed
    // spin up/down time is 16 * (65536 / 4) cycles / 1000000 Hz = ~262 ms
    if (!(via2.getPortB() & 0x04)) {
      spindleMotorSpeed = spindleMotorSpeed - 4;
      spindleMotorSpeed = (spindleMotorSpeed >= 0 ? spindleMotorSpeed : 0);
    }
    else {
      spindleMotorSpeed = spindleMotorSpeed + 4;
      spindleMotorSpeed =
          (spindleMotorSpeed < 65536 ? spindleMotorSpeed : 65536);
    }
    // return true if data can be read/written by the head
    return (currentTrackFrac == 0 && spindleMotorSpeed == 65536 &&
            (currentTrack >= 1 && currentTrack <= nTracks));
  }

  bool VC1541::setCurrentTrack(int trackNum)
  {
    currentTrackFrac = 0;
    int     oldTrackNum = currentTrack;
    bool    retval = D64Image::setCurrentTrack(trackNum);
    if (currentTrack != oldTrackNum) {
      // Preserve rotational phase across speed zones. The base class
      // clamps trackNum; use the actual previous and current tracks.
      headPosition = (headPosition * trackSizeTable[currentTrack])
                     / trackSizeTable[oldTrackNum];
    }
    return retval;
  }

  void VC1541::updateHead()
  {
    bool    syncFlag = false;
    if (via2.getCB2()) {
      // read mode
      uint8_t readByte = 0x00;
      if (headLoadedFlag) {
        readByte = trackBuffer_GCR[headPosition];
        if (readByte == 0xFF)
          syncFlag = prvByteWasFF;
      }
      prvByteWasFF = (readByte == 0xFF);
      via2.setPortA(readByte);
    }
    else {
      // write mode
      via2.setPortA(0xFF);
      if (headLoadedFlag && !writeProtectFlag && !writebackFailed) {
        trackDirtyFlag = true;
        trackBuffer_GCR[headPosition] = via2.getPortA();
      }
      prvByteWasFF = false;
    }
    via2PortBInput = uint8_t(syncFlag ? (via2PortBInput & 0x7F)
                                        : (via2PortBInput | 0x80));
    via2.setPortB(via2PortBInput);
    // set byte ready flag
    if (via2.getCA2() && !syncFlag) {
      cpu.setOverflowFlag();
      via2.setCA1(false);
    }
    // update head position
    if (spindleMotorSpeed >= 32768) {
      headPosition = headPosition + 1;
      if (headPosition >= trackSizeTable[currentTrack])
        headPosition = 0;
    }
  }

  // --------------------------------------------------------------------------

  VC1541::VC1541(SerialBus& serialBus_, int driveNum_)
    : FloppyDrive(serialBus_, driveNum_),
      D64Image(),
      cpu(*this),
      via1(*this),
      via2(*this),
      memory_rom((uint8_t *) 0),
      serialBusDelay(715827882U),
      deviceNumber(uint8_t(driveNum_)),
      dataBusState(0x00),
      via1PortBInput(0xFF),
      via1PortBOutputChangeFlag(true),
      halfCycleFlag(false),
      headLoadedFlag(false),
      prvByteWasFF(false),
      via2PortBInput(0xEF),
      motorUpdateCnt(0),
      shiftRegisterBitCnt(0),
      shiftRegisterBitCntFrac(0),
      headPosition(0),
      currentTrackFrac(0),
      steppingDirection(0),
      currentTrackStepperMotorPhase(0),
      spindleMotorSpeed(0),
      diskChangeCnt(15625),
      breakPointCallback(&defaultBreakPointCallback),
      breakPointCallbackUserData((void *) 0),
      idleAllowed(false), idleEscaped(false), idleArmed(false), idleSeen(false),
      idlePending(0), idleCycles(0), idlePrevPC(0), idleRead(0), idleWrite(0), idleOther(0)
  {
    // clear RAM
    for (int i = 0; i < 2048; i++)
      memory_ram[i] = 0x00;
    // set device number
    via1PortBInput = uint8_t(0x9F | ((deviceNumber & 0x03) << 5));
    via1.setPortB(via1PortBInput);
    via1.setPortA(0xFE);
    via1.setCA1(!(serialBus.getATN()));
    via2.setPortB(0xEF);
    this->reset();
  }

  VC1541::~VC1541()
  {
  }

  void VC1541::setROMImage(int n, const uint8_t *romData_)
  {
    if (n == 2) {
      flushIdle(); idleAllowed=false;
      if (romData_ != (uint8_t *) 0 &&
          cpu.getMemoryReadCallback(0xC000) == &readMemory_Dummy) {
        for (uint32_t i = 0x8000U; i <= 0xBFFFU; i++)
          cpu.setMemoryReadCallback(uint16_t(i), &readMemory_ROM_8000_BFFF);
        for (uint32_t i = 0xC000U; i <= 0xFFFFU; i++)
          cpu.setMemoryReadCallback(uint16_t(i), &readMemory_ROM_C000_FFFF);
      }
      else if (romData_ == (uint8_t *) 0 &&
               cpu.getMemoryReadCallback(0xC000) != &readMemory_Dummy) {
        for (uint32_t i = 0x8000U; i <= 0xFFFFU; i++)
          cpu.setMemoryReadCallback(uint16_t(i), &readMemory_Dummy);
      }
      if (romData_ != (uint8_t *) 0)
        romData_ = romData_ - 0xC000;
      memory_rom = romData_;
    }
  }

  void VC1541::setDiskImageFile(std::FILE *imageFile_, bool isReadOnly)
  {
    flushIdle();
    // Refuse media replacement before changing the physical drive state.
    if (!flushTrack())
      throw Plus4Emu::Exception("D64 dirty track could not be written");
    headLoadedFlag = false;
    prvByteWasFF = false;
    spindleMotorSpeed = 0;
    diskChangeCnt = 15625;
    currentTrackStepperMotorPhase = 0;
    (void) setCurrentTrack(18);         // FIXME: should report errors ?
    via2PortBInput &= uint8_t(0xEF);
    via2.setPortB(via2PortBInput);
    // Already at track 18. The image loader uses a temporary track-42
    // sentinel to force a fresh read of track 18; this is not physical
    // head movement. Preserve the true rotational position across it.
    const int savedHeadPosition = headPosition;
    D64Image::setImageFile(imageFile_, isReadOnly);
    headPosition = savedHeadPosition;
    // invert write protect sense input for 0.25 seconds so that the DOS can
    // detect the disk change
    via2PortBInput = uint8_t(writeProtectFlag ? (via2PortBInput | 0x10)
                                                : (via2PortBInput & 0xEF));
    via2.setPortB(via2PortBInput);
  }

  bool VC1541::haveDisk() const
  {
    return (imageFile != (std::FILE *) 0);
  }

  PLUS4EMU_REGPARM1 void VC1541::updateSerialBus()
  {
    via1PortBOutputChangeFlag = false;
    uint8_t via1PortBOutput = via1.getPortB();
    uint8_t atnAck_ = via1PortBOutput ^ ~(uint8_t(serialBus.getATN()));
    atnAck_ = uint8_t((atnAck_ & 0x10) | (via1PortBOutput & 0x02));
    serialBus.setCLKAndDATA(deviceNumber,
                            !(via1PortBOutput & 0x08), !(atnAck_));
  }

  PLUS4EMU_INLINE void VC1541::updateDrive()
  {
    int8_t  currentTrackSpeed = int8_t(trackSpeedTable[currentTrack]);
    shiftRegisterBitCntFrac += currentTrackSpeed;
    motorUpdateCnt -= currentTrackSpeed;
    if (motorUpdateCnt < 0) {
      motorUpdateCnt += 64;
      headLoadedFlag = updateMotors();
    }
    if (PLUS4EMU_UNLIKELY(shiftRegisterBitCnt >= 7)) {
      shiftRegisterBitCnt = 0;
      // read/write next byte
      updateHead();
    }
    else if (PLUS4EMU_UNLIKELY(++shiftRegisterBitCnt == 1)) {
      // clear byte ready flag
      via2.setCA1(true);
    }
  }

  PLUS4EMU_REGPARM1 void VC1541::processCallback(void *userData)
  {
    VC1541& vc1541 = *(reinterpret_cast<VC1541 *>(userData));
    vc1541.timeRemaining += vc1541.serialBus.timesliceLength;
    if (PLUS4EMU_UNLIKELY(vc1541.timeRemaining < 0))
      return;
    do {
      vc1541.timeRemaining -= (int64_t(1) << 32);
      if (PLUS4EMU_UNLIKELY(vc1541.via1PortBOutputChangeFlag))
        vc1541.updateSerialBus();
      vc1541.via1.runOneCycle();
      vc1541.via2.runOneCycle();
      vc1541.cpu.runOneCycle_RDYHigh();
      vc1541.shiftRegisterBitCntFrac -= 4;
      if (PLUS4EMU_UNLIKELY(vc1541.shiftRegisterBitCntFrac < 0))
        vc1541.updateDrive();
    } while (PLUS4EMU_UNLIKELY(vc1541.timeRemaining >= 0));
  }

  PLUS4EMU_REGPARM1 void VC1541::processCallbackHighAccuracy(void *userData)
  {
    VC1541& vc1541 = *(reinterpret_cast<VC1541 *>(userData));
    vc1541.processElapsed(vc1541.serialBus.timesliceLength >> 1);
  }

  void VC1541::processElapsed(int64_t delta)
  {
    VC1541& vc1541=*this;
    vc1541.timeRemaining += delta;
    if (PLUS4EMU_UNLIKELY(vc1541.timeRemaining < 0))
      return;
    do {
      if (!vc1541.halfCycleFlag) {
        // delay serial port output by ~833.3 ns
        vc1541.halfCycleFlag = true;
        if (PLUS4EMU_UNLIKELY(vc1541.via1PortBOutputChangeFlag))
          vc1541.updateSerialBus();
      }
      if (vc1541.timeRemaining >= int64_t(vc1541.serialBusDelay)) {
        vc1541.via1.runOneCycle();
        vc1541.via2.runOneCycle();
        vc1541.cpu.runOneCycle_RDYHigh();
        vc1541.shiftRegisterBitCntFrac -= 4;
        if (PLUS4EMU_UNLIKELY(vc1541.shiftRegisterBitCntFrac < 0))
          vc1541.updateDrive();
        vc1541.halfCycleFlag = false;
        vc1541.timeRemaining -= (int64_t(1) << 32);
      }
      else
        break;
    } while (PLUS4EMU_UNLIKELY(vc1541.timeRemaining >= 0));
  }

  void VC1541::captureIdleState(IdleState& s) const
  {
    unsigned n=0;
    std::memset(s.invariant,0,sizeof(s.invariant));
    for (unsigned j=0;j<16;++j) s.invariant[n++]=via1.viaRegisters[j];
    s.invariant[n++]=via1.portADataDirection;
    s.invariant[n++]=via1.portARegister;
    s.invariant[n++]=via1.portAInput;
    s.invariant[n++]=via1.portALatch;
    s.invariant[n++]=via1.portAOutput;
    s.invariant[n++]=via1.portBDataDirection;
    s.invariant[n++]=via1.portBRegister;
    s.invariant[n++]=via1.portBInput;
    s.invariant[n++]=via1.portBLatch;
    s.invariant[n++]=via1.portBTimerOutputMask;
    s.invariant[n++]=via1.portBTimerOutput;
    s.invariant[n++]=via1.portBOutput;
    s.invariant[n++]=via1.timer1Latch;
    s.invariant[n++]=via1.timer1SingleShotMode;
    s.invariant[n++]=via1.timer1SingleShotModeDone;
    s.invariant[n++]=via1.timer2LatchL;
    s.invariant[n++]=via1.timer2PulseCountingMode;
    s.invariant[n++]=via1.timer2SingleShotModeDone;
    s.invariant[n++]=via1.ca1Input;
    s.invariant[n++]=via1.ca1Output;
    s.invariant[n++]=via1.ca1IsOutput;
    s.invariant[n++]=via1.ca1PositiveEdge;
    s.invariant[n++]=via1.ca2Input;
    s.invariant[n++]=via1.ca2Output;
    s.invariant[n++]=via1.ca2IsOutput;
    s.invariant[n++]=via1.cb1Input;
    s.invariant[n++]=via1.cb1Output;
    s.invariant[n++]=via1.cb1IsOutput;
    s.invariant[n++]=via1.cb1PositiveEdge;
    s.invariant[n++]=via1.cb2Input;
    s.invariant[n++]=via1.cb2Output;
    s.invariant[n++]=via1.cb2IsOutput;
    s.invariant[n++]=via1.irqState;
    s.invariant[n++]=via1.interruptFlag;
    for (unsigned j=0;j<16;++j) s.invariant[n++]=via2.viaRegisters[j];
    s.invariant[n++]=via2.portADataDirection;
    s.invariant[n++]=via2.portARegister;
    s.invariant[n++]=via2.portAInput;
    s.invariant[n++]=via2.portALatch;
    s.invariant[n++]=via2.portAOutput;
    s.invariant[n++]=via2.portBDataDirection;
    s.invariant[n++]=via2.portBRegister;
    s.invariant[n++]=via2.portBInput;
    s.invariant[n++]=via2.portBLatch;
    s.invariant[n++]=via2.portBTimerOutputMask;
    s.invariant[n++]=via2.portBTimerOutput;
    s.invariant[n++]=via2.portBOutput;
    s.invariant[n++]=via2.timer1Latch;
    s.invariant[n++]=via2.timer1SingleShotMode;
    s.invariant[n++]=via2.timer1SingleShotModeDone;
    s.invariant[n++]=via2.timer2LatchL;
    s.invariant[n++]=via2.timer2PulseCountingMode;
    s.invariant[n++]=via2.timer2SingleShotModeDone;
    s.invariant[n++]=via2.ca1Input;
    s.invariant[n++]=via2.ca1Output;
    s.invariant[n++]=via2.ca1IsOutput;
    s.invariant[n++]=via2.ca1PositiveEdge;
    s.invariant[n++]=via2.ca2Input;
    s.invariant[n++]=via2.ca2Output;
    s.invariant[n++]=via2.ca2IsOutput;
    s.invariant[n++]=via2.cb1Input;
    s.invariant[n++]=via2.cb1Output;
    s.invariant[n++]=via2.cb1IsOutput;
    s.invariant[n++]=via2.cb1PositiveEdge;
    s.invariant[n++]=via2.cb2Input;
    s.invariant[n++]=via2.cb2Output;
    s.invariant[n++]=via2.cb2IsOutput;
    s.invariant[n++]=via2.irqState;
    s.invariant[n++]=via2.interruptFlag;
    s.invariant[n++]=serialBusDelay;
    s.invariant[n++]=deviceNumber;
    s.invariant[n++]=dataBusState;
    s.invariant[n++]=via1PortBInput;
    s.invariant[n++]=via1PortBOutputChangeFlag;
    s.invariant[n++]=headLoadedFlag;
    s.invariant[n++]=prvByteWasFF;
    s.invariant[n++]=via2PortBInput;
    s.invariant[n++]=headPosition;
    s.invariant[n++]=currentTrackFrac;
    s.invariant[n++]=steppingDirection;
    s.invariant[n++]=currentTrackStepperMotorPhase;
    s.invariant[n++]=spindleMotorSpeed;
    s.invariant[n++]=diskChangeCnt;
    s.invariant[n++]=currentTrack;
    s.invariant[n++]=nTracks;
    s.invariant[n++]=trackDirtyFlag;
    s.invariant[n++]=writebackFailed;
    s.invariant[n++]=writeProtectFlag;
    s.invariant[n++]=diskID;
    s.invariant[n++]=idCharacter1;
    s.invariant[n++]=idCharacter2;
    s.invariant[n++]=haveBadSectorTable;
    s.invariant[n++]=cpu.reg_PC;
    s.invariant[n++]=cpu.reg_SR;
    s.invariant[n++]=cpu.reg_AC;
    s.invariant[n++]=cpu.reg_XR;
    s.invariant[n++]=cpu.reg_YR;
    s.invariant[n++]=cpu.reg_SP;
    s.invariant[n++]=cpu.reg_TMP;
    s.invariant[n++]=cpu.reg_L;
    s.invariant[n++]=cpu.reg_H;
    s.invariant[n++]=cpu.interruptDelayRegister;
    s.invariant[n++]=cpu.interruptFlag;
    s.invariant[n++]=cpu.resetFlag;
    s.invariant[n++]=cpu.haltFlag;
    s.invariant[n++]=cpu.newPCAddress;
    s.invariant[n++]=int32_t(cpu.currentOpcode-cpu.opcodeTable);
    std::memcpy(s.ram,memory_ram,sizeof(s.ram));
    s.v1t1=via1.timer1Counter; s.v1t2=via1.timer2Counter;
    s.v2t1=via2.timer1Counter; s.v2t2=via2.timer2Counter;
    s.frac=shiftRegisterBitCntFrac; s.bit=shiftRegisterBitCnt; s.motor=motorUpdateCnt;
  }
  bool VC1541::idleGuard() const
  {
    const VIA6522& a=via1; const VIA6522& v=via2;
    int speed=trackSpeedTable[currentTrack];
    return idleAllowed && !idleEscaped && breakPointCallback==&defaultBreakPointCallback &&
      !cpu.haveBreakPoints && !cpu.singleStepMode && !cpu.resetFlag && !cpu.haltFlag &&
      serialBus.idleDrivePattern(deviceNumber) &&
      !via1PortBOutputChangeFlag && !headLoadedFlag && !prvByteWasFF &&
      !spindleMotorSpeed && !steppingDirection && !currentTrackFrac && !diskChangeCnt &&
      !trackDirtyFlag && !writebackFailed && !(v.portBOutput&4) &&
      (v.portBOutput&3)==currentTrackStepperMotorPhase && !v.ca2Output && v.ca2IsOutput &&
      v.cb2Output && v.ca1Input && !v.portAInput && (via2PortBInput&128) &&
      !a.irqState && !v.irqState && a.timer1SingleShotMode && a.timer1SingleShotModeDone &&
      a.timer2SingleShotModeDone && v.timer2SingleShotModeDone && !a.timer2PulseCountingMode &&
      !v.timer2PulseCountingMode && v.timer1Counter>=446 && !v.timer1SingleShotMode &&
      shiftRegisterBitCntFrac>=0 && shiftRegisterBitCntFrac<speed;
  }
  void VC1541::advanceIdleState(IdleState& s,int speed)
  {
    s.v1t1=uint16_t(s.v1t1-446); s.v1t2=uint16_t(s.v1t2-446);
    s.v2t1-=446; s.v2t2=uint16_t(s.v2t2-446);
    int ticks=(4*446-s.frac+speed-1)/speed;
    s.frac+=ticks*speed-4*446; s.bit=(s.bit+ticks)&7; s.motor=(s.motor-ticks*speed)&63;
  }
  void VC1541::applyIdleLoop()
  {
    via1.timer1Counter=uint16_t(via1.timer1Counter-446);
    via1.timer2Counter=uint16_t(via1.timer2Counter-446);
    via2.timer1Counter-=446; via2.timer2Counter=uint16_t(via2.timer2Counter-446);
    int speed=trackSpeedTable[currentTrack];
    int ticks=(4*446-shiftRegisterBitCntFrac+speed-1)/speed;
    shiftRegisterBitCntFrac=int8_t(shiftRegisterBitCntFrac+ticks*speed-4*446);
    shiftRegisterBitCnt=uint8_t((shiftRegisterBitCnt+ticks)&7);
    motorUpdateCnt=int8_t((int(motorUpdateCnt)-ticks*speed)&63);
  }
  void VC1541::forgetIdle()
  {
    idleArmed=false; idleSeen=false; idleCycles=0; idlePrevPC=0;
    idleRead=idleWrite=idleOther=0;
  }
  void VC1541::observeIdle()
  {
    unsigned pc=cpu.reg_PC;
    if (pc==0xec00 && idlePrevPC!=pc && idleGuard()) {
      IdleState now; captureIdleState(now);
      if (idleSeen && idleCycles==446 && idleRead==1 && idleWrite==1 && !idleOther) {
        advanceIdleState(idlePrevious,trackSpeedTable[currentTrack]);
        idleArmed=std::memcmp(now.invariant,idlePrevious.invariant,sizeof(now.invariant))==0 &&
          std::memcmp(now.ram,idlePrevious.ram,sizeof(now.ram))==0 &&
          now.v1t1==idlePrevious.v1t1 && now.v1t2==idlePrevious.v1t2 &&
          now.v2t1==idlePrevious.v2t1 && now.v2t2==idlePrevious.v2t2 &&
          now.frac==idlePrevious.frac && now.bit==idlePrevious.bit && now.motor==idlePrevious.motor;
      }
      idlePrevious=now; idleSeen=true; idleCycles=idleRead=idleWrite=idleOther=0;
    }
    idlePrevPC=pc;
  }
  void VC1541::flushIdle()
  {
    unsigned n=idlePending; idlePending=0; forgetIdle();
    const int64_t delta=serialBus.timesliceLength>>1;
    for (unsigned j=0;j<n;++j) processElapsed(delta);
  }
  void VC1541::enableIdleOptimization(bool allowed)
  {
    flushIdle(); idleAllowed=allowed && !idleEscaped;
  }
  uint16_t VC1541::observedPC()
  {
    if (idlePending) flushIdle();
    return cpu.reg_PC;
  }
  void VC1541::processIdleHalf()
  {
    const int64_t delta=serialBus.timesliceLength>>1;
    if (!idleAllowed || idleEscaped || !serialBus.idleDrivePattern(deviceNumber)) {
      if (idlePending) flushIdle();
      processElapsed(delta); return;
    }
    const int64_t unit=int64_t(1)<<32;
    if (!idleArmed) {
      const int64_t before=timeRemaining;
      processElapsed(delta);
      idleCycles+=unsigned((before+delta-timeRemaining)/unit);
      observeIdle(); return;
    }
    ++idlePending;
    const int64_t t=timeRemaining+int64_t(idlePending)*delta;
    if (t<int64_t(serialBusDelay)+445*unit) return;
    if (!idleGuard()) { flushIdle(); return; }
    const unsigned due=unsigned((t-serialBusDelay)/unit+1);
    applyIdleLoop(); timeRemaining=t-446*unit; halfCycleFlag=false;
    idlePending=0; processElapsed(0); forgetIdle();
    if (due==446 && cpu.reg_PC==0xec00 && idleGuard()) idleArmed=true;
  }

  SerialDevice::ProcessCallbackPtr VC1541::getProcessCallback()
  {
    flushIdle(); idleAllowed=false;
    return &processCallback;
  }

  SerialDevice::ProcessCallbackPtr VC1541::getHighAccuracyProcessCallback()
  {
    return &processCallbackHighAccuracy;
  }

  void VC1541::atnStateChangeCallback(bool newState)
  {
    flushIdle();
    via1PortBOutputChangeFlag = true;
    via1.setCA1(!newState);
  }

  void VC1541::reset()
  {
    flushIdle();
    if (!writebackFailed) (void) flushTrack();
    via1.reset();
    via2.reset();
    cpu.reset();
    via1.setPortA(0xFE);
    via1PortBInput = uint8_t(0x9F | ((deviceNumber & 0x03) << 5));
    via1PortBOutputChangeFlag = true;
    via1.setPortB(via1PortBInput);
  }

  M7501 * VC1541::getCPU()
  {
    flushIdle(); idleEscaped=true; idleAllowed=false;
    return (&cpu);
  }

  const M7501 * VC1541::getCPU() const
  {
    VC1541* self=const_cast<VC1541*>(this);
    self->flushIdle(); self->idleEscaped=true; self->idleAllowed=false;
    return (&cpu);
  }

  void VC1541::setBreakPointCallback(void (*breakPointCallback_)(
                                         void *userData,
                                         int debugContext_, int type,
                                         uint16_t addr, uint8_t value),
                                     void *userData_)
  {
    flushIdle();
    if (breakPointCallback_)
      breakPointCallback = breakPointCallback_;
    else
      breakPointCallback = &defaultBreakPointCallback;
    breakPointCallbackUserData = userData_;
  }

  uint8_t VC1541::readMemoryDebug(uint16_t addr) const
  {
    if (idlePending) const_cast<VC1541*>(this)->flushIdle();
    if (addr < 0x8000) {
      switch (addr & 0x1C00) {
      case 0x0000:
      case 0x0400:
        return memory_ram[addr & 0x07FF];
      case 0x1800:
        return via1.readRegisterDebug(addr & 0x000F);
      case 0x1C00:
        return via2.readRegisterDebug(addr & 0x000F);
      }
    }
    else if (cpu.getMemoryReadCallback(0xC000) != &readMemory_Dummy)
      return memory_rom[(addr & 0x3FFF) | 0xC000];
    return uint8_t(0xFF);
  }

  void VC1541::writeMemoryDebug(uint16_t addr, uint8_t value)
  {
    flushIdle();
    if (addr < 0x8000) {
      switch (addr & 0x1C00) {
      case 0x0000:
      case 0x0400:
        memory_ram[addr & 0x07FF] = value;
        break;
      case 0x1800:
        via1.writeRegister(addr & 0x000F, value);
        via1PortBOutputChangeFlag = true;
        break;
      case 0x1C00:
        via2.writeRegister(addr & 0x000F, value);
        break;
      }
    }
  }

  uint8_t VC1541::getLEDState() const
  {
    return uint8_t((via2.getPortB() & 0x08) >> 3);
  }

  uint16_t VC1541::getHeadPosition() const
  {
    if (!imageFile)
      return 0xFFFF;
    uint16_t  retval = uint16_t((currentTrack & 0x7F) << 8);
    // FIXME: this is not accurate
    retval |= uint16_t((headPosition / 367) & 0x7F);
    return retval;
  }

  void VC1541::setSerialBusDelayOffset(int n)
  {
    flushIdle();
    n = (n > -100 ? (n < 100 ? n : 100) : -100);
    serialBusDelay = uint32_t(715827882 - (n * 4294967));
  }

  void VC1541::saveState(Plus4Emu::File::Buffer& buf)
  {
    // TODO: implement this
    (void) buf;
  }

  void VC1541::saveState(Plus4Emu::File& f)
  {
    // TODO: implement this
    (void) f;
  }

  void VC1541::loadState(Plus4Emu::File::Buffer& buf)
  {
    // TODO: implement this
    (void) buf;
  }

  void VC1541::registerChunkTypes(Plus4Emu::File& f)
  {
    // TODO: implement this
    (void) f;
  }

}       // namespace Plus4

