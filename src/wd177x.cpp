
// ep128emu -- portable Enterprise 128 emulator
// Copyright (C) 2003-2019 Istvan Varga <istvanv@users.sourceforge.net>
// https://github.com/istvan-v/ep128emu/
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

#include "ep128emu.hpp"
#include "ep_fdd.hpp"
#include "wd177x.hpp"

namespace Ep128Emu {

  WD177x::WD177x()
    : floppyDrive((FloppyDrive *) 0),
      commandRegister(0x00),
      statusRegister(0x00),
      trackRegister(0xFF),
      sectorRegister(1),
      dataRegister(0xFF),
      interruptRequestFlag(false),
      dataRequestFlag(false),
      isWD1773(false),
      steppingIn(false),
      busyFlagHackEnabled(false),
      busyFlagHack(false),
      writeTrackSectorsRemaining(0),
      writeTrackState(0xFF),
      timingModel(0), timedPhase(NoTiming), timingClockHz(1000000), rotationIncrement(UINT64_C(1)<<20),
      timingRemaining(0), stepsRemaining(0), timedDirection(0),
      timedUpdate(false), timedLongSeek(false), stepPulseCount(0)
  {
    floppyDrive = &dummyFloppyDrive;
    this->reset(true);
  }

  WD177x::~WD177x()
  {
  }

  bool WD177x::getRewindIdleState(RewindIdleState& out,
                                   const FloppyDrive* drives,
                                   int count) const
  {
    if (hasPendingTiming() || (statusRegister & 1U) || dataRequestFlag ||
        floppyDrive->isDataTransfer())
      return false;
    int selected = -1;
    if (floppyDrive != &dummyFloppyDrive) {
      for (int i = 0; i < count; ++i)
        if (floppyDrive == &drives[i]) { selected = i; break; }
      if (selected < 0)
        return false;
    }
    out.selectedDrive = selected;
    out.command = commandRegister;
    out.status = statusRegister;
    out.track = trackRegister;
    out.sector = sectorRegister;
    out.data = dataRegister;
    out.irq = interruptRequestFlag;
    out.drq = dataRequestFlag;
    out.isWD1773 = isWD1773;
    out.steppingIn = steppingIn;
    out.busyFlagHackEnabled = busyFlagHackEnabled;
    out.busyFlagHack = busyFlagHack;
    out.writeTrackSectorsRemaining = writeTrackSectorsRemaining;
    out.writeTrackState = writeTrackState;
    out.turboTimingEnabled=turboTimingEnabled;
    out.turboClockSelector=turboClockSelector;
    return true;
  }

  bool WD177x::canRestoreRewindIdleState(
      const RewindIdleState& s, const FloppyDrive* drives, int count) const
  {
    return (count >= 0 && s.selectedDrive >= -1 &&
            s.selectedDrive < count &&
            !hasPendingTiming() && (statusRegister & 1U) == 0U && !dataRequestFlag &&
            !floppyDrive->isDataTransfer() &&
            (s.status & 1U) == 0U && !s.drq &&
            s.turboTimingEnabled==turboTimingEnabled && s.turboClockSelector<8U &&
            (s.turboTimingEnabled || s.turboClockSelector==0));
  }

  bool WD177x::restoreRewindIdleState(
      const RewindIdleState& s, FloppyDrive* drives, int count)
  {
    if (!canRestoreRewindIdleState(s, drives, count))
      return false;
    // Side-effect-free: setFloppyDrive() would call setError() on an active
    // command and is deliberately not used during a historical restore.
    floppyDrive = (s.selectedDrive < 0 ? &dummyFloppyDrive :
                   &drives[s.selectedDrive]);
    commandRegister = s.command;
    statusRegister = s.status;
    trackRegister = s.track;
    sectorRegister = s.sector;
    dataRegister = s.data;
    interruptRequestFlag = s.irq;
    dataRequestFlag = s.drq;
    isWD1773 = s.isWD1773;
    steppingIn = s.steppingIn;
    busyFlagHackEnabled = s.busyFlagHackEnabled;
    busyFlagHack = s.busyFlagHack;
    writeTrackSectorsRemaining = s.writeTrackSectorsRemaining;
    writeTrackState = s.writeTrackState;
    turboClockSelector=s.turboClockSelector;
    return true;
  }

  void WD177x::setFloppyDrive(FloppyDrive *d)
  {
    if (!d)
      d = &dummyFloppyDrive;
    if (d != floppyDrive) {
      if ((statusRegister & 0x01) != 0 || floppyDrive->isDataTransfer())
        setError(floppyDrive->isDataTransfer() ? 0x04 : 0x00);  // lost data
    }
    floppyDrive = d;
  }

  void WD177x::setError(uint8_t n)
  {
    cancelTiming();
    // on error: clear data request and busy flag, and trigger interrupt
    statusRegister &= uint8_t(0xFC);
    statusRegister |= n;
    dataRequestFlag = false;
    if (!isWD1773)
      floppyDrive->motorOff();
    if ((commandRegister & 0xE0) == 0xA0 || (commandRegister & 0xF0) == 0xF0) {
      if (floppyDrive->getSectorBufferPosition() > 0L) {
        // partially written sector: fill the remaining bytes with zeros
        floppyDrive->padSector();
      }
    }
    floppyDrive->endDataTransfer();
    commandRegister = 0x00;
    writeTrackSectorsRemaining = 0;
    writeTrackState = 0xFF;
    if (!interruptRequestFlag) {
      interruptRequestFlag = true;
      interruptRequest();
    }
  }

