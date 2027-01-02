
// ep128emu -- portable Enterprise 128 emulator
// Copyright (C) 2003-2017 Istvan Varga <istvanv@users.sourceforge.net>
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

#ifndef EP128EMU_EP128VM_HPP
#define EP128EMU_EP128VM_HPP

#include "ep128emu.hpp"
#include "z80/z80.hpp"
#include "memory.hpp"
#include "ioports.hpp"
#include "dave.hpp"
#include "nick.hpp"
#include "display.hpp"
#include "snd_conv.hpp"
#include "soundio.hpp"
#include "vm.hpp"
#include "demo_series.hpp"
#include "ep_fdd.hpp"
#include "wd177x.hpp"
#include "floppy_step_sound.hpp"
#include "tape_relay_sound.hpp"
#ifdef ENABLE_MIDI_PORT
#  include "midi_input.hpp"
#endif
#ifndef EP128EMU_LIBRETRO_CORE
#include "cbmiec.hpp"
#endif
#ifdef ENABLE_A02_2DFX
#  include "twodfx_device.hpp"
#endif
#ifdef ENABLE_SDEXT
#  include "sdext.hpp"
#endif
#ifdef ENABLE_RESID
#  include "resid/sid.hpp"
#endif

#include <map>
#include <deque>
#include <atomic>
#include <mutex>

namespace Ep128Emu {
  class VideoCapture;
}

namespace Ep128 {

  class IDEInterface;

  class Ep128VM : public Ep128Emu::VirtualMachine {
   private:
    class Z80_ : public Z80 {
     private:
      Ep128VM&  vm;
      std::map< uint8_t, std::FILE * >  fileChannels;
      bool      defaultDeviceIsFILE;
     public:
      Z80_(Ep128VM& vm_);
      virtual ~Z80_();
     protected:
      virtual EP128EMU_REGPARM1 void executeInterrupt();
      virtual EP128EMU_REGPARM2 uint8_t readMemory(uint16_t addr);
      virtual EP128EMU_REGPARM2 uint16_t readMemoryWord(uint16_t addr);
      virtual EP128EMU_REGPARM1 uint8_t readOpcodeFirstByte();
      virtual EP128EMU_REGPARM2
          uint8_t readOpcodeSecondByte(const bool *invalidOpcodeTable =
                                           (bool *) 0);
      virtual EP128EMU_REGPARM2 uint8_t readOpcodeByte(int offset);
      virtual EP128EMU_REGPARM2 uint16_t readOpcodeWord(int offset);
      virtual EP128EMU_REGPARM3 void writeMemory(uint16_t addr, uint8_t value);
      virtual EP128EMU_REGPARM3 void writeMemoryWord(uint16_t addr,
                                                     uint16_t value);
      virtual EP128EMU_REGPARM2 void pushWord(uint16_t value);
      virtual EP128EMU_REGPARM3 void doOut(uint16_t addr, uint8_t value);
      virtual EP128EMU_REGPARM2 uint8_t doIn(uint16_t addr);
      virtual EP128EMU_REGPARM1 void updateCycle();
      virtual EP128EMU_REGPARM2 void updateCycles(int cycles);
      virtual EP128EMU_REGPARM1 void tapePatch();
     private:
      uint8_t readUserMemory(uint16_t addr);
      void writeUserMemory(uint16_t addr, uint8_t value);
     public:
      void closeAllFiles();
      bool hasOpenFiles() const { return !fileChannels.empty(); }
      bool getDefaultDeviceIsFILE() const { return defaultDeviceIsFILE; }
      void setDefaultDeviceIsFILE(bool isFILE)
      {
        defaultDeviceIsFILE = isFILE;
      }
    };
    class Memory_ : public Memory {
     private:
      Ep128VM&  vm;
     public:
      Memory_(Ep128VM& vm_);
      virtual ~Memory_();
     protected:
      virtual void breakPointCallback(bool isWrite,
                                      uint16_t addr, uint8_t value);
    };
    class IOPorts_ : public IOPorts {
     private:
      Ep128VM&  vm;
     public:
      IOPorts_(Ep128VM& vm_);
      virtual ~IOPorts_();
     protected:
      virtual void breakPointCallback(bool isWrite,
                                      uint16_t addr, uint8_t value);
    };
    class Dave_ : public Dave {
     private:
      Ep128VM&  vm;
     public:
      Dave_(Ep128VM& vm_);
      virtual ~Dave_();
     protected:
      virtual void setMemoryPage(uint8_t page, uint8_t segment);
      virtual void setMemoryWaitMode(int mode);
      virtual void setRemote1State(int state);
      virtual void setRemote2State(int state);
      virtual void interruptRequest();
      virtual void clearInterruptRequest();
    };
    class Nick_ : public Nick {
     private:
      Ep128VM&  vm;
     public:
      Nick_(Ep128VM& vm_);
      virtual ~Nick_();
     protected:
      virtual void irqStateChange(bool newState);
      virtual void drawLine(const uint8_t *buf, size_t nBytes);
      virtual void vsyncStateChange(bool newState, unsigned int currentSlot_);
    };
    // ----------------
    Z80_      z80;
    Memory_   memory;
    IOPorts_  ioPorts;
    Dave_     dave;
    Nick_     nick;
    uint8_t   pageTable[4];
    uint32_t  nickCyclesRemainingL;     // in 2^-32 NICK cycle units
    int32_t   nickCyclesRemainingH;
    int64_t   cpuCyclesPerNickCycle;    // in 2^-32 Z80 cycle units
    int64_t   cpuCyclesRemaining;       // in 2^-32 Z80 cycle units
    int64_t   daveCyclesPerNickCycle;   // in 2^-32 DAVE cycle units
    int64_t   daveCyclesRemaining;      // in 2^-32 DAVE cycle units
    int64_t   memoryWaitCycles_M1;      // in 2^-32 Z80 cycle units
    int64_t   memoryWaitCycles;         // in 2^-32 Z80 cycle units
    uint8_t   memoryWaitMode;           // set on write to port 0xBF
    bool      memoryTimingEnabled;
    // 0: normal mode, 1: single step, 2: step over, 3: trace
    uint8_t   singleStepMode;
    int32_t   singleStepModeNextAddr;
    bool      tapeCallbackFlag;
    // Host-side motor inertia, counted in source tape samples.
    // Preserved by rewind, not the public snapshot format.
    uint32_t  tapeMotorSpinUpDelayMs;
    uint32_t  tapeSpinUpSamplesRemaining;
    bool      tapeSpinUpRewindRestored;
    // True when a real DAVE REM edge already armed the countdown this run.
    bool      tapeSpinUpRemoteArmed;
    // Sound-only REM debounce; the emulated motor remains electrically immediate.

