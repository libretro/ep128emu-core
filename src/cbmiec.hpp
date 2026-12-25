#ifndef EP128EMU_CBMIEC_HPP
#define EP128EMU_CBMIEC_HPP
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace Ep128 {
  // Host-neutral IEC bus with optional hardware-level 1541 units 8–11.
  // Caller owns the emulation clock and the host-side port multiplexer.
  class CbmIEC {
    struct Impl;
    std::unique_ptr<Impl> p;
    void mountDisk(const char *fileName, bool readOnly, unsigned unit);
  public:
    explicit CbmIEC(unsigned slotFrequency);
    CbmIEC(const uint8_t *rom, size_t romSize, unsigned slotFrequency);
    void attachDrive(unsigned unit, const uint8_t *rom, size_t romSize,
                     const char *disk = 0, bool readOnly = true);
    void detachDrive(unsigned unit);
    bool driveEnabled(unsigned unit) const;
    typedef bool (*PrinterSink)(void*,uint16_t);
    void configurePrinter(PrinterSink sink,void* owner);
    bool printerEnabled() const;
    ~CbmIEC();
    CbmIEC(const CbmIEC&) = delete;
    CbmIEC& operator=(const CbmIEC&) = delete;
    void setSlotFrequency(unsigned hz);
    void setEOICompatibility(bool enabled);
    void setHostLines(bool clockHigh, bool dataHigh);
    void setAttention(bool high);
    void setReset(bool asserted);
    void advanceSlot();
    bool needsClock() const;
    bool clockHigh() const;
    bool dataHigh() const;
    bool attentionHigh() const;
    bool resetAsserted() const;
    void mountReadOnly(const char *fileName, unsigned unit = 8);
    void mountWritable(const char *fileName, unsigned unit = 8);
    bool syncDisk();
    bool diskWritebackFailed() const;
    bool diskReadOnly(unsigned unit = 8) const;
    void eject(unsigned unit = 8);
    bool haveDisk(unsigned unit = 8) const;
    uint8_t ledState(unsigned unit = 8) const;
    uint16_t headPosition(unsigned unit = 8) const;
    uint16_t drivePC(unsigned unit = 8) const;
    // Debug APIs require an externally stopped VM or the synchronous 1541
    // breakpoint callback. No drive or CPU pointer escapes.
    struct DebugRegisters { uint16_t pc; uint8_t a,x,y,sp,p; };
    typedef void (*DebugCallback)(void*,int,int,uint16_t,uint8_t);
    void debugSetCallback(unsigned unit, DebugCallback cb, void* value);
    DebugRegisters debugRegisters(unsigned unit) const;
    uint8_t debugRead(unsigned unit,uint16_t address) const;
    bool debugWriteRAM(unsigned unit,uint16_t address,uint8_t value);
    uint16_t debugDisassemble(unsigned unit,uint16_t address,std::string& line) const;
    void debugStepMode(unsigned unit,int mode);
    void debugSetBreakpoint(unsigned unit,int type,uint16_t address,int priority);
    void debugClear(unsigned unit);
    uint64_t eoiCorrections() const;
  };
}
#endif