  void WD177x::doStep(int n, bool updateFlag)
  {
    if (!n)
      return;
    steppingIn = (n >= 0);
    if (floppyDrive != &dummyFloppyDrive) {
      floppyDrive->doStep(n);
      if (floppyDrive->getIsTrack0()) {
        trackRegister = 0;
        return;
      }
    }
    if (updateFlag)
      trackRegister = uint8_t((int(trackRegister) + n) & 0xFF);
  }

  bool WD177x::timingEligible() const
  {
    return (timingModel || turboTimingEnabled) && !isWD1773 && floppyDrive != &dummyFloppyDrive &&
           floppyDrive->haveDisk() && !floppyDrive->isPhysicalDevice();
  }

  bool WD177x::strictTimingEligible() const
  {
    return turboTimingEnabled && timingEligible();
  }

  uint32_t WD177x::turboClockHz(unsigned selector)
  {
    static const uint32_t clocks[8] =
        {8000000, 10000000, 13333333, 16000000,
         8000000, 12000000, 9200000, 16000000};
    return clocks[selector & 7U];
  }

  bool WD177x::setTurboTimingEnabled(bool enabled)
  {
    if (enabled == turboTimingEnabled) return true;
    if ((statusRegister & 1U) || floppyDrive->isDataTransfer() || hasPendingTiming())
      return false;
    turboTimingEnabled = enabled;
    turboClockSelector = 0;
    return true;
  }

  void WD177x::setTurboClockSelector(uint8_t selector)
  {
    if (!turboTimingEnabled) return;
    selector &= 7U;
    const uint32_t oldHz=turboClockHz(turboClockSelector);
    const uint32_t newHz=turboClockHz(selector);
    // Mechanical rotation waits are independent of the controller clock.
    if (strictTimingEligible() && oldHz != newHz && timingRemaining > 0 &&
        timedPhase != NoTiming && timedPhase != SectorWait &&
        timedPhase != DensityMismatch && timedPhase != WriteIndex) {
      timingRemaining = (timingRemaining / newHz) * oldHz +
                        (timingRemaining % newHz) * oldHz / newHz;
    }
    turboClockSelector=selector;
  }

  uint32_t WD177x::scaledDelayUs(uint32_t base) const
  {
    if (!strictTimingEligible()) return base;
    return uint32_t((uint64_t(base)*8000000U + turboClockHz(turboClockSelector)/2U) /
                    turboClockHz(turboClockSelector));
  }

  int64_t WD177x::strictByteInterval() const
  {
    // MFM: 256 WD input clocks per byte. Keep fractional microseconds
    // in the existing NICK-slot accumulator (no per-byte rounding to slots).
    return int64_t((UINT64_C(256000000)*timingClockHz +
                    turboClockHz(turboClockSelector)/2U) /
                    turboClockHz(turboClockSelector));
  }

  bool WD177x::strictDensityMatches() const
  {
    if (!strictTimingEligible()) return true;
    const unsigned sectors=floppyDrive->getSectorsPerTrack();
    const unsigned bytes=floppyDrive->getBytesPerSector();
    const uint32_t hz=turboClockHz(turboClockSelector);
    // Raw images contain no recorded density/flux metadata. For standard
    // 300 rpm geometries use the conventional EXDOS media clock. For less
    // common layouts use capacity only, not a fictional exact density.
    if (bytes==512U) {
      if(sectors<=11U) return hz==8000000U;
      if(sectors==12U || sectors==13U) return hz==10000000U;
      if(sectors==15U) return hz==13333333U;
      if(sectors==18U) return hz==16000000U;
    }
    // A conservative minimum physical capacity for nonstandard geometry:
    // sector payload plus typical ID/data framing, not exact track gaps.
    return uint64_t(sectors)*(bytes+64U)+64U <= uint64_t(hz)/1280U;
  }

  void WD177x::beginStrictData()
  {
    const bool sectorWrite=(commandRegister & 0xE0)==0xA0;
    const bool trackWrite=(commandRegister & 0xF0)==0xF0;
    timedPhase=(sectorWrite || trackWrite) ? FirstWriteByte : ByteTransfer;
    // The initial write request precedes the write gate. The WD sector
    // command allows nine gap-byte times; WRITE TRACK allows three.
    timingRemaining=strictByteInterval()*(sectorWrite?9:trackWrite?3:1);
  }

  void WD177x::clockFirstWrite()
  {
    if(dataRequestFlag){setError(0x04);return;}
    if((commandRegister & 0xF0)==0xF0) {
      // The first format byte is held until the next index mark.
      const uint64_t phase=floppyDrive->getRotationPhase();
      if(phase) {
        timedPhase=WriteIndex;
        const uint64_t delta=FloppyDrive::rotationPeriod()-phase;
        timingRemaining += int64_t((delta+((UINT64_C(1)<<20)-1))>>20)*timingClockHz;
        return;
      }
    } else {
      timedPhase=WriteLead;
      // Remaining MFM ID-to-data gap, sync and data address mark.
      timingRemaining += 25*strictByteInterval();
      return;
    }
    beginWriteStream();
  }