    uint32_t  tapeRelayReleaseDelayMs;
    uint32_t  tapeRelayPendingNickCycles;
    uint32_t  tapeRelayEngagementCount;
    uint32_t  tapeMotorClickCount; // host-session only; not serialized
    Ep128Emu::TapeRelaySound tapeQuietRelaySound;
    bool      tapeRelaySoundArmed;
    // bit 0: 1 if remote 1 is on
    // bit 1: 1 if remote 2 is on
    uint8_t   remoteControlState;
    // Portable Centronics-style printer; the guest writer never performs host I/O.
    uint8_t   printerDataLatch;
    bool      printerStrobeActive;
    bool      printerCaptureEnabled;
    bool      printerDeviceConnected;
    std::deque<uint8_t> printerOutputQueue;
    uint64_t  printerOverflowCount;
    // Raw IEC unit-4 output belongs to the VM, not the parallel printer
    // or a mounted drive. Remains available after IEC detach/reset.
    mutable std::mutex cbmPrinterMutex;
    std::vector<uint16_t> cbmPrinterOutputQueue;
    std::atomic<bool> cbmPrinterDrainPending;
    uint64_t cbmPrinterOverflowCount = 0;
    static bool cbmPrinterSink(void*,uint16_t);
#ifndef EP128EMU_LIBRETRO_CORE
    std::unique_ptr<CbmIEC> cbmIEC;
#endif
    bool cbmIECClockRegistered = false;
    void setCbmIECClock(bool enabled);
    void wakeCbmIECClock();
#ifndef EP128EMU_LIBRETRO_CORE
    void activateCbmMFT(std::unique_ptr<CbmIEC> candidate, bool eoiCompatibility);
#endif
    uint32_t cbmColdResetEpoch = 0U;
    std::unique_ptr<std::FILE, int(*)(std::FILE*)> cbmQuickLoadFile;
    uint8_t cbmQuickLoadState = 0U;
    uint8_t cbmQuickLoadFileState = 0U;
    bool cbmQuickLoadUsingTape = false;
    uint64_t cbmQuickLoadTapeVerifiedUS = 0U;
    uint32_t cbmQuickLoadGeneration = 0U;
    int cbmQuickLoadChannel = -1;
    size_t cbmQuickLoadKeyIndex = 0U;
    bool cbmQuickLoadKeyDown = false;
    uint64_t cbmQuickLoadElapsed = 0U;
    uint16_t cbmQuickLoadResetVector = 0U;
    // Host-only, bounded observation of the owned native EXOS load.
    enum CbmLoadObserveStage {
      ObserveOpen, ObserveModule, ObserveEnd, ObserveClose,
      ObserveComplete, ObserveFailed
    };
    uint8_t cbmLoadObserveStage = ObserveOpen;
    uint8_t cbmLoadObserveFunction = 0U;
    uint8_t cbmLoadObserveChannel = 0U;
    uint8_t cbmLoadObserveSegment = 0U;
    uint16_t cbmLoadObservePC = 0U;
    uint16_t cbmLoadObserveSP = 0U;
    static void cbmQuickLoadOpcode(void *, uint16_t);
    void observeCbmQuickLoadOpcode(uint16_t);
    void finishCbmQuickLoad(uint8_t state);
    void advanceCbmQuickLoad(size_t microseconds);
    uint8_t cbmNativeSelectUnit = 0U;
    uint8_t cbmNativeSelectIndex = 0U;
    bool cbmNativeSelectDown = false;
    uint64_t cbmNativeSelectElapsed = 0U;
    uint8_t cbmNativeSelectKey() const;
    void advanceCbmNativeSelect(size_t microseconds);
    uint8_t defaultDeviceCommandKind = 0U;
    uint8_t defaultDeviceCommandIndex = 0U;
    bool defaultDeviceCommandDown = false;
    bool defaultDeviceCommandStarted = false;
    bool defaultDeviceCommandCheckEditor = false;
    uint64_t defaultDeviceCommandElapsed = 0U;
    uint64_t defaultDeviceCommandWait = 0U;
    uint8_t defaultDeviceCommandKey() const;
    void setDefaultDeviceCommandKey(bool down);
    bool defaultDeviceCommandEditorReady() const;
    void cancelDefaultDeviceCommand();
    void advanceDefaultDeviceCommand(size_t microseconds);
    static void cbmIECSlotCallback(void *userData);
    void clearCbmMouseOwner();
    static const size_t printerQueueLimit = 65536U;
    uint32_t  soundOutputSignal;
    uint32_t  externalDACOutput;
    bool      speakerDisabled;
    Ep128Emu::File  *demoFile;
    Ep128Emu::File  *demoRecordPendingFile;
    bool seriesRecording, seriesPlayback, seriesInternal, seriesOverwrite, seriesReplacePending;
    bool demoPartMode, demoPartEnded, demoPartDefaultFILE, demoPartFileIOEnabled;
    std::string seriesPath;
    std::unique_ptr<Ep128Emu::File> seriesPart;
    std::vector<Ep128Emu::DemoSeriesEntry> seriesEntries;
    size_t seriesPlayIndex;
    unsigned int seriesPartNumber;
    uint64_t seriesStartFrame, seriesPartTicks;
    // contains demo data, which is the emulator version number as a 32-bit
    // integer ((MAJOR << 16) + (MINOR << 8) + PATCHLEVEL), followed by a
    // sequence of events in the following format:
    //   uint64_t   deltaTime   (in NICK cycles, stored as MSB first dynamic
    //                          length (1 to 8 bytes) value)
    //   uint8_t    eventType   (currently allowed values are 0 for end of
    //                          demo (zero data bytes), 1 for key press,
    //                          2 for key release, and 3 for mouse event)
    //   uint8_t    dataLength  number of event data bytes
    //   ...        eventData   (dataLength bytes)
    // the event data for event types 1 and 2 is the key code with a length of
    // one byte:
    //   uint8_t    keyCode     key code in the range 0 to 127
    Ep128Emu::File::Buffer  demoBuffer;
    // true while recording a demo
    bool      isRecordingDemo;
    // true while playing a demo
    bool      isPlayingDemo;
    // true after loading a snapshot; if not playing a demo as well, the
    // keyboard state will be cleared
    bool      snapshotLoadFlag;
    // true only while VMThread restores an in-memory rewind state; this
    // suppresses normal snapshot-load external I/O side effects.
    bool      rewindRestoreMode;
    bool      rewindRenderMode;
    bool      basicHostCommandsEnabled = false;
    bool      basicHostFastSpeed = false;
    bool      issue7HostFastSpeed = false;
    bool      issue7ClockEnabled = false;
    size_t    configuredCPUFrequency = 4000000;
    static uint8_t issue7ClockRead(void*, uint16_t);
    static void issue7ClockWrite(void*, uint16_t, uint8_t);
    void configureIssue7ClockPort(bool enabled);
    static uint8_t turboExdosRead(void*, uint16_t);
    static void turboExdosWrite(void*, uint16_t, uint8_t);
    void configureTurboExdosPort(bool enabled);
    void changeCPUClock(size_t frequency);
    void updateCPUTimingParameters();
    uint64_t  basicHostROMRevision = uint64_t(-1);
    uint8_t   basicHostROMSegment = 0;
    uint8_t   basicHostROMProfile = 0;
    static void basicHostOpcode(void *user, uint16_t addr);
    void observeBasicHostOpcode(uint16_t addr);
    uint64_t  rewindHostIOEpoch;
    bool      rewindAuxMediaMounted[5];  // 4 IDE, 1 SDExt
    // used for counting time between demo events (in NICK cycles)
    uint64_t  demoTimeCnt;
    // floppy drives
    Ep128Emu::WD177x      wd177x;
    bool      fdcTimingCallbackRegistered = false;
    Ep128Emu::FloppyStepSound floppyStepSound;
    inline uint32_t mixMechanicalSound(uint32_t raw) {
      if (!floppyStepSound.active() && !tapeQuietRelaySound.active()) return raw;
      if (rewindRestoreMode || rewindRenderMode || isRecordingDemo || isPlayingDemo) {
        floppyStepSound.clear();tapeQuietRelaySound.clear();return raw;
      }
      if(getIsTemporaryFastLoadActive())tapeQuietRelaySound.clear();
      return tapeQuietRelaySound.mix(floppyStepSound.mix(raw));
    }

