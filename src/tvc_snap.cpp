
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

#include "ep128emu.hpp"
#include "tvc64vm.hpp"
#ifdef ENABLE_SDEXT
#  include "sdext.hpp"
#endif

namespace TVC64 {

#ifdef ENABLE_A02_2DFX
  namespace {
    struct TVCSIDState {
      unsigned model, address, touched, active;
      uint32_t phase;
      int32_t output, left, right;
      std::vector<uint8_t> chip;
    };
    static TVCSIDState decodeTVCSID(Ep128Emu::File::Buffer& b, bool cardEnabled)
    {
      TVCSIDState s;
      if (b.readUInt32() != 1)
        throw Ep128Emu::Exception("invalid TVC 2DFX SID state version");
      s.model = b.readByte();
      s.address = b.readByte();
      s.touched = b.readByte();
      s.active = b.readByte();
      s.phase = b.readUInt32();
      s.output = b.readInt32();
      s.left = b.readInt32();
      s.right = b.readInt32();
      const uint32_t n = b.readUInt32();
      if (s.model > 2 || s.touched > 1 || s.active > 1 ||
          (!cardEnabled && (s.touched || s.active)) ||
          (s.touched && !s.model) || (s.active && !s.touched) ||
          (!s.active && (s.phase || s.output || n)) ||
          (s.active && !n) || s.phase >= 2000000U ||
          s.output < -16777216 || s.output > 16777216 ||
          s.left < 0 || s.left > 2079 || s.right < 0 || s.right > 2079 ||
          n > 65536U || n != b.getDataSize() - b.getPosition())
        throw Ep128Emu::Exception("invalid TVC 2DFX SID state");
      s.chip.resize(n);
      for (uint32_t i = 0; i < n; ++i) s.chip[i] = b.readByte();
#ifdef ENABLE_RESID
      if (s.active) {
        if (n < 9 || s.chip[8] != unsigned(s.model == 1))
          throw Ep128Emu::Exception("TVC SID model mismatch");
        int32_t tempOut = 0;
        Ep128::SID candidate(tempOut);
        Ep128Emu::File::Buffer chip(s.chip.data(), s.chip.size());
        candidate.loadClockState(chip);
      }
#else
      if (s.model) throw Ep128Emu::Exception("TVC snapshot requires SID support");
#endif
      return s;
    }

    static void putVector(Ep128Emu::File::Buffer& b, const std::vector<uint8_t>& v)
    {
      b.writeUInt32(uint32_t(v.size()));
      if (!v.empty()) b.writeData(v.data(), v.size());
    }

    static std::vector<uint8_t> getVector(Ep128Emu::File::Buffer& b, size_t max)
    {
      const size_t n = b.readUInt32();
      if (n > max || n > b.getDataSize() - b.getPosition())
        throw Ep128Emu::Exception("invalid TVC 2DFX state length");
      std::vector<uint8_t> v(n);
      for (size_t i = 0; i < n; ++i) v[i] = b.readByte();
      return v;
    }
  }

  void TVC64VM::saveA02SIDState(Ep128Emu::File::Buffer& b) const
  {
    b.writeUInt32(1);
#ifdef ENABLE_RESID
    b.writeByte(uint8_t(tvcSIDModel));
    b.writeByte(a02SIDAddress);
    b.writeBoolean(a02SIDTouched.load(std::memory_order_relaxed));
    b.writeBoolean(bool(a02SID));
    b.writeUInt32(a02SIDPhase);
    b.writeInt32(a02SIDOut);
    b.writeInt32(a02SIDVolumeL);
    b.writeInt32(a02SIDVolumeR);
    Ep128Emu::File::Buffer chip;
    if (a02SID) a02SID->saveClockState(chip);
    b.writeUInt32(uint32_t(chip.getDataSize()));
    if (chip.getDataSize()) b.writeData(chip.getData(), chip.getDataSize());
#else
    b.writeByte(0); b.writeByte(0); b.writeBoolean(false); b.writeBoolean(false);
    b.writeUInt32(0); b.writeInt32(0); b.writeInt32(0); b.writeInt32(0);
    b.writeUInt32(0);
#endif
  }

