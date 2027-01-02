
// ep128emu -- portable Enterprise 128 emulator
// Copyright (C) 2003-2016 Istvan Varga <istvanv@users.sourceforge.net>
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

#ifndef EP128EMU_WD177X_HPP
#define EP128EMU_WD177X_HPP

#include "ep128emu.hpp"
#include "ep_fdd.hpp"

namespace Ep128Emu {

  class WD177x {
   private:
    FloppyDrive *floppyDrive;
    uint8_t     commandRegister;
    uint8_t     statusRegister;
    uint8_t     trackRegister;
    uint8_t     sectorRegister;
    uint8_t     dataRegister;
    bool        interruptRequestFlag;
    bool        dataRequestFlag;
    bool        isWD1773;
    bool        steppingIn;
    bool        busyFlagHackEnabled;
    bool        busyFlagHack;
    uint8_t     writeTrackSectorsRemaining;
    //  0: gap (60 * 0x4E)
    //  1: sync (12 * 0x00)
    //  2: index address mark (3 * 0xF6)
    //  3: 0xFC
    // ---- sector begin ----
    //  4: gap (60 * 0x4E)
    //  5: sync (12 * 0x00)
    //  6: sector ID address mark (3 * 0xF5)
    //  7: 0xFE
    //  8: track number (0..nTracks-1)
    //  9: side number (0..nSides-1)
    // 10: sector number (1..nSectorsPerTrack)
    // 11: sector length code = log2(sectorLength) - 7
    // 12: CRC (0xF7)
    // 13: gap (22 * 0x4E)
    // 14: sync (12 * 0x00)
    // 15: sector data address mark (3 * 0xF5)
    // 16: 0xFB: normal sector, 0xF8: deleted sector
    // 17: sector data (2 ^ (sectorLengthCode + 7) bytes)
    // 18: CRC (0xF7)
    // 19: gap (24 * 0x4E)
    // ---- sector end ----
    // 20: gap (520 * 0x4E)
    // +(0x20 * N): N bytes of data was received
    uint8_t     writeTrackState;
    FloppyDrive dummyFloppyDrive;
    // Optional virtual WD1770/1772 timing. No host clock or media sleep.
    enum TimedPhase { NoTiming, FirstPulse, StepDelay, VerifyDelay, TransferDelay, SectorWait, SectorData, SectorTail, ByteTransfer, DensityMismatch, FirstWriteByte, WriteLead, WriteIndex };
    uint8_t     timingModel; // 0 legacy, 1 WD1770, 2 WD1772
    bool        turboTimingEnabled = false;
    uint8_t     turboClockSelector = 0;
    uint8_t     readAddressSector = 1;
    TimedPhase  timedPhase;
    uint32_t    timingClockHz;
    uint64_t    rotationIncrement; // Q20 microseconds per NICK slot
    int64_t     timingRemaining; // clock Hz * microseconds, subtract 1,000,000 per slot
    unsigned    stepsRemaining;
    int         timedDirection;
    bool        timedUpdate;
    bool        timedLongSeek; // host-only classification of current timed step command
    uint64_t    stepPulseCount; // host-only monotonic pulse observer
    bool timingEligible() const;
    bool strictTimingEligible() const;
    bool strictDensityMatches() const;
    static uint32_t turboClockHz(unsigned selector);
    uint32_t scaledDelayUs(uint32_t base) const;
    int64_t strictByteInterval() const;
    void beginStrictData();
    void acknowledgeStrictByte();
    void clockStrictByte();
    void clockFirstWrite();
    void beginWriteStream();
    void writeDataRegisterImpl(uint8_t n);
    uint8_t readDataRegisterImpl();
    uint32_t stepDelayUs() const;
    uint32_t settleDelayUs() const;
    void finishTypeI();
    void beginTimedTypeI(uint8_t n);
    void emitTimedPulse();
    void finishTimedSteps();
    void cancelTiming();
    void writeCommandRegisterImpl(uint8_t n, unsigned stage);
    void beginSectorData();
    void finishSector();
    void completeSector();

    // ----------------
    void setError(uint8_t n = 0);
    // n > 0: step in, n < 0: step out
    void doStep(int n, bool updateFlag);
    static uint16_t calculateCRC(const uint8_t *buf, size_t nBytes,
                                 uint16_t n = 0xFFFF);
   public:
    // State is valid only at an idle command boundary. Selected pointers
    // are encoded as a drive index, never serialized as raw addresses.
    struct RewindIdleState {
      int selectedDrive; // -1 = private dummy drive
      uint8_t command, status, track, sector, data;
      uint8_t writeTrackSectorsRemaining, writeTrackState;
      bool irq, drq, isWD1773, steppingIn, busyFlagHackEnabled, busyFlagHack;
      bool turboTimingEnabled = false;
      uint8_t turboClockSelector = 0;
    };
    bool getRewindIdleState(RewindIdleState& out,
                            const FloppyDrive* drives, int count) const;
    bool canRestoreRewindIdleState(const RewindIdleState& state,
                                   const FloppyDrive* drives, int count) const;
    bool restoreRewindIdleState(const RewindIdleState& state,
                                FloppyDrive* drives, int count);
    WD177x();
    virtual ~WD177x();
    void setFloppyDrive(FloppyDrive *d);
    inline FloppyDrive& getFloppyDrive()
    {
      return (*floppyDrive);
    }
    virtual void writeCommandRegister(uint8_t n);
    virtual uint8_t readStatusRegister();
    virtual void writeTrackRegister(uint8_t n);
    virtual uint8_t readTrackRegister() const;
    virtual void writeSectorRegister(uint8_t n);
    virtual uint8_t readSectorRegister() const;
    virtual void writeDataRegister(uint8_t n);
    virtual uint8_t readDataRegister();
    virtual uint8_t readStatusRegisterDebug() const;
    virtual uint8_t readDataRegisterDebug() const;
    virtual void setIsWD1773(bool isEnabled);
    bool setStepTimingModel(unsigned model);
    bool setTurboTimingEnabled(bool enabled);
    bool getTurboTimingEnabled() const { return turboTimingEnabled; }
    uint8_t getTurboClockSelector() const { return turboClockSelector; }
    void setTurboClockSelector(uint8_t selector);
    unsigned getStepTimingModel() const { return timingModel; }
    void setTimingClockFrequency(uint32_t hz);
    bool hasPendingTiming() const { return timedPhase != NoTiming; }
    bool needsTimingClock() const { return hasPendingTiming() || timingEligible(); }
    bool isTimedVirtualDrive() const { return timingEligible(); }
    bool isTimedDriveBusy() const { return timingEligible() && (statusRegister & 1U); }
    void clockTiming();
    uint64_t getStepPulseCount() const { return stepPulseCount; }
    bool isLongSeekSound() const { return timedLongSeek; }

    inline bool getInterruptRequestFlag() const
    {
      return interruptRequestFlag;
    }
    inline bool getDataRequestFlag() const
    {
      return dataRequestFlag;
    }
    void setEnableBusyFlagHack(bool isEnabled);
    virtual void reset(bool isColdReset);
   protected:
    virtual void interruptRequest();
    virtual void clearInterruptRequest();
  };

}       // namespace Ep128Emu

#endif  // EP128EMU_WD177X_HPP