  void WD177x::beginWriteStream()
  {
    // Only now may the first staged data byte reach the media backend.
    timedPhase=ByteTransfer;
    dataRequestFlag=true;
    statusRegister |= 0x02;
    writeDataRegisterImpl(dataRegister);
    if(timedPhase!=ByteTransfer)return;
    timingRemaining += strictByteInterval();
  }

  void WD177x::acknowledgeStrictByte()
  {
    if (timedPhase==ByteTransfer) {
      dataRequestFlag=false;
      statusRegister &= uint8_t(~2);
    }
  }

  void WD177x::clockStrictByte()
  {
    if(dataRequestFlag) {
      // The next byte has arrived before the processor serviced DRQ.
      statusRegister |= 0x04;
      if((commandRegister & 0xE0)==0xA0 ||
         (commandRegister & 0xF0)==0xF0) {
        const bool first = (commandRegister & 0xF0)==0xF0 ?
                          writeTrackState==0 : floppyDrive->getSectorBufferPosition()==0;
        if(first) { setError(0x04); return; }
        writeDataRegister(0); // missed data byte is written as zero
      } else {
        (void) readDataRegister(); // discard overwritten byte
      }
    }
    if(timedPhase!=ByteTransfer) return; // last byte or error ended command
    timingRemaining += strictByteInterval();
    dataRequestFlag=true;
    statusRegister |= 0x02;
  }

  bool WD177x::setStepTimingModel(unsigned model)
  {
    if (model > 2 || (model != timingModel &&
        ((statusRegister & 1U) || floppyDrive->isDataTransfer())))
      return false;
    timingModel = uint8_t(model);
    return true;
  }

  void WD177x::setTimingClockFrequency(uint32_t hz)
  {
    if (!hz || hz == timingClockHz) return;
    if (timedPhase != NoTiming)
      timingRemaining = timingRemaining * int64_t(hz) / timingClockHz;
    timingClockHz = hz;
    rotationIncrement=(UINT64_C(1000000)<<20)/hz;
  }

  uint32_t WD177x::stepDelayUs() const
  {
    static const uint32_t wd1770[4] = {6000,12000,20000,30000};
    static const uint32_t wd1772[4] = {6000,12000,2000,3000};
    return scaledDelayUs((timingModel == 2 || (timingModel == 0 && turboTimingEnabled) ? wd1772 : wd1770)[commandRegister & 3U]);
  }

  uint32_t WD177x::settleDelayUs() const
  {
    return scaledDelayUs(timingModel == 2 || (timingModel == 0 && turboTimingEnabled) ? 15000U : 30000U);
  }

  void WD177x::cancelTiming()
  {
    timedPhase=NoTiming; timingRemaining=0; stepsRemaining=0; timedLongSeek=false;
  }

  void WD177x::finishTypeI()
  {
    if (floppyDrive->getIsWriteProtected())
      statusRegister |= 0x40;
    if ((commandRegister & 0x04) &&
        (!floppyDrive->checkCurrentTrack(trackRegister) || !strictDensityMatches()))
      statusRegister |= 0x10;
    if (floppyDrive != &dummyFloppyDrive && floppyDrive->getIsTrack0())
      statusRegister |= 0x04;
    if (floppyDrive->haveDisk()) setError(0x02);
    else setError();
  }

  void WD177x::finishTimedSteps()
  {
    if (commandRegister & 0x04) {
      timedPhase = VerifyDelay;
      timingRemaining += int64_t(settleDelayUs()) * timingClockHz;
    } else finishTypeI();
  }

  void WD177x::beginTimedTypeI(uint8_t n)
  {
    timingRemaining=0;
    timedUpdate=(n & 0x10)!=0;
    if (!(n & 0xE0)) {
      timedUpdate=true;
      if (!(n & 0x10)) {
        trackRegister=0xFF;dataRegister=0;
        timedDirection=-1;
        steppingIn=false; // RESTORE selects outward direction even at track zero
        stepsRemaining=floppyDrive->getCurrentTrack();
      } else {
        const int difference=int(dataRegister)-int(trackRegister);
        timedDirection=difference>=0?1:-1;
        stepsRemaining=unsigned(difference>=0?difference:-difference);
      }
    } else {
      if ((n & 0xE0)==0x40) steppingIn=true;
      else if ((n & 0xE0)==0x60) steppingIn=false;
      timedDirection=steppingIn?1:-1;
      stepsRemaining=1;
    }
    if (timedDirection < 0 && floppyDrive->getIsTrack0()) {
      trackRegister=0;stepsRemaining=0;
    }
    timedLongSeek=stepsRemaining>=4;
    if (!stepsRemaining) { finishTimedSteps(); return; }
    steppingIn=timedDirection>0;
    timedPhase=FirstPulse;
    timingRemaining=int64_t(scaledDelayUs(24))*timingClockHz;
  }

  void WD177x::emitTimedPulse()
  {
    doStep(timedDirection,timedUpdate);
    ++stepPulseCount;
    --stepsRemaining;
    if (timedDirection < 0 && floppyDrive->getIsTrack0()) stepsRemaining=0;
    if (floppyDrive->getIsTrack0()) statusRegister |= 0x04;
    else statusRegister &= uint8_t(~0x04);
    timedPhase=StepDelay;
    timingRemaining += int64_t(stepDelayUs())*timingClockHz;
  }

