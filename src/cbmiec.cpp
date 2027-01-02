#include "cbmiec.hpp"
#include "system.hpp"
#include "../third_party/plus4emu-iec/src/vc1541.hpp"
#include "../third_party/plus4emu-iec/src/disasm1541.hpp"
#include <algorithm>
#include <cstdlib>
#include "../gui/c15_sha256.hpp"
#include <array>
#include <cstdio>
#include <stdexcept>
#include <sys/stat.h>
#ifdef WIN32
#  include <io.h>
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <sys/file.h>
#  include <unistd.h>
#endif

#include "cbmprinter.hpp"

namespace Ep128 {
  namespace {
    const uint64_t microsecond = uint64_t(1) << 32;
    const uint64_t idleMinimum = 200 * microsecond;
    const uint64_t holdMinimum = 60 * microsecond;
    // IEC talker bit setup minimum (Commodore PRG serial bus timing).
    const uint64_t setupMinimum = 20 * microsecond;
    struct ImageIdentity {
      uint64_t volume, file;
      bool valid;
      ImageIdentity():volume(0),file(0),valid(false) {}
      explicit ImageIdentity(std::FILE* f):volume(0),file(0),valid(false) {
#ifdef WIN32
        BY_HANDLE_FILE_INFORMATION info;
        HANDLE h=(HANDLE)_get_osfhandle(_fileno(f));
        if (h==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(h,&info))
          throw std::runtime_error("cannot identify D64 image");
        volume=info.dwVolumeSerialNumber;
        file=(uint64_t(info.nFileIndexHigh)<<32)|info.nFileIndexLow;
#else
        struct stat st;
        if (fstat(fileno(f),&st)!=0)
          throw std::runtime_error("cannot identify D64 image");
        volume=uint64_t(st.st_dev); file=uint64_t(st.st_ino);
#endif
        valid=true;
      }
      bool same(const ImageIdentity& x) const {
        return valid && x.valid && volume==x.volume && file==x.file;
      }
    };
    struct CloseFile {
      void operator()(std::FILE *f) const { if (f) std::fclose(f); }
    };
  }
  struct CbmIEC::Impl {
    struct Unit {
      // ROM backing must outlive the 1541's biased pointer.
      std::array<uint8_t,65536> rom;
      Plus4::VC1541 drive;
      ImageIdentity image;
      Unit(Plus4::SerialBus& bus, unsigned unit, const uint8_t *r, size_t n)
        : rom(), drive(bus,int(unit)) {
        std::copy(r,r+n,rom.begin()+0xc000);
        drive.setROMImage(2,rom.data()+0xc000);
        drive.reset();
        const std::string hash=Ep128EmuC15SHA256::hex(std::vector<uint8_t>(r,r+n));
        drive.enableIdleOptimization(!std::getenv("EP128EMU_CBM_IDLE_REFERENCE") &&
          (hash=="d1d45afb46fd4e2b48d93ca367b889d75654a3b7acf73044e51f6d880c09369e" ||
           hash=="326c289c38753323d7e8167897447cf61ef35189d82eb8d75210ece949adda7c"));
      }
    };
    Plus4::SerialBus bus;
    std::array<std::unique_ptr<Unit>,4> units;
    CbmPrinter printer;
    uint64_t slotTime, idleAge, holdRemaining, corrections;
    uint64_t setupRemaining, clockHold;
    bool hostClock, hostData, resetHeld, compatibility, counted, flushing;
    unsigned quietRounds;
    explicit Impl(unsigned hz)
      : bus(), units(), printer(bus), slotTime(0), idleAge(0), holdRemaining(0),
        corrections(0), setupRemaining(0), clockHold(0), hostClock(true), hostData(true), resetHeld(false),
        compatibility(false), counted(false), flushing(false), quietRounds(0) {
      setFrequency(hz); bus.setBeforeChange(&beforeBusChange,this);
    }
    ~Impl() { barrier(); bus.setBeforeChange(0,0); }
    static void beforeBusChange(void* self) { static_cast<Impl*>(self)->barrier(); }
    void restartQuiet() {
      const uint64_t delta=slotTime>>1;
      quietRounds=delta?unsigned((15000*microsecond+delta-1)/delta):0;
    }
    void barrier() {
      if (flushing) throw std::logic_error("unexpected IEC change during idle reconciliation");
      flushing=true;
      for (auto& u:units) if (u) u->drive.flushIdle();
      flushing=false; restartQuiet();
    }
    bool rawRound() {
      if (quietRounds) { --quietRounds; return true; }
      return !bus.idleBusPattern();
    }
    static size_t index(unsigned unit) {
      if (unit < 8 || unit > 11) throw std::invalid_argument("1541 unit must be 8–11");
      return unit-8;
    }
    Plus4::VC1541& at(unsigned unit) const {
      const auto& u=units[index(unit)];
      if (!u) throw std::runtime_error("1541 drive is disabled");
      return u->drive;
    }
    void mount(Unit& target,unsigned unit,const char *name,bool readOnly);
    void setFrequency(unsigned hz) {
      if (hz < 1000 || hz > 100000000)
        throw std::invalid_argument("invalid IEC slot frequency");
      barrier();
      slotTime = (1000000 * microsecond) / hz;
      // Use the same even Q32 interval for both half-callbacks.
      slotTime &= ~uint64_t(1);
      bus.timesliceLength = int64_t(slotTime); restartQuiet();
    }
    void apply() {
      bus.setCLKAndDATA(0,hostClock && !clockHold,hostData && !holdRemaining);
      if (!bus.getCLK() || !bus.getDATA() || !bus.getATN()) idleAge=0;
    }
    void cancel() { holdRemaining=0; counted=false; apply(); }
  };
  CbmIEC::CbmIEC(unsigned hz) : p(new Impl(hz)) {}
  CbmIEC::CbmIEC(const uint8_t *rom,size_t size,unsigned hz)
    : p(new Impl(hz)) { attachDrive(8,rom,size); }
  CbmIEC::~CbmIEC() {}
  void CbmIEC::debugSetCallback(unsigned unit,DebugCallback cb,void* value) {
    p->at(unit).setBreakPointCallback(cb,value);
  }
  CbmIEC::DebugRegisters CbmIEC::debugRegisters(unsigned unit) const {
    Plus4::M7501Registers r; p->at(unit).debugGetRegisters(r);
    DebugRegisters out;out.pc=r.reg_PC;out.a=r.reg_AC;out.x=r.reg_XR;
    out.y=r.reg_YR;out.sp=r.reg_SP;out.p=r.reg_SR;return out;
  }
  uint8_t CbmIEC::debugRead(unsigned unit,uint16_t address) const {
    return p->at(unit).readMemoryDebug(address);
  }
  bool CbmIEC::debugWriteRAM(unsigned unit,uint16_t address,uint8_t value) {
    if(address>=0x0800) return false;
    p->at(unit).writeMemoryDebug(address,value);return true;
  }
  uint16_t CbmIEC::debugDisassemble(unsigned unit,uint16_t address,std::string& line) const {
    return uint16_t(Plus4::M7501Disassembler::disassembleInstruction(line,p->at(unit),address,true));
  }
  void CbmIEC::debugStepMode(unsigned unit,int mode) {
    if(mode!=0 && mode!=1) throw std::invalid_argument("1541 debug step mode");
    p->at(unit).debugSetSingleStep(mode);
  }
  void CbmIEC::debugSetBreakpoint(unsigned unit,int type,uint16_t address,int priority) {
    if(type<1 || type>7 || priority < -1 || priority > 3)
      throw std::invalid_argument("1541 breakpoint type or priority");
    p->at(unit).debugSetBreakPoint(type,address,priority);
  }
  void CbmIEC::debugClear(unsigned unit) {
    auto& d=p->at(unit);
    d.debugSetSingleStep(0);d.debugClearBreakPoints();d.setBreakPointCallback(nullptr,nullptr);
  }