  void TVC64VM::validateA02SIDState(Ep128Emu::File::Buffer& b, bool cardEnabled)
  {
    b.setPosition(0);
    (void) decodeTVCSID(b, cardEnabled);
    b.setPosition(0);
  }

  void TVC64VM::restoreA02SIDState(Ep128Emu::File::Buffer& b)
  {
    b.setPosition(0);
    TVCSIDState s = decodeTVCSID(b, a02Device.enabled());
#ifdef ENABLE_RESID
    tvcSIDModel = int(s.model);
    tvcSIDL = double(s.left) / 1039.75;
    tvcSIDR = double(s.right) / 1039.75;
    a02SIDAddress = uint8_t(s.address);
    a02SIDPhase = s.phase;
    a02SIDOut = s.output;
    a02SIDVolumeL = s.left;
    a02SIDVolumeR = s.right;
    a02SIDTouched.store(bool(s.touched), std::memory_order_relaxed);
    if (s.active) {
      if (!a02SID) a02SID.reset(new Ep128::SID(a02SIDOut));
      Ep128Emu::File::Buffer chip(s.chip.data(), s.chip.size());
      a02SID->loadClockState(chip);
      a02SIDOut = s.output;
    }
    else a02SID.reset();
#endif
  }

  void TVC64VM::restoreA02Snapshot(Ep128Emu::A02TwoDFX* device,
                                    uint32_t low, int32_t high, uint32_t frequency,
                                    bool irqHigh, const std::vector<unsigned char>& video,
                                    Ep128Emu::File::Buffer& sid)
  {
    if (!device && rewindRestoreMode) return;
    a02DemoStatePresent = (device != 0);
    if (device) {
      if (memory.getTVC256() && device->enabled())
        throw Ep128Emu::Exception("TVC256++ and 2DFX snapshot owners conflict");
      setVideoFrequency(frequency);
      a02Device.swapSnapshot(*device);
      a02ConnectPorts();
      crtcCyclesRemainingL = low;
      crtcCyclesRemainingH = high;
      if (!videoRenderer.restoreRewindState(video))
        throw Ep128Emu::Exception("invalid TVC raster snapshot");
      a02IRQLineHigh = irqHigh;
      restoreA02SIDState(sid);
    }
    else {
      a02Device.reset();
#ifdef ENABLE_RESID
      resetA02SID();
#endif
      a02IRQLineHigh = a02Device.irq();
    }
    ++rewindHostIOEpoch;
    // irqState is already restored by the VM chunk; never synthesize an edge.
  }
#endif

  void TVC64VM::saveState(Ep128Emu::File& f)
  {
    saveState_(f, true);
  }

  void TVC64VM::saveRewindState(Ep128Emu::File& f)
  {
    saveState_(f, false);
  }

  size_t TVC64VM::getRewindDeviceMemoryUsage() const
  {
#ifdef ENABLE_A02_2DFX
    return a02Device.rewindMemoryUsage();
#else
    return 0;
#endif
  }

  bool TVC64VM::getIsRewindDirectFrameRequired() const
  {
#ifdef ENABLE_A02_2DFX
    return a02Device.enabled();
#else
    return false;
#endif
  }