  void WD177x::clockTiming()
  {
    if(timingEligible())floppyDrive->advanceRotation(rotationIncrement);
    if (timedPhase==NoTiming) return;
    timingRemaining-=1000000;
    if (timingRemaining>0) return;
    switch(timedPhase){
    case FirstPulse: emitTimedPulse(); break;
    case StepDelay:
      if(stepsRemaining) emitTimedPulse(); else finishTimedSteps();
      break;
    case VerifyDelay: finishTypeI(); break;
    case TransferDelay:{
      const uint8_t n=commandRegister;
      cancelTiming();statusRegister &= uint8_t(~1);
      writeCommandRegisterImpl(n,1);break;
    }
    case SectorWait:{
      const uint8_t n=commandRegister;
      cancelTiming();statusRegister &= uint8_t(~1);
      writeCommandRegisterImpl(n,2);break;
    }
    case SectorData: cancelTiming(); break; // CPU still owns any outstanding DRQ
    case SectorTail: completeSector(); break;
    case ByteTransfer: clockStrictByte(); break;
    case DensityMismatch: setError(0x10); break;
    case FirstWriteByte: clockFirstWrite(); break;
    case WriteLead: case WriteIndex: beginWriteStream(); break;
    default:break;
    }
  }

  void WD177x::writeCommandRegister(uint8_t n)
  {
    writeCommandRegisterImpl(n,0);
  }