    static void fdcTimingCallback(void *userData);
    void syncFdcTimingCallback();

    Ep128Emu::FloppyDrive floppyDrives[4];
    uint8_t   breakPointPriorityThreshold;
    uint8_t   cmosMemoryRegisterSelect;
    bool      spectrumEmulatorEnabled;
    uint8_t   spectrumEmulatorIOPorts[4];
    uint8_t   cmosMemory[64];
    uint8_t   cmosBattery[64];          // host-only, never snapshot/restored
    bool      cmosBatteryDirty[64];
    bool      cmosBatteryPending;
    Ep128Emu::Timer cmosBatteryFlushTimer;
    int64_t   prvRTCTime;
    struct Ep128VMCallback {
      void      (*func)(void *);
      void      *userData;
      Ep128VMCallback *nxt;
    };
    Ep128VMCallback   callbacks[16];
    Ep128VMCallback   *firstCallback;
    Ep128Emu::VideoCapture  *videoCapture;
    uint8_t   externalDACIOPorts[4];
    uint64_t  nickCyclesPerCPUCycleD2;  // in 2^-31 NICK cycle units
    uint32_t  videoMemoryWaitMult;      // (Z80 freq / NICK freq) * 16384
    uint32_t  videoMemoryWaitCycles;    // in 2^-18 NICK cycle units
    uint32_t  videoMemoryWaitCycles_M1; //            -"-
    uint32_t  videoMemoryWaitCycles_IO; //            -"-
    int64_t   tapeSamplesPerNickCycle;
    int64_t   tapeSamplesRemaining;
    size_t    cpuFrequency;             // defaults to 4000000 Hz
    size_t    daveFrequency;            // defaults to 500000 Hz
    size_t    nickFrequency;            // defaults to 889846 Hz
    int       waitCycleCnt;             // 1 for Z80 <= 5000000 Hz, 2 otherwise
    int       videoMemoryLatency;       // in picoseconds
    int       videoMemoryLatency_M1;    //      -"-
    int       videoMemoryLatency_IO;    //      -"-
    IDEInterface  *ideInterface;
    bool      mouseEmulationEnabled;    // cleared on reset, set on RTS toggle
    uint8_t   prvB7PortState;
    uint32_t  mouseTimer;               // NICK slots, counts down from 1500 us
    uint64_t  mouseData;                // data buffer (b60..b63 = next nibble)
    int8_t    mouseDeltaX;
    int8_t    mouseDeltaY;
    uint8_t   mouseButtonState;
    uint8_t   mouseWheelDelta;          // b0..b3: vertical, b4..b7: horizontal
#ifdef ENABLE_A02_2DFX
    Ep128Emu::A02TwoDFX a02Device;
    bool a02DemoStatePresent;
    void      a02UpdateIRQ();
#endif
#ifdef ENABLE_SDEXT
    SDExt     sdext;
    bool      sdRTCClockRegistered;
    static void sdRTCClockCallback(void *userData);
#endif
#ifdef ENABLE_RESID
    SID       *sid;
    bool      sidEnabled;
    uint8_t   sidModel;                 // 0: disabled, 1: 6581, 2: 8580
    uint8_t   sidAddressRegister;
    int32_t   sidOutputAccumulator;
    int32_t   sidVolumeL;
    int32_t   sidVolumeR;
#endif
#ifdef ENABLE_MIDI_PORT
    Ep128Emu::Mutex midiBufferMutex;
    uint8_t   midiBufferReadPos;
    uint8_t   midiBufferWritePos;
    uint8_t   midiDevFlags;
    uint8_t   midiSavedStatus;
    bool      midiAllowSystemMessages;
    Ep128Emu::MIDIInputDecoder midiInputDecoder;
    uint8_t   midiBuffer[256];
#endif
#ifdef ENABLE_SPRITEEXT
    bool      spriteExtEnabled;
    uint8_t   spriteExtModel;           // 0: disabled, 1: TVC256++, 2: 2DFX
#endif
    // ----------------
    void updateTimingParameters();
    void setMemoryWaitTiming();
    inline void updateCPUCycles(int cycles);
    EP128EMU_REGPARM1 void videoMemoryWait();
    EP128EMU_REGPARM1 void videoMemoryWait_M1();
    EP128EMU_REGPARM1 void videoMemoryWait_IO();
    // called from the Z80 emulation to synchronize NICK and DAVE with the CPU
    EP128EMU_REGPARM1 void runDevices();
    static uint8_t davePortReadCallback(void *userData, uint16_t addr);
    static void davePortWriteCallback(void *userData,
                                      uint16_t addr, uint8_t value);
    void writePrinterStrobe(uint8_t value);
    static uint8_t nickPortReadCallback(void *userData, uint16_t addr);
    static void nickPortWriteCallback(void *userData,
                                      uint16_t addr, uint8_t value);
    static uint8_t nickPortDebugReadCallback(void *userData, uint16_t addr);
    static uint8_t exdosPortReadCallback(void *userData, uint16_t addr);
    static void exdosPortWriteCallback(void *userData,
                                       uint16_t addr, uint8_t value);
    static uint8_t exdosPortDebugReadCallback(void *userData, uint16_t addr);
    static uint8_t spectrumEmulatorIOReadCallback(void *userData,
                                                  uint16_t addr);
    static void spectrumEmulatorIOWriteCallback(void *userData,
                                                uint16_t addr, uint8_t value);
    static uint8_t externalDACIOReadCallback(void *userData, uint16_t addr);
    static void externalDACIOWriteCallback(void *userData,
                                           uint16_t addr, uint8_t value);
#ifdef ENABLE_MIDI_PORT
    static uint8_t midiPortReadCallback(void *userData, uint16_t addr);
    static void midiPortWriteCallback(void *userData,
                                      uint16_t addr, uint8_t value);
    static uint8_t midiPortDebugReadCallback(void *userData, uint16_t addr);
#endif
#ifdef ENABLE_A02_2DFX
    static uint8_t a02PortReadCallback(void *, uint16_t);
    static uint8_t a02PortDebugReadCallback(void *, uint16_t);
    static void a02PortWriteCallback(void *, uint16_t, uint8_t);
#endif
    static uint8_t cmosMemoryIOReadCallback(void *userData, uint16_t addr);
    static void cmosMemoryIOWriteCallback(void *userData,
                                          uint16_t addr, uint8_t value);
    static uint8_t ideDriveIOReadCallback(void *userData, uint16_t addr);
    static void ideDriveIOWriteCallback(void *userData,
                                        uint16_t addr, uint8_t value);
    static void mouseRTSWriteCallback(void *userData,
                                      uint16_t addr, uint8_t value);
#ifdef ENABLE_RESID
    static uint8_t sidPortReadCallback(void *userData, uint16_t addr);
    static void sidPortWriteCallback(void *userData,
                                     uint16_t addr, uint8_t value);
    static uint8_t sidPortDebugReadCallback(void *userData, uint16_t addr);
#endif
    static void mouseTimerCallback(void *userData);
    static void tapeCallback(void *userData);
    void onTapeRemoteMotorTransition(bool previouslyOn);
    void onTapeRemoteCommandChange(uint8_t previousRemoteState);
    static void tapeRelayReleaseCallback(void *userData);
    void cancelPendingTapeRelayRelease();
    static void demoPlayCallback(void *userData);
    static void demoRecordCallback(void *userData);
    static void videoCaptureCallback(void *userData);
#ifdef ENABLE_RESID
    static void sidCallback(void *userData);
#endif
    void startDemoRecording(Ep128Emu::File& f);
    void startSeriesPart();
    void finishSeriesPart(bool beforeHostIO = false);
    void serviceDemoSeries();
    void stopDemoPlayback();
#ifdef ENABLE_A02_2DFX
    void a02ConnectPorts();
#endif
    void stopDemoRecording(bool writeFile_);
    uint8_t checkSingleStepModeBreak();
    void spectrumEmulatorNMI_AttrWrite(uint32_t addr, uint8_t value);
    void updateRTC();
    void resetCMOSMemory(bool restoreBattery = true);
    void loadCMOSBattery();
    void saveCMOSBattery();
    void writeCMOSBattery(uint8_t addr, uint8_t value);
    void resetFloppyDrives(bool isColdReset);
    // Set function to be called at every NICK cycle. The functions are called
    // in the order of being registered; up to 16 callbacks can be set.
    void setCallback(void (*func)(void *userData), void *userData_,
                     bool isEnabled);
   public:
    Ep128VM(Ep128Emu::VideoDisplay&, Ep128Emu::AudioOutput&);
    virtual ~Ep128VM();
#ifdef ENABLE_A02_2DFX
    // Experimental read-only frame-clock diagnostic; no guest state/ABI
    // change in the default-off five-platform build.
    uint64_t getA02VideoFrameCount() const { return a02Device.videoFrames(); }
    bool getA02Enabled() const { return a02Device.enabled(); }
    // Read under the VM lock. Reset and legacy snapshots clear this flag.
    bool hasA02SnapshotState() const { return a02DemoStatePresent; }
    bool getA02GuestBusTouched() const { return a02Device.guestBusTouched(); }
    bool getA02EngineActive() const { return a02Device.engineActive(); }
    uint8_t getA02StatusSnapshot() const { return a02Device.statusSnapshot(); }
    void setA02Enabled(bool enabled);
    bool getA02Model122() const { return a02Device.newer(); }
    void setA02Model122(bool newer);
    void setA02ShowSprites(bool show) { a02Device.setShowSprites(show); }
    bool getA02ShowSprites() const { return a02Device.showSprites(); }
    void setA02ShowLayer(unsigned layer, bool show) { a02Device.setShowLayer(layer, show); }
    bool getA02ShowLayer(unsigned layer) const { return a02Device.showLayer(layer); }
    // Called by the validated file loader; no guest cycles or port writes.
    void restoreA02Snapshot(Ep128Emu::A02TwoDFX *state,
                            uint32_t phaseLow, int32_t phaseHigh);
#endif
    /*!
     * Run emulation for the specified number of microseconds.
     */
    virtual void run(size_t microseconds);
    // Capture can be disabled without disconnecting the virtual printer.
    // Call the drain and option setters only while VMThread is locked.
    void setPrinterCaptureEnabled(bool enabled);
    bool getPrinterCaptureEnabled() const { return printerCaptureEnabled; }
    size_t getPrinterOutputPending() const { return printerOutputQueue.size(); }
    uint64_t getPrinterOverflowCount() const { return printerOverflowCount; }
    void drainPrinterOutput(std::string& data);
    // VMThread lock required for all CBM-MFT controls.
    void enableCbmMFT(const uint8_t *rom, size_t size,
                      const char *disk = 0, bool eoiCompatibility = false,
                      bool diskReadOnly = true);
    struct CbmMFTDriveConfig {
      const uint8_t* rom;
      size_t size;
      const char* disk;
      bool readOnly;
    };
    void enableCbmMFTConfigured(const CbmMFTDriveConfig* drives, bool eoiCompatibility, bool printer = false);
    void setCbmMFTPrinterEnabled(bool enabled);
#ifndef EP128EMU_LIBRETRO_CORE
    bool getCbmMFTPrinterEnabled() const { return cbmIEC && cbmIEC->printerEnabled(); }
#endif
    // Cross-thread notification only; queue bytes use their own short-lived mutex.
    bool hasCbmMFTPrinterPending() const { return cbmPrinterDrainPending.load(std::memory_order_acquire); }
    size_t getCbmMFTPrinterPending() const { std::lock_guard<std::mutex> g(cbmPrinterMutex); return cbmPrinterOutputQueue.size(); }
    uint64_t getCbmMFTPrinterOverflowCount() const { std::lock_guard<std::mutex> g(cbmPrinterMutex); return cbmPrinterOverflowCount; }
    void copyCbmMFTPrinterOutput(std::string& data) const;
    void takeCbmMFTPrinterRecords(std::vector<uint16_t>& empty, uint64_t& overflow);
    void takeCbmMFTPrinterOutput(std::string& empty, uint64_t& overflow);
    bool consumeCbmMFTPrinterOutput(const std::string& prefix);
    void enableCbmMFTBus(bool eoiCompatibility = false);
    void enableCbmMFTDrive(unsigned unit, const uint8_t *rom, size_t size,
                           const char *disk = 0, bool readOnly = true);
    void disableCbmMFTDrive(unsigned unit);
#ifndef EP128EMU_LIBRETRO_CORE
    bool getCbmMFTDriveEnabled(unsigned unit) const { return cbmIEC && cbmIEC->driveEnabled(unit); }
    // Only use under VMThread lock or during a synchronous 1541 break.
    CbmIEC* getCbmIECForDebug() { return cbmIEC.get(); }
#endif
    void disableCbmMFT();
    void mountCbmMFTDisk(const char *disk, unsigned unit = 8);
    // Explicit writable opt-in, after host validation and writer lock.
    void mountCbmMFTDiskWritable(const char *disk, unsigned unit = 8);
    void syncCbmMFTDisk();
#ifndef EP128EMU_LIBRETRO_CORE
    bool getCbmMFTDiskReadOnly(unsigned unit = 8) const
    { return !cbmIEC || cbmIEC->diskReadOnly(unit); }
    void ejectCbmMFTDisk(unsigned unit = 8);
    bool getCbmMFTEnabled() const { return bool(cbmIEC); }
#endif
    int getCbmMFTActiveDrive() const;
    void setCbmMFTActiveDrive(unsigned unit);
    // EXOS default, not the last-used CBM device: 0 = non-CBM default,
    // -1 = no verified driver, 8..11 = selected drive.
    int getCbmMFTDefaultDrive() const;
    bool trySetCbmMFTDefaultDrive(unsigned unit, std::string* refusal = 0);
    uint32_t getCbmMFTColdResetEpoch() const { return cbmColdResetEpoch; }
    virtual bool getIsTemporaryFastLoadActive() const
    {
      return cbmQuickLoadState == 1U || getIsBasicHostFastSpeedActive();
    }
    void setIssue7ClockEnabled(bool enabled);
    bool applyIssue7ClockProfile(bool enabled);
    bool getIssue7ClockEnabled() const { return issue7ClockEnabled; }
    void setTurboExdosEnabled(bool enabled);
    bool applyTurboExdosProfile(bool enabled);
    bool getTurboExdosEnabled() const { return wd177x.getTurboTimingEnabled(); }
    uint8_t getTurboExdosSelector() const { return wd177x.getTurboClockSelector(); }
    uint8_t getIssue7ClockValue() const;
    void setBasicHostCommandsEnabled(bool enabled);
    bool getBasicHostCommandsEnabled() const { return basicHostCommandsEnabled; }
    virtual bool getIsBasicHostFastSpeedActive() const
    {
      return (basicHostFastSpeed || issue7HostFastSpeed) &&
             !isRecordingDemo && !isPlayingDemo &&
             !demoRecordPendingFile && !seriesRecording && !seriesPlayback &&
             !rewindRestoreMode && !rewindRenderMode && !snapshotLoadFlag;
    }
    virtual void cancelBasicHostSpeed()
    { basicHostFastSpeed = false; issue7HostFastSpeed = false; }
#ifndef EP128EMU_LIBRETRO_CORE
    bool getCbmMFTHaveDisk(unsigned unit = 8) const { return cbmIEC && cbmIEC->haveDisk(unit); }
    uint64_t getCbmMFTEOICorrections() const {
      return cbmIEC ? cbmIEC->eoiCorrections() : 0;
    }
#endif
    void setCbmMFTEOICompatibility(bool enabled);
    // Host action, called while owning the VM thread; no guest RAM injection.
    uint32_t startCbmMFTQuickLoad(const char *bundledDriverPath);
    void cancelCbmMFTQuickLoad();
    bool getCbmNativeSelectAvailable() const;
    bool getCbmNativeSelectPending() const { return cbmNativeSelectUnit!=0; }
    void startCbmNativeSelect(unsigned unit);
    // Request a native :DEF_DEV_FILE/DISK command at an empty BASIC prompt.
    // Called with VM thread locked. Pending means keyboard delivery, not EXOS success.
    void requestDefaultDeviceCommand(bool isFILE);
    bool getDefaultDeviceCommandPending() const { return defaultDeviceCommandKind != 0U; }
#ifndef EP128EMU_LIBRETRO_CORE
    void cancelHostKeyboardSequence() override;
#endif
    /*!
     * Reset emulated machine; if 'isColdReset' is true, RAM is cleared.
     */
    virtual void reset(bool isColdReset = false);
    virtual void resetForUser(bool isColdReset = false);
    /*!
     * Delete all ROM segments, and resize RAM to 'memSize' kilobytes;
     * implies calling reset(true).
     */
    virtual void resetMemoryConfiguration(size_t memSize);
    /*!
     * Load ROM segment 'n' from the specified file, skipping 'offs' bytes.
     */
    virtual void loadROMSegment(uint8_t n, const char *fileName, size_t offs);
    /*!
     * Load epmemcfg format memory configuration file.
     */
    virtual void loadMemoryConfiguration(const std::string& fileName_);
#ifdef ENABLE_SDEXT
    /*!
     * Set if SD card emulation should be enabled on segment 0x07,
     * and the file name of the 64 KB flash ROM image.
     */
    virtual void configureSDCard(bool isEnabled,
                                 const std::string& romFileName,
                                 bool rtcEnabled = false);
#endif
#ifdef ENABLE_RESID
    /*!
     * Configure SID 'n' (0 to 3, currently only 3 is supported),
     * 'model' can be 0 to disable the emulation, 1 for MOS 6581 or 2 for 8580.
     */
    virtual void setSIDConfiguration(int n, int model,
                                     double volumeL, double volumeR);
#endif
#ifdef ENABLE_SPRITEEXT
    virtual void setSpriteExtConfiguration(int model);
#endif
    /*!
     * Set CPU clock frequency (in Hz); defaults to 4000000 Hz.
     */
    virtual void setCPUFrequency(size_t freq_);
    /*!
     * Set the number of video 'slots' per second (defaults to 889846 Hz).
     */
    virtual void setVideoFrequency(size_t freq_);
    /*!
     * Set DAVE sample rate (defaults to 500000 Hz).
     */
    virtual void setSoundClockFrequency(size_t freq_);
    /*!
     * Set if emulation of memory timing is enabled.
     */
    virtual void setEnableMemoryTimingEmulation(bool isEnabled);
    /*!
     * Set state of key 'keyCode' (0 to 127; see dave.hpp).
     */
    virtual void setKeyboardState(int keyCode, bool isPressed);
    /*!
     * Set the default EXOS device used by EPFileIO when a guest file name
     * does not explicitly specify a device. This is the host-side equivalent
     * of the EXOS DEF_DEV_FILE command.
     */
    bool getFileIODefaultDevice() const { return z80.getDefaultDeviceIsFILE(); }
    virtual void setFileIODefaultDevice(bool isFILE)
    {
      if (seriesRecording && isFILE != z80.getDefaultDeviceIsFILE()) stopDemo();
      z80.setDefaultDeviceIsFILE(isFILE);
    }
    /*!
     * Send mouse event to the emulated machine. 'dX' and 'dY' are the
     * horizontal and vertical motion of the pointer relative to the position
     * at the time of the previous call, positive values move to the left and
     * up, respectively.
     * Each bit of 'buttonState' corresponds to the current state of a mouse
     * button (1 = pressed):
     *   b0 = left button
     *   b1 = right button
     *   b2 = middle button
     *   b3..b7 = buttons 4 to 8
     * 'mouseWheelEvents' can be the sum of any of the following:
     *   1: mouse wheel up
     *   2: mouse wheel down
     *   4: mouse wheel left
     *   8: mouse wheel right
     */
    virtual void setMouseState(int8_t dX, int8_t dY,
                               uint8_t buttonState, uint8_t mouseWheelEvents);
    /*!
     * Returns status information about the emulated machine (see also
     * struct VMStatus above, and the comments for functions that return
     * individual status values).
     */
    virtual void getVMStatus(VirtualMachine::VMStatus& vmStatus_);
    /*!
     * Create video capture object with the specified frame rate (24 to 60)
     * and format (768x576 RLE8 or 384x288 YV12) if it does not exist yet,
     * and optionally set callbacks for printing error messages and asking
     * for a new output file on reaching 2 GB file size.
     */
    virtual void openVideoCapture(
        int frameRate_ = 50,
        bool yuvFormat_ = false,
        void (*errorCallback_)(void *userData, const char *msg) =
            (void (*)(void *, const char *)) 0,
        void (*fileNameCallback_)(void *userData, std::string& fileName) =
            (void (*)(void *, std::string&)) 0,
        void *userData_ = (void *) 0,
        bool preserveAllVideoFrames_ = false);
    /*!
     * Set output file name for video capture (an empty file name means no
     * file is written). openVideoCapture() should be called first.
     */
    virtual void setVideoCaptureFile(const std::string& fileName_);
    /*!
     * Destroy video capture object, freeing all allocated memory and closing
     * the output file.
     */
    virtual void closeVideoCapture();
#ifdef ENABLE_MIDI_PORT
    /*!
     * Send MIDI event to the emulated machine
     * (evt = status + (data1 << 8) + (data2 << 16).
     */
    virtual void midiInReceiveEvent(int32_t evt);
    /*!
     * Receive MIDI event sent by the emulated machine, in the format
     * status + (data1 << 8) + (data2 << 16). If no event is available,
     * -1 is returned.
     */
    virtual int32_t midiOutSendEvent();
    /*!
     * Set MIDI device type: 0 = none (default), 1 = input, 2 = output.
     */
    virtual void midiSetDeviceType(int t, bool allowSystemMessages = false);
    virtual void midiInputStreamReset();
    // Call while the VM thread is stopped, or from the VM thread itself.
    bool getIsMIDIDeviceActive() const { return midiDevFlags != 0xFF; }
#endif
    // -------------------------- DISK AND FILE I/O ---------------------------
    /*!
     * Load disk image for drive 'n' (counting from zero; 0 to 3 are floppy
     * drives, and 4 to 7 are IDE drives); an empty file name means no disk.
     */
    virtual void setDiskImageFile(int n, const std::string& fileName_,
                                  int nTracks_ = -1, int nSides_ = 2,
                                  int nSectorsPerTrack_ = 9,
                                  int bytesPerSector_ = 512);
    /*!
     * Returns the current state of the disk drive LEDs, which is the sum
     * of any of the following values:
     *   0x00000001: floppy drive 0 red LED is on
     *   0x00000002: floppy drive 0 green LED is on
     *   0x00000004: IDE drive 0 red LED is on (low priority)
     *   0x0000000C: IDE drive 0 red LED is on (high priority)
     *   0x00000100: floppy drive 1 red LED is on
     *   0x00000200: floppy drive 1 green LED is on
     *   0x00000400: IDE drive 1 red LED is on (low priority)
     *   0x00000C00: IDE drive 1 red LED is on (high priority)
     *   0x00010000: floppy drive 2 red LED is on
     *   0x00020000: floppy drive 2 green LED is on
     *   0x00040000: IDE drive 2 red LED is on (low priority)
     *   0x000C0000: IDE drive 2 red LED is on (high priority)
     *   0x00100000: SD card 1 blue LED is on (low priority)
     *   0x00200000: SD card 1 blue LED is on (high priority)
     *   0x00300000: SD card 1 cyan LED is on (high priority)
     *   0x01000000: floppy drive 3 red LED is on
     *   0x02000000: floppy drive 3 green LED is on
     *   0x04000000: IDE drive 3 red LED is on (low priority)
     *   0x0C000000: IDE drive 3 red LED is on (high priority)
     *   0x10000000: SD card 2 blue LED is on (low priority)
     *   0x20000000: SD card 2 blue LED is on (high priority)
     *   0x30000000: SD card 2 cyan LED is on (high priority)
     */
    virtual uint32_t getFloppyDriveLEDState();
    virtual bool syncFloppyDisk(int n);
    // ---------------------------- TAPE EMULATION ----------------------------
    /*!
     * Set tape image file name (if the file name is NULL or empty, tape
     * emulation is disabled).
     */
    virtual void setTapeFileName(const std::string& fileName);
    /*!
     * Start tape playback.
     */
    virtual void tapePlay();
    /*!
     * Start tape recording; if the tape file is read-only, this is
     * equivalent to calling tapePlay().
     */
    virtual void tapeRecord();
    virtual void tapeStop();
    virtual void tapeSeek(double t);
    // ------------------------------ DEBUGGING -------------------------------
    /*!
     * Add or delete a single breakpoint (see also bplist.hpp).
     */
    virtual void setBreakPoint(const Ep128Emu::BreakPoint& bp,
                               bool isEnabled = true);
    /*!
     * Clear all breakpoints.
     */
    virtual void clearBreakPoints();
    /*!
     * Set breakpoint priority threshold (0 to 4); breakpoints with a
     * priority less than this value will not trigger a break.
     */
    virtual void setBreakPointPriorityThreshold(int n);
    /*!
     * Set if the breakpoint callback should be called whenever the first byte
     * of a CPU instruction is read from memory. 'mode_' should be one of the
     * following values:
     *   0: normal mode
     *   1: single step mode (break on every instruction, ignore breakpoints)
     *   2: step over mode
     *   3: trace (similar to mode 1, but does not ignore breakpoints)
     *   4: step into mode
     */
    virtual void setSingleStepMode(int mode_);
    /*!
     * Set the next address where single step mode will stop, ignoring any
     * other instructions. If 'addr' is negative, then a break is triggered
     * immediately at the next instruction.
     * Note: setSingleStepMode() must be called first with a mode parameter
     * of 2 or 4.
     */
    virtual void setSingleStepModeNextAddress(int32_t addr);
    /*!
     * Returns the segment at page 'n' (0 to 3).
     */
    virtual uint8_t getMemoryPage(int n) const;
    virtual bool isCPUAddressRAM(uint16_t addr) const
    {
      const uint8_t segment = memory.getPage(uint8_t(addr >> 14));
#ifdef ENABLE_SDEXT
      if (sdext.isSDExtSegment(segment))
        return false;
#endif
      return memory.isSegmentRAM(segment);
    }
    /*!
     * Returns a memory pointer to page 'n' (0x00 to 0xFF).
     */
    virtual void * getSegmentPtr(int n) const;
    /*!
     * Read a byte from memory. If 'isCPUAddress' is false, bits 14 to 21 of
     * 'addr' define the segment number, while bits 0 to 13 are the offset
     * (0 to 0x3FFF) within the segment; otherwise, 'addr' is interpreted as
     * a 16-bit CPU address.
     */
    virtual uint8_t readMemory(uint32_t addr, bool isCPUAddress = false) const;
    /*!
     * Write a byte to memory. If 'isCPUAddress' is false, bits 14 to 21 of
     * 'addr' define the segment number, while bits 0 to 13 are the offset
     * (0 to 0x3FFF) within the segment; otherwise, 'addr' is interpreted as
     * a 16-bit CPU address.
     * NOTE: calling this function will stop any demo recording or playback.
     */
    virtual void writeMemory(uint32_t addr, uint8_t value,
                             bool isCPUAddress = false);
    /*!
     * Write a byte to any memory (RAM or ROM). Bits 14 to 21 of 'addr' define
     * the segment number, while bits 0 to 13 are the offset (0 to 0x3FFF)
     * within the segment.
     * NOTE: calling this function will stop any demo recording or playback.
     */
    virtual void writeROM(uint32_t addr, uint8_t value);
    /*!
     * Read a byte from I/O port 'addr'.
     */
    virtual uint8_t readIOPort(uint16_t addr) const;
    /*!
     * Write a byte to I/O port 'addr'.
     * NOTE: calling this function will stop any demo recording or playback.
     */
    virtual void writeIOPort(uint16_t addr, uint8_t value);
    /*!
     * Returns the current value of the Z80 program counter (PC).
     */
    virtual uint16_t getProgramCounter() const;
    /*!
     * Set the CPU program counter (PC) to a new address. The change will only
     * take effect after the completion of one instruction.
     * NOTE: calling this function may stop any demo recording or playback.
     */
    virtual void setProgramCounter(uint16_t addr);
    /*!
     * Returns the CPU address of the last byte pushed to the stack.
     */
    virtual uint16_t getStackPointer() const;
    /*!
     * Dumps the current values of all CPU registers to 'buf' in ASCII format.
     * The register list may be written as multiple lines separated by '\n'
     * characters, however, there is no newline character at the end of the
     * buffer. The maximum line width is 56 characters.
     */
    virtual void listCPURegisters(std::string& buf) const;
    /*!
     * Dumps the current values of all I/O registers to 'buf' in ASCII format.
     * The register list may be written as multiple lines separated by '\n'
     * characters, however, there is no newline character at the end of the
     * buffer. The maximum line width is 40 characters.
     */
    virtual void listIORegisters(std::string& buf) const;
    /*!
     * Disassemble one Z80 instruction, starting from memory address 'addr',
     * and write the result to 'buf' (not including a newline character).
     * 'offs' is added to the instruction address that is printed.
     * The maximum line width is 40 characters.
     * Returns the address of the next instruction. If 'isCPUAddress' is
     * true, 'addr' is interpreted as a 16-bit CPU address, otherwise it
     * is assumed to be a 22-bit physical address (8 bit segment + 14 bit
     * offset).
     */
    virtual uint32_t disassembleInstruction(std::string& buf, uint32_t addr,
                                            bool isCPUAddress = false,
                                            int32_t offs = 0) const;
    /*!
     * Returns a reference to a structure containing all Z80 registers;
     * see z80/z80.hpp for more information.
     * NOTE: getting a non-const reference will stop any demo recording or
     * playback.
     */
    virtual Z80_REGISTERS& getZ80Registers();
    virtual const Z80_REGISTERS& getZ80Registers() const;
    /*!
     * Returns the current horizontal (0 to 56) and vertical (0 to 0xFFFFF)
     * video position. The vertical position is the sum of the LPB line
     * counter, and the LPB video memory address multiplied by 16.
     */
    virtual void getVideoPosition(int& xPos, int& yPos) const;
    // ------------------------------- FILE I/O -------------------------------
    /*!
     * Save snapshot of virtual machine state, including all ROM and RAM
     * segments, as well as all hardware registers. Note that the clock
     * frequency and timing settings, tape and disk state, and breakpoint list
     * are not saved.
     */
    virtual void recordDemoSeries(const std::string& path, bool replace = false,
                                  bool append = false);
    virtual void playDemoSeries(const std::string& path);
    virtual bool getDemoPlaybackBoundary() const;
    virtual void acknowledgeDemoPlaybackBoundary();
    void restoreDemoPartMetadata(const Ep128Emu::File::Buffer& data);
    virtual void saveState(Ep128Emu::File&);
    virtual void saveRewindState(Ep128Emu::File&);
    virtual size_t getRewindDeviceMemoryUsage() const;
    virtual void releaseRewindMemory();
   private:
    void saveState_(Ep128Emu::File&, bool includeDevice, bool includeMemory = true);
   public:
    /*!
     * Save clock frequency and timing settings.
     */
    virtual void saveMachineConfiguration(Ep128Emu::File&);
    /*!
     * Register all types of file data supported by this class, for use by
     * Ep128Emu::File::processAllChunks(). Note that loading snapshot data
     * will clear all breakpoints.
     */
    virtual void registerChunkTypes(Ep128Emu::File&);
    /*!
     * Start recording, or wait until all open FILE: channels are closed.
     * The file object must remain alive while waiting or recording, until
     * the recording is stopped for some reason.
     * The initial snapshot is saved only when recording actually starts.
     */
    virtual void recordDemo(Ep128Emu::File&);
    /*!
     * Stop playing or recording demo.
     */
    virtual void stopDemo();
    virtual bool getIsDemoRecordingPending() const;
    /*!
     * Returns true if a demo is currently being recorded. The recording stops
     * when stopDemo() is called, any tape or disk I/O is attempted, clock
     * frequency and timing settings are changed, or a snapshot is loaded.
     * This function will also flush demo data to the associated file object
     * after recording is stopped for some reason other than calling
     * stopDemo().
     */
    virtual bool getIsRecordingDemo();
    /*!
     * Returns true if a demo is currently being played. The playback stops
     * when the end of the demo is reached, stopDemo() is called, any tape or
     * disk I/O is attempted, clock frequency and timing settings are changed,
     * or a snapshot is loaded. Note that keyboard events are ignored while
     * playing a demo.
     */
    virtual bool getIsPlayingDemo() const;
    // Coordinated host-only capture; used on the locked VM thread.
    // Does not enable mounted-media rewind by itself.
    struct RewindDiskState {
      Ep128Emu::FloppyDrive::RewindIdleState drives[4];
      Ep128Emu::WD177x::RewindIdleState controller;
      uint64_t hostIOEpoch;
    };
    bool getRewindDiskState(RewindDiskState& out) const;
    bool canRestoreRewindDiskState(const RewindDiskState& state) const;
    bool restoreRewindDiskState(const RewindDiskState& state);
    virtual bool getIsRewindRestoreSupported() const;
    virtual unsigned int getRewindUnavailableReason() const;
    virtual bool getIsRewindDirectFrameRequired() const;
    virtual uint64_t getRewindHostIOEpoch() const;
    virtual void setRewindMediaMonitoring(bool enabled);
    virtual void beginRewindFrameMediaCheck();
    virtual bool endRewindFrameMediaCheck(bool verify);
    virtual void setRewindRenderMode(bool enabled);
    virtual void setWorkingDirectory(const std::string& dirName_);
    virtual void setEnableFileIO(bool enabled);
    virtual bool getRewindRuntimeState(
        Ep128Emu::VirtualMachine::RewindRuntimeState& state) const;
    virtual bool canRestoreRewindRuntimeState(
        const Ep128Emu::VirtualMachine::RewindRuntimeState& state) const;
    virtual bool restoreRewindRuntimeState(
        const Ep128Emu::VirtualMachine::RewindRuntimeState& state);
    virtual void setRewindRestoreMode(bool enabled);
    void setTapeMotorSpinUpDelayMs(uint32_t ms);
    // Audio-only suppression; zero disables the click debounce.
    // 20 ms remains experimental, NOT a hardware measurement.
    void setTapeRelayReleaseDelayMs(uint32_t ms);
    bool setFloppyStepTimingModel(unsigned model);
    unsigned getFloppyStepTimingModel() const { return wd177x.getStepTimingModel(); }
    uint64_t getFloppyStepPulseCount() const { return wd177x.getStepPulseCount(); }
    void setFloppyStepSoundEnabled(bool value) { floppyStepSound.setEnabled(value); }
    void setTapeQuietRelaySoundEnabled(bool value) { tapeQuietRelaySound.setEnabled(value); }
    uint32_t getTapeQuietRelayClickCount() const { return tapeQuietRelaySound.count(); }
    uint32_t getTapeMotorClickCount() const { return tapeMotorClickCount; }
    bool getTapeQuietRelaySoundActive() const { return tapeQuietRelaySound.active(); }
    uint32_t getTapeRelayReleaseDelayMs() const
    { return tapeRelayReleaseDelayMs; }
    uint32_t getTapeRelayEngagementCount() const
    { return tapeRelayEngagementCount; }
    uint32_t getTapeRelayPendingNickCycles() const
    { return tapeRelayPendingNickCycles; }
    uint32_t getTapeMotorSpinUpDelayMs() const
    { return tapeMotorSpinUpDelayMs; }
    uint32_t getTapeSpinUpSamplesRemaining() const
    { return tapeSpinUpSamplesRemaining; }
    // ----------------
    virtual void loadState(Ep128Emu::File::Buffer&);
    virtual void loadMachineConfiguration(Ep128Emu::File::Buffer&);
    virtual void loadDemo(Ep128Emu::File::Buffer&);
  };

}       // namespace Ep128

#endif  // EP128EMU_EP128VM_HPP