  void TVC64VM::saveState_(Ep128Emu::File& f, bool includeDevice)
  {
#ifdef ENABLE_A02_2DFX
    if (includeDevice && !memory.getTVC256()) {
      Ep128Emu::File::Buffer state, sid;
      state.writeUInt32(1);
      state.writeUInt32(crtcCyclesRemainingL);
      state.writeInt32(crtcCyclesRemainingH);
      state.writeUInt32(uint32_t(crtcFrequency));
      state.writeBoolean(a02IRQLineHigh);
      std::vector<uint8_t> video;
      videoRenderer.getRewindState(video);
      putVector(state, video);
      saveA02SIDState(sid);
      state.writeUInt32(uint32_t(sid.getDataSize()));
      state.writeData(sid.getData(), sid.getDataSize());
      a02Device.saveSnapshot(state);
      f.addChunk(Ep128Emu::File::EP128EMU_CHUNKTYPE_TVC_2DFX_STATE, state);
    }
#else
    (void) includeDevice;
#endif
    memory.saveState(f);
    ioPorts.saveState(f);
    crtc.saveState(f);
    z80.saveState(f);
#ifdef ENABLE_SDEXT
    sdext.saveState(f);
#endif
    {
      Ep128Emu::File::Buffer  buf;
      buf.setPosition(0);
      uint32_t version = 0x01000002U;
#ifdef ENABLE_A02_2DFX
      // An older emulator must reject the new device-owned state rather
      // than silently loading only the base TVC part.
      if (includeDevice && !memory.getTVC256()) version = 0x01000003U;
#endif
#ifdef ENABLE_SDEXT
      version |= 0x00010000U;
#endif
      buf.writeUInt32(version);
      for (uint8_t i = 0; i <= 4; i++)
        buf.writeByte(videoRenderer.getColor(i));
      buf.writeByte(videoRenderer.getVideoMode());
      buf.writeByte(z80HalfCycleCnt);
      buf.writeByte(machineHalfCycleCnt);
      buf.writeByte(tapeOutputSignal);
      buf.writeByte(crtcRegisterSelected);
      buf.writeByte(irqState);
      buf.writeByte(irqEnableMask);
      buf.writeByte(keyboardRow);
      buf.writeBoolean(prvSndIntState);
      buf.writeUInt32(toneGenCnt1);
      buf.writeUInt32(toneGenFreq);
      buf.writeByte(toneGenCnt2);
      buf.writeBoolean(toneGenEnabled);
      buf.writeByte(audioOutputLevel);
      buf.writeByte(vtdosROMPage);
      buf.writeUInt32(uint32_t(crtcFrequency));
      for (int i = 0; i < 16; i++)
        buf.writeByte(keyboardState[i]);
      f.addChunk(Ep128Emu::File::EP128EMU_CHUNKTYPE_TVCVM_STATE, buf);
    }
  }

  void TVC64VM::saveMachineConfiguration(Ep128Emu::File& f)
  {
    Ep128Emu::File::Buffer  buf;
    buf.setPosition(0);
    buf.writeUInt32(0x01000000);        // version number
    buf.writeUInt32(uint32_t(crtcFrequency));
    f.addChunk(Ep128Emu::File::EP128EMU_CHUNKTYPE_TVCVM_CONFIG, buf);
  }

  void TVC64VM::recordDemo(Ep128Emu::File& f)
  {
    // turn off tape motor, stop any previous demo recording or playback,
    // and reset keyboard state
    tapeInputSignal = 0;
    stopDemo();
    resetKeyboard();
    // floppy and SD emulation are disabled while recording or playing demo
    resetFloppyDrives(false);
    z80.closeFile();
#ifdef ENABLE_SDEXT
    // FIXME: implement a better way of disabling SDExt during demo recording
    sdext.openImage((char *) 0);
#endif
    // save full snapshot, including timing and clock frequency settings
    saveMachineConfiguration(f);
    saveState(f);
    demoBuffer.clear();
    demoBuffer.writeUInt32(0x0002000B); // demo format identifier
    demoFile = &f;
    isRecordingDemo = true;
    setCallback(&demoRecordCallback, this, true);
    demoTimeCnt = 0U;
  }

  void TVC64VM::stopDemo()
  {
#ifdef ENABLE_SDEXT
    // TODO: re-enable SDExt after stopping demo recording or playback
#endif
    stopDemoPlayback();
    stopDemoRecording(true);
  }

  bool TVC64VM::getIsRecordingDemo()
  {
    if (demoFile != (Ep128Emu::File *) 0 && !isRecordingDemo)
      stopDemoRecording(true);
    return isRecordingDemo;
  }

  bool TVC64VM::getIsPlayingDemo() const
  {
    return isPlayingDemo;
  }

  // --------------------------------------------------------------------------

  bool TVC64VM::getIsRewindRestoreSupported() const
  {
#ifdef ENABLE_SDEXT
    if (sdext.haveImage()) return false;
#endif
    if (z80.hasOpenHostFile() || (memory.getTVC256() && memory.getTVC256()->hasHostIO()))
      return false;
    for (int i=0; i<4; i++) {
      if (floppyDrives[i].haveDisk())
        return false;
    }
    return !(haveTape() && getTapeButtonState() != 0 && getIsTapeMotorOn());
  }

  uint64_t TVC64VM::getRewindHostIOEpoch() const
  {
    return rewindHostIOEpoch;
  }