  void WD177x::writeCommandRegisterImpl(uint8_t n,unsigned stage)
  {
    if ((statusRegister & 0x01) != 0 && (n & 0xF0) != 0xD0) {
      // ignore command if wd177x is busy, and the command is not
      // force interrupt
      return;
    }
    const uint8_t lost = (strictTimingEligible() && stage>0) ?
                         uint8_t(statusRegister & 4U) : uint8_t(0);
    if ((statusRegister & 0x01) == 0)   // store new command
      commandRegister = n;
    if (stage==0 && timingEligible() && (n & 0x80) &&
        (n & 0xF0) != 0xD0 && (n & 4)) {
      dataRequestFlag=false;statusRegister=uint8_t(0x81 | lost);
      floppyDrive->motorOn();
      if(interruptRequestFlag){interruptRequestFlag=false;clearInterruptRequest();}
      floppyDrive->endDataTransfer();
      timedPhase=TransferDelay;
      timingRemaining=int64_t(settleDelayUs())*timingClockHz;
      return;
    }
    if(stage<2 && strictTimingEligible() && (n&0x80) &&
       (n&0xF0)!=0xD0 && (n&0xF0)!=0xE0 &&
       !((n&0xE0)==0xA0 && floppyDrive->getIsWriteProtected()) &&
       !((n&0xF0)==0xF0 && floppyDrive->getIsWriteProtected()) &&
       (!strictDensityMatches() || ((n&0xC0)==0x80 &&
           (sectorRegister==0 || sectorRegister>floppyDrive->getSectorsPerTrack() ||
            trackRegister!=floppyDrive->getCurrentTrack())))) {
      // No matching ID can be decoded at the wrong media data rate.
      // Keep BUSY for a bounded five-revolution search; never acquire or
      // mutate the backing image before this check.
      dataRequestFlag=false;
      statusRegister=uint8_t(0x81 | lost);
      floppyDrive->motorOn();
      if(interruptRequestFlag){interruptRequestFlag=false;clearInterruptRequest();}
      floppyDrive->endDataTransfer();
      timedPhase=DensityMismatch;
      timingRemaining=int64_t(1000000)*timingClockHz;
      return;
    }
    if(stage<2 && strictTimingEligible() && (n&0xF0)==0xC0 &&
       floppyDrive->getSectorsPerTrack()>0) {
      // For READ ADDRESS, choose the next angular ID instead of always
      // returning sector 1. This is the flat-image evenly spaced model.
      const uint64_t period=FloppyDrive::rotationPeriod();
      const uint64_t current=floppyDrive->getRotationPhase();
      const unsigned sectors=floppyDrive->getSectorsPerTrack();
      unsigned index=unsigned((current*sectors+period-1)/period);
      if(index==sectors)index=0;
      readAddressSector=uint8_t(index+1);
      const uint64_t target=period*index/sectors;
      const uint64_t delta=target>=current?target-current:period-current+target;
      if(delta) {
        dataRequestFlag=false;statusRegister=uint8_t(0x81 | lost);
        floppyDrive->motorOn();
        if(interruptRequestFlag){interruptRequestFlag=false;clearInterruptRequest();}
        floppyDrive->endDataTransfer();
        timedPhase=SectorWait;
        timingRemaining=int64_t((delta+((UINT64_C(1)<<20)-1))>>20)*timingClockHz;
        return;
      }
    }
    // Approximate evenly spaced data starts on a 300rpm flat DD track.
    // Execute existing byte transfer only when the target sector arrives.
    if(stage<2 && timingEligible() && (n&0xC0)==0x80 &&
       sectorRegister>0 && sectorRegister<=floppyDrive->getSectorsPerTrack() &&
       trackRegister==floppyDrive->getCurrentTrack() &&
       (!(n&0x20)||!floppyDrive->getIsWriteProtected())){
      const uint64_t period=FloppyDrive::rotationPeriod();
      const uint64_t target=period*unsigned(sectorRegister-1)/floppyDrive->getSectorsPerTrack();
      const uint64_t current=floppyDrive->getRotationPhase();
      const uint64_t delta=target>=current?target-current:period-current+target;
      if(delta){
        dataRequestFlag=false;statusRegister=uint8_t(0x81 | lost);floppyDrive->motorOn();
        if(interruptRequestFlag){interruptRequestFlag=false;clearInterruptRequest();}
        floppyDrive->endDataTransfer();
        timedPhase=SectorWait;
        timingRemaining=int64_t((delta+((UINT64_C(1)<<20)-1))>>20)*timingClockHz;
        return;
      }
    }
    if ((n & 0x80) == 0) {              // ---- Type I commands ----
      bool    h = ((n & 0x08) != 0);    // disable spin-up (ignored)
      bool    u = ((n & 0x10) != 0);    // update flag
      (void) h;
      // set motor on and busy flag
      // reset CRC, seek error, data request, and IRQ
      dataRequestFlag = false;
      statusRegister = 0xA1;
      if (floppyDrive != &dummyFloppyDrive && !isWD1773)
        floppyDrive->motorOn();
      if (interruptRequestFlag) {
        interruptRequestFlag = false;
        clearInterruptRequest();
      }
      if (timingEligible()) { beginTimedTypeI(n); return; }
      if (!(n & 0xE0)) {                // SEEK
        if (!(n & 0x10)) {              // RESTORE
          trackRegister = 0xFF;
          dataRegister = 0;
        }
        doStep(int(dataRegister) - int(trackRegister), true);
      }
      else {                            // STEP
        if ((n & 0xE0) == 0x40)         // STEP IN
          steppingIn = true;
        else if ((n & 0xE0) == 0x60)    // STEP OUT
          steppingIn = false;
        doStep((steppingIn ? 1 : -1), u);
      }
      finishTypeI();
    }
    else if ((n & 0xC0) == 0x80) {      // ---- Type II commands ----
      bool    a0 = ((n & 0x01) != 0);   // write deleted data mark (ignored)
      bool    pc = ((n & 0x02) != 0);   // disable write precompensation
                                        // / enable side compare
      bool    e = ((n & 0x04) != 0);    // settling delay (ignored)
      bool    hs = ((n & 0x08) != 0);   // disable spin-up / side select
      bool    m = ((n & 0x10) != 0);    // multiple sectors
      (void) a0;
      (void) e;
      (void) m;
      // set motor on and busy flag
      // reset data request, lost data, record not found, and interrupt request
      dataRequestFlag = false;
      statusRegister = uint8_t(0x81 | lost);
      if (floppyDrive != &dummyFloppyDrive && !isWD1773)
        floppyDrive->motorOn();
      if (interruptRequestFlag) {
        interruptRequestFlag = false;
        clearInterruptRequest();
      }
      floppyDrive->endDataTransfer();
      // check side (if enabled)
      if (isWD1773 && pc && floppyDrive->getCurrentSide() != uint8_t(hs)) {
        if ((n & 0x20) != 0 && floppyDrive->getIsWriteProtected())
          statusRegister = statusRegister | 0x40;   // disk is write protected
        else
          statusRegister = statusRegister | 0x10;   // record not found
      }
      else if ((n & 0x20) == 0) {       // READ SECTOR
        if (!floppyDrive->startDataTransfer(trackRegister, sectorRegister)) {
          statusRegister = statusRegister | 0x10;   // record not found
        }
        else {
          dataRequestFlag = true;
          statusRegister = statusRegister | 0x02;
          beginSectorData();
        }
      }
      else {                            // WRITE SECTOR
        if (floppyDrive->getIsWriteProtected()) {
          statusRegister = statusRegister | 0x40;   // disk is write protected
        }
        else if (!floppyDrive->startDataTransfer(trackRegister,
                                                 sectorRegister)) {
          statusRegister = statusRegister | 0x10;   // record not found
        }
        else {
          dataRequestFlag = true;
          statusRegister = statusRegister | 0x02;
          beginSectorData();
        }
      }
      if (!floppyDrive->isDataTransfer()) {
        if (floppyDrive->haveDisk() && floppyDrive->getIsMotorOn())
          setError();
      }
    }
    else if ((n & 0xF0) != 0xD0) {      // ---- Type III commands ----
      bool    p = ((n & 0x02) != 0);    // disable write precompensation
      bool    e = ((n & 0x04) != 0);    // settling delay (ignored)
      bool    h = ((n & 0x08) != 0);    // disable spin-up (ignored)
      (void) p;
      (void) e;
      (void) h;
      // set motor on and busy flag
      // reset data request, lost data, record not found, and interrupt request
      dataRequestFlag = false;
      statusRegister = uint8_t(0x81 | lost);
      if (floppyDrive != &dummyFloppyDrive && !isWD1773)
        floppyDrive->motorOn();
      if (interruptRequestFlag) {
        interruptRequestFlag = false;
        clearInterruptRequest();
      }
      floppyDrive->endDataTransfer();
      if ((n & 0x20) == 0) {            // READ ADDRESS
        if (!floppyDrive->startDataTransfer(floppyDrive->getCurrentTrack(),
                                            strictTimingEligible()?readAddressSector:1)) {
          statusRegister = statusRegister | 0x10;   // record not found
        }
        else {
          dataRequestFlag = true;
          statusRegister = statusRegister | 0x02;
          if(strictTimingEligible())beginStrictData();
        }
      }
      else if ((n & 0x10) == 0) {       // READ TRACK (FIXME: unimplemented)
        statusRegister = statusRegister | 0x10;     // record not found
      }
      else {                            // WRITE TRACK
        if (floppyDrive->getIsWriteProtected()) {
          statusRegister = statusRegister | 0x40;   // disk is write protected
        }
        else if (!floppyDrive->startDataTransfer(trackRegister, 1)) {
          statusRegister = statusRegister | 0x10;   // record not found
        }
        else {
          dataRequestFlag = true;
          statusRegister = statusRegister | 0x02;
          if(strictTimingEligible())beginStrictData();
          writeTrackSectorsRemaining = floppyDrive->getSectorsPerTrack();
          writeTrackState = 0;
        }
      }
      if (!floppyDrive->isDataTransfer()) {
        if (floppyDrive->haveDisk() && floppyDrive->getIsMotorOn())
          setError();
      }
    }
    else {                              // ---- Type IV commands ----
      cancelTiming();
      bool    i0 = ((n & 0x01) != 0);
      bool    i1 = ((n & 0x02) != 0);
      bool    i2 = ((n & 0x04) != 0);
      bool    i3 = ((n & 0x08) != 0);
      (void) i0;                        // FORCE INTERRUPT
      (void) i1;
      // reset status
      dataRequestFlag = false;
      statusRegister = (statusRegister & 0x01) | 0x20;
      if (floppyDrive->getIsWriteProtected())
        statusRegister = statusRegister | 0x40;
      if (floppyDrive != &dummyFloppyDrive && floppyDrive->getIsTrack0())
        statusRegister = statusRegister | 0x04;
      if (floppyDrive->haveDisk())
        statusRegister = statusRegister | 0x02; // index pulse
      if ((commandRegister & 0xE0) == 0xA0 ||
          (commandRegister & 0xF0) == 0xF0) {
        if (floppyDrive->getSectorBufferPosition() > 0L) {
          // partially written sector: fill the remaining bytes with zeros
          floppyDrive->padSector();
        }
      }
      floppyDrive->endDataTransfer();
      // FIXME: only immediate interrupt is implemented
      statusRegister = statusRegister & 0xFE;
      if (!isWD1773)
        floppyDrive->motorOff();
      commandRegister = n;
      if (i2 || i3) {
        if (!interruptRequestFlag) {
          interruptRequestFlag = true;
          interruptRequest();
        }
      }
    }
  }

