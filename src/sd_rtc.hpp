// Optional MCP795-family SPI RTC for the Enterprise SD adapter.
// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef EP128EMU_SD_RTC_HPP
#define EP128EMU_SD_RTC_HPP
#include "ep128emu.hpp"
#include "system.hpp"
namespace Ep128 {
  class SDCardRTC {
    bool enabled_, selected_, deterministic_, batteryAllowed_, batteryReady_, dirty_;
    uint8_t regs_[96], command_, phase_, address_, status_;
    uint8_t batteryRegs_[96];
    bool batteryDirty_[96];
    uint64_t batteryTime_;
    Ep128Emu::Timer batteryFlushTimer_;
    uint32_t clockPhase_;
    Ep128Emu::Timer wallTimer_;
    static unsigned unbcd(uint8_t n);
    static uint8_t bcd(unsigned n);
    static unsigned daysInMonth(unsigned month, unsigned year);
    static void advanceRegisters(uint8_t* regs, uint64_t centiseconds);
    void advance(uint64_t centiseconds) { advanceRegisters(regs_,centiseconds); }
    static void initializeRegisters(uint8_t* regs);
    void ensureBattery();
    void advanceBattery(uint64_t now);
    void nextAddress();
    uint8_t readRegister() const;
    void writeRegister(uint8_t v);
    void initialize();
    void loadBattery();
    void saveBattery();
   public:
    SDCardRTC();
    ~SDCardRTC();
    bool enabled() const { return enabled_; }
    bool selected() const { return selected_; }
    void setEnabled(bool enabled, bool battery = true);
    void select(bool selected);
    // Snapshot replacement cancels an abandoned SPI command, unlike a CS edge.
    void abortSelection() { selected_=false; phase_=command_=address_=0; }
    uint8_t transfer(uint8_t v);
    void sync(bool deterministic);
    // Only the active deterministic mode needs a per-slot counter.
    EP128EMU_INLINE void tick(unsigned frequency) {
      if (enabled_ && deterministic_ && (regs_[1] & 0x80) && frequency) {
        clockPhase_ += 100U;
        if (clockPhase_ >= frequency) {
          clockPhase_ -= frequency;
          advance(1U);
        }
      }
    }
    void save(Ep128Emu::File::Buffer& b) const;
    void load(Ep128Emu::File::Buffer& b);
    void flushBattery() { saveBattery(); }
    void flushWhenDue() { if (dirty_ && !deterministic_ && batteryFlushTimer_.getRealTime() >= 0.5) saveBattery(); }
    void discard();
  };
}
#endif