  void TVC64VM::setRewindRenderMode(bool enabled)
  {
    rewindRenderMode = enabled;
  }

  void TVC64VM::setWorkingDirectory(const std::string& dirName_)
  {
    if(memory.getTVC256())memory.getTVC256()->closeHostIO();
    Ep128Emu::VirtualMachine::setWorkingDirectory(dirName_);
    ++rewindHostIOEpoch;
  }

  void TVC64VM::setEnableFileIO(bool enabled)
  {
    if(!enabled&&memory.getTVC256())memory.getTVC256()->closeHostIO();
    Ep128Emu::VirtualMachine::setEnableFileIO(enabled);
    ++rewindHostIOEpoch;
  }

  bool TVC64VM::getRewindRuntimeState(
      Ep128Emu::VirtualMachine::RewindRuntimeState& state) const
  {
    state.valid = false;
    state.deviceState.reset();
    state.memoryState.reset();
    if (!getIsRewindRestoreSupported()) return false;
    state.cyclePhaseLow = crtcCyclesRemainingL;
    state.cyclePhaseHigh = crtcCyclesRemainingH;
    videoRenderer.getRewindState(state.machineData);
#ifdef ENABLE_A02_2DFX
    if (a02Device.enabled()) {
      state.deviceState = a02Device.captureRewind();
      Ep128Emu::File::Buffer sid;
      saveA02SIDState(sid);
      state.machineData.push_back(uint8_t(a02IRQLineHigh));
      state.machineData.insert(state.machineData.end(),
                               sid.getData(), sid.getData() + sid.getDataSize());
    }
#endif
    state.valid = true;
    return true;
  }

  bool TVC64VM::canRestoreRewindRuntimeState(
      const Ep128Emu::VirtualMachine::RewindRuntimeState& state) const
  {
    if (!state.valid || !getIsRewindRestoreSupported()) return false;
#ifdef ENABLE_A02_2DFX
    if (!a02Device.canRestoreRewind(state.deviceState)) return false;
    if (state.deviceState) {
      if (state.machineData.size() < 523 || state.machineData[522] > 1)
        return false;
      std::vector<uint8_t> video(state.machineData.begin(), state.machineData.begin() + 522);
      if (!TVCVideo::validateRewindState(video)) return false;
      try {
        Ep128Emu::File::Buffer sid(state.machineData.data() + 523,
                                     state.machineData.size() - 523);
        validateA02SIDState(sid, true);
      } catch (...) { return false; }
      return true;
    }
#endif
    return TVCVideo::validateRewindState(state.machineData);
  }

  bool TVC64VM::restoreRewindRuntimeState(
      const Ep128Emu::VirtualMachine::RewindRuntimeState& state)
  {
    if (!canRestoreRewindRuntimeState(state)) return false;
#ifdef ENABLE_A02_2DFX
    if (state.deviceState) {
      std::vector<uint8_t> video(state.machineData.begin(), state.machineData.begin() + 522);
      Ep128Emu::File::Buffer sid(state.machineData.data() + 523,
                                   state.machineData.size() - 523);
      a02Device.restoreRewind(state.deviceState);
      a02IRQLineHigh = bool(state.machineData[522]);
      restoreA02SIDState(sid);
      if (!videoRenderer.restoreRewindState(video)) return false;
    }
    else
#endif
    if (!videoRenderer.restoreRewindState(state.machineData)) return false;
    crtcCyclesRemainingL = state.cyclePhaseLow;
    crtcCyclesRemainingH = state.cyclePhaseHigh;
    return true;
  }

  void TVC64VM::setRewindRestoreMode(bool enabled)
  {
    rewindRestoreMode = enabled;
    if (enabled)
      snapshotLoadFlag = false;
  }