  uint8_t WD177x::readStatusRegister()
  {
    if (interruptRequestFlag && (commandRegister & 0xF8) != 0xD8) {
      interruptRequestFlag = false;
      clearInterruptRequest();
    }
    uint8_t n = statusRegister & 0x7F;
    if (isWD1773)                       // WD1773: bit 7 = not ready
      n = n | (uint8_t(floppyDrive == &dummyFloppyDrive) << 7);
    else                                // WD1770/2: bit 7 = motor on
      n = n | ((uint8_t(floppyDrive->getIsMotorOn()) | (n & 0x01)) << 7);
    if (busyFlagHackEnabled) {
      busyFlagHack = !busyFlagHack;
      if (busyFlagHack)
        n = n | 0x01;
    }
    return n;
  }

  void WD177x::writeTrackRegister(uint8_t n)
  {
    if ((statusRegister & 0x01) == 0)
      trackRegister = n;
  }

  uint8_t WD177x::readTrackRegister() const
  {
    return trackRegister;
  }

  void WD177x::writeSectorRegister(uint8_t n)
  {
    if ((statusRegister & 0x01) == 0)
      sectorRegister = n;
  }

  uint8_t WD177x::readSectorRegister() const
  {
    return sectorRegister;
  }

  void WD177x::beginSectorData()
  {
    if(!timingEligible())return;
    if(strictTimingEligible()){beginStrictData();return;}
    timedPhase=SectorData;
    timingRemaining=int64_t(floppyDrive->getBytesPerSector())*32*timingClockHz;
  }

  void WD177x::completeSector()
  {
    cancelTiming();
    statusRegister &= uint8_t(0xFC);
    if(commandRegister&0x10){
      ++sectorRegister;
      // Internal multi-sector continuation must not repeat E settling.
      if(timingEligible())writeCommandRegisterImpl(commandRegister,1);
      else writeCommandRegister(commandRegister);
    }else setError();
  }

  void WD177x::finishSector()
  {
    floppyDrive->endDataTransfer();
    dataRequestFlag=false;statusRegister &= uint8_t(~2);
    if((timedPhase==SectorData || timedPhase==ByteTransfer) && timingRemaining>0){
      timedPhase=SectorTail; // BUSY remains; DRQ off, IRQ after minimum time
      return;
    }
    completeSector();
  }