  void CbmIEC::setSlotFrequency(unsigned hz) { p->setFrequency(hz); }
  void CbmIEC::setEOICompatibility(bool enabled) {
    p->compatibility=enabled;
    if (!enabled) {
      const bool clockWasHeld = p->clockHold != 0;
      p->setupRemaining=0; p->clockHold=0; p->cancel();
      if (clockWasHeld) p->printer.pins();
    }
  }
  void CbmIEC::setHostLines(bool clk,bool data) {
    Impl& i=*p;
    if (i.compatibility && !i.resetHeld && i.bus.getATN() &&
        i.bus.getCLK() && i.bus.getDATA() && i.hostClock && i.hostData &&
        clk && !data && i.idleAge>=idleMinimum) {
      i.holdRemaining=holdMinimum;
      i.counted=false;
    }
    if (!clk) { i.holdRemaining=0; i.counted=false; }
    if (i.holdRemaining && data && !i.hostData && !i.counted) {
      ++i.corrections; i.counted=true;
    }
    // Original CBM-MFT may raise CLK too soon after asserting a zero bit.
    // Stretch only that host-driven edge, never synthesize DATA or an ACK.
    // Raw compatibility OFF remains unchanged.
    if (i.compatibility && !i.resetHeld && i.bus.getATN()) {
      if (!clk && !i.hostClock && !data && i.hostData)
        i.setupRemaining=setupMinimum;
      if (data) i.setupRemaining=0;
      if (!clk || data) i.clockHold=0;
      if (clk && !i.hostClock && !data && !i.hostData && i.setupRemaining)
        i.clockHold=i.setupRemaining;
    }
    i.hostClock=clk; i.hostData=data; i.apply(); i.printer.pins();
  }
  void CbmIEC::setAttention(bool high) {
    Impl& i=*p;
    if (bool(i.bus.getATN())==high) return;
    if (!high) i.cancel();
    i.bus.setATN(high);
    i.setupRemaining=0;
    if (i.clockHold) { i.clockHold=0; i.apply(); }
    i.printer.pins();
    if (!high) i.idleAge=0;
    if (!i.resetHeld)
      for (auto& u:i.units) if (u) u->drive.atnStateChangeCallback(high);
  }
  void CbmIEC::setReset(bool asserted) {
    Impl& i=*p;
    if (i.resetHeld==asserted) return;
    i.barrier(); i.resetHeld=asserted;
    i.setupRemaining=0; i.clockHold=0; i.cancel(); i.idleAge=0;
    i.printer.reset(asserted);
    for (unsigned n=8;n<=11;++n) {
      auto& u=i.units[n-8];
      if (!u) continue;
      u->drive.reset();
      if (asserted) i.bus.removeDevice(n);
      else u->drive.atnStateChangeCallback(bool(i.bus.getATN()));
    }
  }
  void CbmIEC::advanceSlot() {
    Impl& i=*p;
    if (!i.resetHeld) {
      // Each drive observes the same bus half-slot before the next round.
      for (unsigned half=0;half<2;++half) {
        const bool raw=i.rawRound();
        for (auto& u:i.units) if (u) {
          if (raw || i.quietRounds) {
            auto cb=u->drive.getHighAccuracyProcessCallback();
            cb(u->drive.getProcessCallbackUserData());
          } else u->drive.processIdleHalf();
        }
      }
    }
    if (i.bus.getATN() && i.bus.getCLK() && i.bus.getDATA() && !i.resetHeld)
      i.idleAge=std::min(idleMinimum,i.idleAge+i.slotTime);
    else i.idleAge=0;
    i.printer.tick(i.slotTime);
    if (i.setupRemaining)
      i.setupRemaining=i.slotTime>=i.setupRemaining?0:i.setupRemaining-i.slotTime;
    if (i.clockHold) {
      if (i.slotTime>=i.clockHold) { i.clockHold=0; i.apply(); i.printer.pins(); }
      else i.clockHold-=i.slotTime;
    }
    if (i.holdRemaining) {
      if (i.slotTime>=i.holdRemaining) i.cancel();
      else i.holdRemaining-=i.slotTime;
    }
  }
  bool CbmIEC::needsClock() const {
    const Impl& i=*p;
    for (const auto& u:i.units) if (u) return true;
    if (i.printer.needsClock()) return true;
    // With no devices, only finite compatibility timers and idle-age ramp
    // can change on an emulated slot. Low/reset bus has age zero.
    return i.holdRemaining || i.clockHold || i.setupRemaining ||
        (!i.resetHeld && i.bus.getATN() && i.bus.getCLK() &&
         i.bus.getDATA() && i.idleAge<idleMinimum);
  }
  void CbmIEC::configurePrinter(PrinterSink sink,void* owner) {
    p->barrier();
    p->printer.configure(sink,owner,p->resetHeld);
  }
  bool CbmIEC::printerEnabled() const { return p->printer.enabled; }
  bool CbmIEC::clockHigh() const { return bool(p->bus.getCLK()); }
  bool CbmIEC::dataHigh() const { return bool(p->bus.getDATA()); }
  bool CbmIEC::attentionHigh() const { return bool(p->bus.getATN()); }
  bool CbmIEC::resetAsserted() const { return p->resetHeld; }
  void CbmIEC::Impl::mount(Unit& target,unsigned unit,const char *name,bool readOnly) {
    Plus4::VC1541& drive=target.drive;
    if (!name || !*name) throw std::invalid_argument("missing D64 path");
    std::unique_ptr<std::FILE,CloseFile> f(Ep128Emu::fileOpen(name,readOnly?"rb":"r+b"));
    if (!f) throw std::runtime_error("cannot open D64 image");
    const ImageIdentity identity(f.get());
    for (unsigned n=8;n<=11;++n) {
      const auto& u=units[n-8];
      if (n!=unit && u && u->drive.haveDisk() && u->image.same(identity))
        throw std::runtime_error("D64 already mounted in another CBM drive");
    }
    if (!readOnly) {
      // Retain the cooperative lock for the entire FILE lifetime.
#ifdef WIN32
      struct _stat st;
      if (_fstat(_fileno(f.get()),&st)!=0 || (st.st_mode&_S_IFMT)!=_S_IFREG)
        throw std::runtime_error("writable D64 must be a regular file");
      OVERLAPPED ov = {0};
      HANDLE h = (HANDLE)_get_osfhandle(_fileno(f.get()));
      if (h==INVALID_HANDLE_VALUE ||
          !LockFileEx(h,LOCKFILE_EXCLUSIVE_LOCK|LOCKFILE_FAIL_IMMEDIATELY,
                      0,174848,0,&ov))
        throw std::runtime_error("D64 is already in use");
#else
      struct stat st;
      if (fstat(fileno(f.get()),&st)!=0 || !S_ISREG(st.st_mode))
        throw std::runtime_error("writable D64 must be a regular file");
      if (flock(fileno(f.get()),LOCK_EX|LOCK_NB)!=0)
        throw std::runtime_error("D64 is already in use");
#endif
      if (std::setvbuf(f.get(),0,_IONBF,0)!=0)
        throw std::runtime_error("cannot configure writable D64 stream");
    }
    if (std::fseek(f.get(),0,SEEK_END)!=0) throw std::runtime_error("cannot seek D64 image");
    long size=std::ftell(f.get());
    bool valid=false;
    for (long n=683;n<=802;n+=17)
      if (size==n*256 || size==n*257) { valid=true; break; }
    if (!readOnly && size!=174848)
      throw std::runtime_error("writable D64 requires a plain 35-track image");
    if (!valid || std::fseek(f.get(),0,SEEK_SET)!=0)
      throw std::runtime_error("invalid D64 image geometry");
    // Upstream accepts ownership after its own seek/geometry validation.
    // On a pre-acceptance exception the temporary FILE owner closes it.
    try { drive.setDiskImageFile(f.get(),readOnly); }
    catch (...) {
      if (!drive.haveDisk()) target.image=ImageIdentity();
      throw;
    }
    f.release();
    target.image=identity;
  }
  void CbmIEC::attachDrive(unsigned unit,const uint8_t* rom,size_t size,
                            const char* disk,bool readOnly) {
    auto& slot=p->units[Impl::index(unit)];
    if (slot) throw std::runtime_error("1541 drive already enabled");
    if (!rom || size!=16384) throw std::invalid_argument("1541 ROM must be 16 KiB");
    p->barrier();
    std::unique_ptr<Impl::Unit> candidate;
    try {
      candidate.reset(new Impl::Unit(p->bus,unit,rom,size));
      if (disk && *disk) p->mount(*candidate,unit,disk,readOnly);
      if (!p->resetHeld) candidate->drive.atnStateChangeCallback(bool(p->bus.getATN()));
    } catch (...) { p->bus.removeDevice(unit); throw; }
    slot=std::move(candidate);
    p->idleAge=0;
  }
  void CbmIEC::detachDrive(unsigned unit) {
    auto& slot=p->units[Impl::index(unit)];
    if (!slot) return;
    p->barrier();
    if (!slot->drive.syncDiskImage()) throw std::runtime_error("D64 write/sync failed; restore access and retry");
    slot.reset(); p->bus.removeDevice(unit); p->idleAge=0;
  }
  bool CbmIEC::driveEnabled(unsigned unit) const { return bool(p->units[Impl::index(unit)]); }
  void CbmIEC::mountReadOnly(const char *name,unsigned unit) { mountDisk(name,true,unit); }
  void CbmIEC::mountWritable(const char *name,unsigned unit) { mountDisk(name,false,unit); }
  void CbmIEC::mountDisk(const char *name,bool readOnly,unsigned unit) {
    (void)p->at(unit);
    p->barrier();
    p->mount(*p->units[Impl::index(unit)],unit,name,readOnly);
  }
  void CbmIEC::eject(unsigned unit) {
    if (driveEnabled(unit)) {
      p->barrier();
      p->at(unit).setDiskImageFile(0,true);
      p->units[Impl::index(unit)]->image=ImageIdentity();
    }
  }
  bool CbmIEC::syncDisk() {
    p->barrier();
    bool ok=true; for (auto& u:p->units) if (u && !u->drive.syncDiskImage()) ok=false;
    return ok;
  }
  bool CbmIEC::diskWritebackFailed() const {
    for (const auto& u:p->units) if (u && u->drive.diskWritebackFailed()) return true;
    return false;
  }
  bool CbmIEC::diskReadOnly(unsigned unit) const { return !driveEnabled(unit) || p->at(unit).diskReadOnly(); }
  bool CbmIEC::haveDisk(unsigned unit) const { return driveEnabled(unit) && p->at(unit).haveDisk(); }
  uint8_t CbmIEC::ledState(unsigned unit) const { return driveEnabled(unit) ? p->at(unit).getLEDState() : 0; }
  uint16_t CbmIEC::headPosition(unsigned unit) const { return driveEnabled(unit) ? p->at(unit).getHeadPosition() : 0xffff; }
  uint16_t CbmIEC::drivePC(unsigned unit) const {
    if (!driveEnabled(unit)) return 0xffff;
    return p->at(unit).observedPC();
  }
  uint64_t CbmIEC::eoiCorrections() const { return p->corrections; }
}