  void TVC64VM::loadState(Ep128Emu::File::Buffer& buf)
  {
    buf.setPosition(0);
    // check version number
    unsigned int  version = buf.readUInt32();
    if (!(version >= 0x01000000U &&
          (version & 0xFFFEFFFFU) <=
#ifdef ENABLE_A02_2DFX
          0x01000003U
#else
          0x01000002U
#endif
          )) {
      buf.setPosition(buf.getDataSize());
      throw Ep128Emu::Exception("incompatible TVC snapshot version");
    }
    if (!rewindRestoreMode) {
      stopDemo();
      snapshotLoadFlag = true;
      // Normal snapshot files do not save complete external floppy/file state.
      resetFloppyDrives(true);
      z80.closeFile();
    }
    else {
      // Rewind stays on the same live timeline: preserve external I/O state.
      snapshotLoadFlag = false;
    }
    try {
      z80.triggerInterrupt();
      videoRenderer.setVideoMemory(memory.getVideoMemory());
#ifdef ENABLE_SDEXT
      if (!(version & 0x00010000)) {
        // reset and disable SDExt if the snapshot is from an old version
        sdext.reset(2);
        sdext.setEnabled(false);
        sdext.discardRTC();
        sdext.openROMFile((char *) 0);
      }
#endif
      memory.setEnableSDExt();
      if(memory.getTVC256())memory.getTVC256()->bindVM(this);
#ifdef ENABLE_A02_2DFX
      if(memory.getTVC256())setA02Enabled(false);
#endif
      version = version & 0xFFFEFFFFU;
      for (uint8_t i = 0; i <= 4; i++)
        videoRenderer.setColor(i, buf.readByte());
      videoRenderer.setVideoMode(buf.readByte());
      z80HalfCycleCnt = buf.readByte();
      if (version < 0x01000002)
        machineHalfCycleCnt = 0;
      else
        machineHalfCycleCnt = buf.readByte() & 0xFE;
      tapeOutputSignal = buf.readByte() & 0x01;
      crtcRegisterSelected = buf.readByte() & 0x1F;
      irqState = buf.readByte() & 0x1F;
      irqEnableMask = buf.readByte() & 0x1F;
      keyboardRow = buf.readByte() & 0x0F;
      if (version >= 0x01000002)
        prvSndIntState = buf.readBoolean();
      toneGenCnt1 = buf.readUInt32() & 0x0FFFU;
      toneGenFreq = buf.readUInt32() & 0x0FFFU;
      toneGenCnt2 = buf.readByte() & 0x0F;
      if (version < 0x01000002) {
        prvSndIntState = bool((toneGenCnt2 << 1) & (irqEnableMask & 0x10))
                         | crtc.getCursorEnabled();
      }
      toneGenEnabled = buf.readBoolean();
      audioOutputLevel = buf.readByte() & 0x0F;
      vtdosROMPage = buf.readByte() & 0x03;
      setTapeMotorState(bool(ioPorts.getLastValueWritten(0x05) & 0xC0));
      (void) buf.readUInt32();          // crtcFrequency (ignored)
      for (int i = 0; i < 16; i++)
        keyboardState[i] = buf.readByte();
      convertKeyboardState();
      if (buf.getPosition() != buf.getDataSize())
        throw Ep128Emu::Exception("trailing garbage at end of "
                                  "TVC snapshot data");
    }
    catch (...) {
      this->reset(true);
      throw;
    }
  }

  void TVC64VM::loadMachineConfiguration(Ep128Emu::File::Buffer& buf)
  {
    buf.setPosition(0);
    // check version number
    unsigned int  version = buf.readUInt32();
    if (version != 0x01000000U) {
      buf.setPosition(buf.getDataSize());
      throw Ep128Emu::Exception("incompatible TVC "
                                "machine configuration format");
    }
    try {
      setVideoFrequency(buf.readUInt32());
      if (buf.getPosition() != buf.getDataSize())
        throw Ep128Emu::Exception("trailing garbage at end of "
                                  "TVC machine configuration data");
    }
    catch (...) {
      this->reset(true);
      throw;
    }
  }

  void TVC64VM::loadDemo(Ep128Emu::File::Buffer& buf)
  {
    buf.setPosition(0);
    // check version number
    unsigned int  version = buf.readUInt32();
#if 0
    if (version != 0x0002000B) {
      buf.setPosition(buf.getDataSize());
      throw Ep128Emu::Exception("incompatible TVC demo format");
    }
#endif
    (void) version;
    // turn off tape motor, stop any previous demo recording or playback,
    // and reset keyboard state
    tapeInputSignal = 0;
    stopDemo();
    resetKeyboard();
    // floppy and SD emulation are disabled while recording or playing demo
    resetFloppyDrives(false);
#ifdef ENABLE_SDEXT
    // FIXME: implement a better way of disabling SDExt during demo playback
    sdext.openImage((char *) 0);
#endif
    // initialize time counter with first delta time
    demoTimeCnt = buf.readUIntVLen();
    isPlayingDemo = true;
    setCallback(&demoPlayCallback, this, true);
    // copy any remaining demo data to local buffer
    demoBuffer.clear();
    demoBuffer.writeData(buf.getData() + buf.getPosition(),
                         buf.getDataSize() - buf.getPosition());
    demoBuffer.setPosition(0);
  }