  void WD177x::writeDataRegister(uint8_t n)
  {
    if(timedPhase==FirstWriteByte) {
      if(dataRequestFlag) {
        dataRegister=n;
        dataRequestFlag=false;statusRegister &= uint8_t(~2);
      }
      return;
    }
    if(timedPhase==WriteLead||timedPhase==WriteIndex)return;
    const bool paced=(timedPhase==ByteTransfer && dataRequestFlag);
    const bool crc=paced && (commandRegister & 0xF0)==0xF0 &&
                   ((writeTrackState & 31U)==12U || (writeTrackState & 31U)==18U) &&
                   n==0xF7;
    writeDataRegisterImpl(n);
    if(paced) {
      if(crc && timedPhase==ByteTransfer)timingRemaining += strictByteInterval();
      acknowledgeStrictByte();
    }
  }

  void WD177x::writeDataRegisterImpl(uint8_t n)
  {
    dataRegister = n;
    if (!dataRequestFlag)
      return;
    if ((commandRegister & 0xE0) == 0xA0 && floppyDrive->isDataTransfer()) {
      // writing sector
      if (!floppyDrive->updateBufferedTrack()) {
        // Failed transition still owns the old track; never pad that track
        // using the new command's sector position.
        floppyDrive->endDataTransfer();
        setError(0x08);
        return;
      }
      if (floppyDrive->writeByte(dataRegister)) {
        // Native SDD direct writes are immediately persisted sector-by-sector.
        if (floppyDrive->requiresDurableWrite() &&
            !(floppyDrive->isNativeSDDWritable() ?
              floppyDrive->syncNativeSDD() :
              floppyDrive->syncWritableTRDCopy())) {
          setError(0x08);
          return;
        }
        finishSector();
      }
    }
    else if (EP128EMU_UNLIKELY((commandRegister & 0xF0) == 0xF0 &&
                               writeTrackState != 0xFF)) {
      // writing track
      while (true) {
        int     bytesReceived = int(writeTrackState >> 5);
        if (writeTrackState < 0xE0)
          writeTrackState = writeTrackState + 0x20;
        uint8_t curState = writeTrackState & 0x1F;
        uint8_t nxtState = curState + 1;
        switch (curState) {
        case 0:                         // gap
        case 4:
        case 13:
          if (n != 0x4E) {
            if (curState != 13 || bytesReceived >= 7) {
              writeTrackState = nxtState;
              continue;
            }
            else {
              setError(0x04);
            }
          }
          break;
        case 1:                         // sync
        case 5:
        case 14:
          if (n != 0x00) {
            if (bytesReceived >= 4) {
              writeTrackState = nxtState;
              continue;
            }
            else {
              setError(0x04);
            }
          }
          break;
        case 2:                         // index address mark (optional)
          if (bytesReceived > 3 || (n != 0xF6 && bytesReceived != 3)) {
            if (bytesReceived == 0 && n == 0xF5) {
              writeTrackState = 6;
              continue;
            }
            setError(0x04);
          }
          else if (bytesReceived == 3) {
            writeTrackState = nxtState;
            continue;
          }
          break;
        case 6:
        case 15:
          if (bytesReceived > 3 || (n != 0xF5 && bytesReceived != 3)) {
            setError(0x04);
          }
          else if (bytesReceived == 3) {
            writeTrackState = nxtState;
            continue;
          }
          break;
        case 3:
          if (n == 0xFC)
            writeTrackState = nxtState;
          else
            setError(0x04);
          break;
        case 7:                         // sector ID
          if (n == 0xFE)
            writeTrackState = nxtState;
          else
            setError(0x04);
          break;
        case 16:                        // sector data
          if (n == 0xFB)
            writeTrackState = nxtState;
          else
            setError(0x04);
          break;
        case 8:                         // track number
          if (n == floppyDrive->getCurrentTrack())
            writeTrackState = nxtState;
          else
            setError(0x14);
          break;
        case 9:                         // side number
          if (n == floppyDrive->getCurrentSide())
            writeTrackState = nxtState;
          else
            setError(0x14);
          break;
        case 10:                        // sector number
          if (floppyDrive->startDataTransfer(trackRegister, n))
            writeTrackState = nxtState;
          else
            setError(0x14);
          break;
        case 11:                        // WD17xx sector length code
          if (n == floppyDrive->getSectorLengthCode())
            writeTrackState = nxtState;
          else
            setError(0x04);
          break;
        case 12:                        // CRC
        case 18:
          if (n == 0xF7)
            writeTrackState = nxtState;
          else
            setError(0x04);
          break;
        case 17:                        // sector data, store in buffer
          if (n >= 0xF5 && n <= 0xF7) {
            setError(0x0C);
            return;
          }
          if (!floppyDrive->updateBufferedTrack()) {
            floppyDrive->endDataTransfer();
            setError(0x08);
            return;
          }
          if (floppyDrive->writeByte(dataRegister))
            writeTrackState = nxtState;
          break;
        default:                        // gap at end of sector / track
          if (n != 0x4E || bytesReceived >= 6) {
            if (writeTrackSectorsRemaining > 0)
              writeTrackSectorsRemaining--;
            if (writeTrackSectorsRemaining > 0) {
              writeTrackState = 4;          // continue with next sector
              continue;
            }
            writeTrackState = nxtState;     // done formatting all sectors
            if (writeTrackState == 31) {
              // done formatting track
              const bool ok = (floppyDrive->isWritableTRDCopy() ?
                                   floppyDrive->syncWritableTRDCopy() :
                                   floppyDrive->flushTrack());
              setError(!ok ? 0x08 : 0);
            }
          }
          break;
        }
        break;
      }
    }
  }

