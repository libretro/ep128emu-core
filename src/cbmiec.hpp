#ifndef EP128EMU_CBMIEC_HPP
#define EP128EMU_CBMIEC_HPP
#include <cstddef>
#include <cstdint>
#include <memory>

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
    uint64_t eoiCorrections() const;
  };
}
#endif