  // --------------------------------------------------------------------------

  class ChunkType_TVC64VMConfig : public Ep128Emu::File::ChunkTypeHandler {
   private:
    TVC64VM&  ref;
   public:
    ChunkType_TVC64VMConfig(TVC64VM& ref_)
      : Ep128Emu::File::ChunkTypeHandler(),
        ref(ref_)
    {
    }
    virtual ~ChunkType_TVC64VMConfig()
    {
    }
    virtual Ep128Emu::File::ChunkType getChunkType() const
    {
      return Ep128Emu::File::EP128EMU_CHUNKTYPE_TVCVM_CONFIG;
    }
    virtual void processChunk(Ep128Emu::File::Buffer& buf)
    {
      ref.loadMachineConfiguration(buf);
    }
  };

#ifdef ENABLE_A02_2DFX
  struct TVCA02SnapshotLoad {
    std::unique_ptr<Ep128Emu::A02TwoDFX> device;
    uint32_t low = 0, frequency = 1562500;
    int32_t high = 0;
    bool irqHigh = false;
    std::vector<uint8_t> video;
    Ep128Emu::File::Buffer sid;
    explicit TVCA02SnapshotLoad(Ep128Emu::File& f)
    {
      const bool hasCard = f.hasChunkType(Ep128Emu::File::EP128EMU_CHUNKTYPE_TVC_2DFX_STATE);
      Ep128Emu::File::Buffer vmState;
      const bool hasVM = f.hasChunkType(Ep128Emu::File::EP128EMU_CHUNKTYPE_TVCVM_STATE);
      if (hasVM)
        f.getChunkData(Ep128Emu::File::EP128EMU_CHUNKTYPE_TVCVM_STATE, vmState);
      const bool newVM = hasVM && (vmState.readUInt32() & 0xFFFEFFFFU) == 0x01000003U;
      if (hasCard != newVM)
        throw Ep128Emu::Exception("incomplete or incompatible TVC 2DFX snapshot");
      if (!hasCard) return;
      Ep128Emu::File::Buffer b, memoryState;
      if (!f.getChunkData(Ep128Emu::File::EP128EMU_CHUNKTYPE_TVC_2DFX_STATE, b) ||
          !f.getChunkData(Ep128Emu::File::EP128EMU_CHUNKTYPE_TVCMEM_STATE, memoryState))
        throw Ep128Emu::Exception("incomplete TVC 2DFX snapshot");
      const uint32_t memVersion = memoryState.readUInt32();
      if (b.readUInt32() != 1)
        throw Ep128Emu::Exception("unsupported TVC 2DFX snapshot version");
      low = b.readUInt32();
      high = b.readInt32();
      frequency = b.readUInt32();
      const unsigned line = b.readByte();
      if (line > 1 || frequency < 400000 || frequency > 2000000 ||
          (frequency & 3) || high < -1024 || high > 250000)
        throw Ep128Emu::Exception("invalid TVC 2DFX timing state");
      irqHigh = bool(line);
      video = getVector(b, 522);
      if (!TVCVideo::validateRewindState(video) || video.size() != 522)
        throw Ep128Emu::Exception("invalid TVC 2DFX raster state");
      const auto bytes = getVector(b, 65536);
      sid.writeData(bytes.data(), bytes.size());
      sid.setPosition(0);
                                                                                   
      Ep128Emu::File::Buffer card(b.getData() + b.getPosition(),
                                  b.getDataSize() - b.getPosition());
      card.setPosition(0);
      device.reset(new Ep128Emu::A02TwoDFX(TWODFX_EMU_TVC));
      device->loadSnapshot(card);
      if ((memVersion == 0x01000003 && device->enabled()) ||
          irqHigh != device->irq())
        throw Ep128Emu::Exception("incompatible TVC 2DFX snapshot owner or IRQ");
      TVC64VM::validateA02SIDState(sid, device->enabled());
    }
  };
#endif