  uint8_t WD177x::readDataRegister()
  {
    const bool paced=(timedPhase==ByteTransfer && dataRequestFlag);
    const uint8_t value=readDataRegisterImpl();
    if(paced)acknowledgeStrictByte();
    return value;
  }

  uint8_t WD177x::readDataRegisterImpl()
  {
    if (!(dataRequestFlag && floppyDrive->isDataTransfer()))
      return dataRegister;
    if ((commandRegister & 0xE0) == 0x80) {
      // reading sector
      if (!floppyDrive->updateBufferedTrack()) {
        // Failed transition still owns the old track; never pad that track
        // using the new command's sector position.
        floppyDrive->endDataTransfer();
        setError(0x08);
        dataRegister = 0;
        return 0;
      }
      if (!floppyDrive->getSectorData()) {
        setError(0x08);                 // CRC error
        dataRegister = 0x00;
        return 0x00;
      }
      if (floppyDrive->readByte(dataRegister)) {
        finishSector();
      }
    }
    else if ((commandRegister & 0xF0) == 0xC0) {        // read address
      switch (floppyDrive->getSectorBufferPosition()) {
      case 0L:
        dataRegister = floppyDrive->getCurrentTrack();
        sectorRegister = dataRegister;
        break;
      case 1L:
        dataRegister = floppyDrive->getCurrentSide();
        break;
      case 2L:
        dataRegister = strictTimingEligible()?readAddressSector:0x01;
        break;
      case 3L:
        dataRegister = floppyDrive->getSectorLengthCode();
        break;
      case 4L:                          // CRC high byte
      case 5L:                          // CRC low byte
        {
          uint8_t   tmpBuf[4];
          tmpBuf[0] = floppyDrive->getCurrentTrack();
          tmpBuf[1] = floppyDrive->getCurrentSide();
          tmpBuf[2] = strictTimingEligible()?readAddressSector:0x01;
          tmpBuf[3] = floppyDrive->getSectorLengthCode();
          uint16_t  tmp = calculateCRC(&(tmpBuf[0]), 4, 0xB230);
          if (floppyDrive->getSectorBufferPosition() == 4L)
            dataRegister = uint8_t(tmp >> 8);
          else
            dataRegister = uint8_t(tmp & 0xFF);
        }
        break;
      }
      uint8_t tmp = 0;
      (void) floppyDrive->readByte(tmp);
      if (floppyDrive->getSectorBufferPosition() >= 6L) {
        if(timedPhase==ByteTransfer)finishSector();
        else setError();
      }
    }
    return dataRegister;
  }

  uint8_t WD177x::readStatusRegisterDebug() const
  {
    uint8_t n = statusRegister & 0x7F;
    if (isWD1773)                       // WD1773: bit 7 = not ready
      n = n | (uint8_t(floppyDrive == &dummyFloppyDrive) << 7);
    else                                // WD1770/2: bit 7 = motor on
      n = n | ((uint8_t(floppyDrive->getIsMotorOn()) | (n & 0x01)) << 7);
    return n;
  }

  uint8_t WD177x::readDataRegisterDebug() const
  {
    return dataRegister;
  }

  void WD177x::setIsWD1773(bool isEnabled)
  {
    isWD1773 = isEnabled;
  }

  void WD177x::setEnableBusyFlagHack(bool isEnabled)
  {
    busyFlagHackEnabled = isEnabled;
  }

  uint16_t WD177x::calculateCRC(const uint8_t *buf, size_t nBytes, uint16_t n)
  {
    size_t  nBits = nBytes << 3;
    int     bitCnt = 0;
    uint8_t bitBuf = 0;

    while (nBits--) {
      if (bitCnt == 0) {
        bitBuf = *(buf++);
        bitCnt = 8;
      }
      if ((bitBuf ^ uint8_t(n >> 8)) & 0x80)
        n = (n << 1) ^ 0x1021;
      else
        n = (n << 1);
      n = n & 0xFFFF;
      bitBuf = (bitBuf << 1) & 0xFF;
      bitCnt--;
    }
    return n;
  }

  void WD177x::reset(bool isColdReset)
  {
    cancelTiming();
    if (interruptRequestFlag) {
      interruptRequestFlag = false;
      clearInterruptRequest();
    }
    if ((statusRegister & 0x01) != 0) {
      // terminate any unfinished command
      interruptRequestFlag = true;  // hack to avoid triggering an interrupt
      writeCommandRegister(0xD8);
    }
    if (!isWD1773)
      floppyDrive->motorOff();
    floppyDrive->reset();
    commandRegister = 0x00;
    statusRegister = 0x00;
    sectorRegister = 1;
    if (isColdReset) {
      turboClockSelector=0;
      trackRegister = 0xFF;
      dataRegister = 0xFF;
    }
    interruptRequestFlag = false;
    dataRequestFlag = false;
    steppingIn = false;
    busyFlagHack = false;
    writeTrackSectorsRemaining = 0;
    writeTrackState = 0xFF;
  }

  void WD177x::interruptRequest()
  {
  }

  void WD177x::clearInterruptRequest()
  {
  }

}       // namespace Ep128Emu