  class ChunkType_TVC64VMSnapshot : public Ep128Emu::File::ChunkTypeHandler {
   private:
    TVC64VM&  ref;
#ifdef ENABLE_A02_2DFX
    std::shared_ptr<TVCA02SnapshotLoad> a02;
#endif
   public:
    ChunkType_TVC64VMSnapshot(TVC64VM& ref_
#ifdef ENABLE_A02_2DFX
                             , const std::shared_ptr<TVCA02SnapshotLoad>& state
#endif
                             )
      : Ep128Emu::File::ChunkTypeHandler(),
        ref(ref_)
#ifdef ENABLE_A02_2DFX
        , a02(state)
#endif
    {
    }
    virtual ~ChunkType_TVC64VMSnapshot()
    {
    }
    virtual Ep128Emu::File::ChunkType getChunkType() const
    {
      return Ep128Emu::File::EP128EMU_CHUNKTYPE_TVCVM_STATE;
    }
    virtual void processChunk(Ep128Emu::File::Buffer& buf)
    {
      ref.loadState(buf);
#ifdef ENABLE_A02_2DFX
      ref.restoreA02Snapshot(a02->device.get(), a02->low, a02->high,
                              a02->frequency, a02->irqHigh, a02->video, a02->sid);
      a02->device.reset();
#endif
    }
  };

  class ChunkType_DemoStream : public Ep128Emu::File::ChunkTypeHandler {
   private:
    TVC64VM&  ref;
   public:
    ChunkType_DemoStream(TVC64VM& ref_)
      : Ep128Emu::File::ChunkTypeHandler(),
        ref(ref_)
    {
    }
    virtual ~ChunkType_DemoStream()
    {
    }
    virtual Ep128Emu::File::ChunkType getChunkType() const
    {
      return Ep128Emu::File::EP128EMU_CHUNKTYPE_TVC_DEMO;
    }
    virtual void processChunk(Ep128Emu::File::Buffer& buf)
    {
      ref.loadDemo(buf);
    }
  };

  void TVC64VM::registerChunkTypes(Ep128Emu::File& f)
  {
#ifdef ENABLE_A02_2DFX
    if (a02ExternalStateUsed() &&
        (!f.hasChunkType(Ep128Emu::File::EP128EMU_CHUNKTYPE_TVCVM_STATE) ||
         !f.hasChunkType(Ep128Emu::File::EP128EMU_CHUNKTYPE_TVCMEM_STATE)))
      throw Ep128Emu::Exception("partial snapshot cannot replace active TVC 2DFX state");
    std::shared_ptr<TVCA02SnapshotLoad> a02(new TVCA02SnapshotLoad(f));
#else
    if (f.hasChunkType(Ep128Emu::File::EP128EMU_CHUNKTYPE_TVC_2DFX_STATE))
      throw Ep128Emu::Exception("TVC snapshot requires 2DFX support");
#endif
    ChunkType_TVC64VMConfig   *p1 = (ChunkType_TVC64VMConfig *) 0;
    ChunkType_TVC64VMSnapshot *p2 = (ChunkType_TVC64VMSnapshot *) 0;
    ChunkType_DemoStream      *p3 = (ChunkType_DemoStream *) 0;

    try {
      p1 = new ChunkType_TVC64VMConfig(*this);
      f.registerChunkType(p1);
      p1 = (ChunkType_TVC64VMConfig *) 0;
      p2 = new ChunkType_TVC64VMSnapshot(*this
#ifdef ENABLE_A02_2DFX
                                       , a02
#endif
                                       );
      f.registerChunkType(p2);
      p2 = (ChunkType_TVC64VMSnapshot *) 0;
      p3 = new ChunkType_DemoStream(*this);
      f.registerChunkType(p3);
      p3 = (ChunkType_DemoStream *) 0;
    }
    catch (...) {
      if (p1)
        delete p1;
      if (p2)
        delete p2;
      if (p3)
        delete p3;
      throw;
    }
    z80.registerChunkType(f);
    memory.registerChunkType(f);
    ioPorts.registerChunkType(f);
    crtc.registerChunkType(f);
  }

}       // namespace TVC64

