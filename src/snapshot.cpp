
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

#include "ep128emu.hpp"
#include "z80/z80.hpp"
#include "memory.hpp"
#include "ioports.hpp"
#include "dave.hpp"
#include "nick.hpp"
#include "vm.hpp"
#include "ep128vm.hpp"
#include <memory>
#include "ide.hpp"
#ifdef ENABLE_SDEXT
#  include "sdext.hpp"
#endif
#ifdef ENABLE_RESID
#  include "resid/sid.hpp"
#endif

namespace Ep128 {

  void Ep128VM::saveState(Ep128Emu::File& f)
  {
    saveState_(f, true);
  }

  void Ep128VM::saveRewindState(Ep128Emu::File& f)
  {
    saveState_(f, false);
  }

  size_t Ep128VM::getRewindDeviceMemoryUsage() const
  {
#ifdef ENABLE_A02_2DFX
    return a02Device.rewindMemoryUsage();
#else
    return 0;
#endif
  }

  void Ep128VM::saveState_(Ep128Emu::File& f, bool includeDevice)
  {
    if (cbmIEC)
      throw Ep128Emu::Exception("Disable CBM-MFT before snapshot or demo operations");
#ifndef ENABLE_A02_2DFX
    (void) includeDevice;
#else
    if (includeDevice) {
      Ep128Emu::File::Buffer state;
      state.writeUInt32(nickCyclesRemainingL);
      state.writeInt32(nickCyclesRemainingH);
      a02Device.saveSnapshot(state);
      f.addChunk(Ep128Emu::File::EP128EMU_CHUNKTYPE_2DFX_STATE, state);
    }
#endif
    ioPorts.saveState(f);
    memory.saveState(f);
    nick.saveState(f);
    dave.saveState(f);
    z80.saveState(f);
#ifdef ENABLE_SDEXT
    sdext.saveState(f);
#endif
#ifdef ENABLE_RESID
    if (sidModel)
      sid->saveState(f);
#endif
    {
      Ep128Emu::File::Buffer  buf;
      buf.setPosition(0);
      {
        uint32_t  v = 0x01000005;       // version number
#ifdef ENABLE_SDEXT
        v = v | 0x00010000;             // bit 16 is set if SDExt is included
#endif
#ifdef ENABLE_RESID
        if (sidModel)
          v = v | 0x00020000;           // bit 17 is set if reSID is included
#endif
        buf.writeUInt32(v);
      }
      buf.writeByte(memory.getPage(0));
      buf.writeByte(memory.getPage(1));
      buf.writeByte(memory.getPage(2));
      buf.writeByte(memory.getPage(3));
      buf.writeByte(memoryWaitMode & 3);
      buf.writeUInt32(uint32_t(cpuFrequency));
      buf.writeUInt32(uint32_t(daveFrequency));
      buf.writeUInt32(uint32_t(nickFrequency));
      buf.writeUInt32(uint32_t(waitCycleCnt));
      buf.writeUInt32(uint32_t(videoMemoryLatency));
      buf.writeUInt32(uint32_t(videoMemoryLatency_M1));
      buf.writeUInt32(uint32_t(videoMemoryLatency_IO));
      buf.writeBoolean(memoryTimingEnabled);
      buf.writeInt64(cpuCyclesRemaining + 1L);  // +1 for compatibility
      buf.writeInt64(daveCyclesRemaining + 1L);
      buf.writeBoolean(spectrumEmulatorEnabled);
      for (int i = 0; i < 4; i++)
        buf.writeByte(spectrumEmulatorIOPorts[i]);
      buf.writeByte(cmosMemoryRegisterSelect);
      buf.writeInt64(prvRTCTime);
      for (int i = 0; i < 64; i++)
        buf.writeByte(cmosMemory[i]);
      buf.writeBoolean(mouseEmulationEnabled);
      buf.writeByte(prvB7PortState);
      buf.writeUInt32(mouseTimer);
      buf.writeUInt64(mouseData);
#ifdef ENABLE_RESID
      if (sidModel) {
        buf.writeBoolean(sidEnabled);
        buf.writeByte(sidAddressRegister);
      }
#endif
      f.addChunk(Ep128Emu::File::EP128EMU_CHUNKTYPE_VM_STATE, buf);
    }
  }

  void Ep128VM::saveMachineConfiguration(Ep128Emu::File& f)
  {
    if (cbmIEC)
      throw Ep128Emu::Exception("Disable CBM-MFT before snapshot or demo operations");
    Ep128Emu::File::Buffer  buf;
    buf.setPosition(0);
    buf.writeUInt32(0x01000002);        // version number
    buf.writeUInt32(uint32_t(cpuFrequency));
    buf.writeUInt32(uint32_t(daveFrequency));
    buf.writeUInt32(uint32_t(nickFrequency));
    buf.writeUInt32(uint32_t(waitCycleCnt));
    buf.writeUInt32(uint32_t(videoMemoryLatency));
    buf.writeUInt32(uint32_t(videoMemoryLatency_M1));
    buf.writeUInt32(uint32_t(videoMemoryLatency_IO));
    buf.writeBoolean(memoryTimingEnabled);
    f.addChunk(Ep128Emu::File::EP128EMU_CHUNKTYPE_VM_CONFIG, buf);
  }

  void Ep128VM::recordDemo(Ep128Emu::File& f)
  {
    if (cbmIEC)
      throw Ep128Emu::Exception("Disable CBM-MFT before snapshot or demo operations");
#ifdef ENABLE_A02_2DFX
    if (!twodfx_emu_snapshot_size())
      throw Ep128Emu::Exception("2DFX state serialization is unavailable");
#endif
    stopDemo();
    if (z80.hasOpenFiles()) {
      demoRecordPendingFile = &f;
      return;
    }
    startDemoRecording(f);
  }

  bool Ep128VM::getIsDemoRecordingPending() const
  {
    return demoRecordPendingFile != (Ep128Emu::File *) 0;
  }

  void Ep128VM::startDemoRecording(Ep128Emu::File& f)
  {
    if (cbmIEC)
      throw Ep128Emu::Exception("Disable CBM-MFT before snapshot or demo operations");
#ifdef ENABLE_A02_2DFX
    // Revalidate 2DFX support at the actual demo-recording boundary.

    if (!twodfx_emu_snapshot_size())
      throw Ep128Emu::Exception("2DFX state serialization is unavailable");
#endif
    // turn off tape motor, stop any previous demo recording or playback,
    // and reset keyboard state
    remoteControlState = 0x00;
    setTapeMotorState(false);
    dave.setTapeInput(0, 0);
    stopDemo();
    for (int i = 0; i < 128; i++)
      dave.setKeyboardState(i, 0);
    mouseDeltaX = 0;
    mouseDeltaY = 0;
    mouseButtonState = 0x00;
    mouseWheelDelta = 0x00;
    // floppy and IDE emulation are disabled while recording or playing demo
    resetFloppyDrives(false);
    ideInterface->reset(0);
    z80.closeAllFiles();
#ifdef ENABLE_SDEXT
    // FIXME: implement a better way of disabling SDExt during demo recording
    sdext.openImage((char *) 0);
#endif
    // The recording starts after the explicit keyboard reset above.
    snapshotLoadFlag = false;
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

  void Ep128VM::stopDemo()
  {
#ifdef ENABLE_SDEXT
    // TODO: re-enable SDExt after stopping demo recording or playback
#endif
    stopDemoPlayback();
    stopDemoRecording(true);
  }

  bool Ep128VM::getIsRecordingDemo()
  {
    if (demoFile != (Ep128Emu::File *) 0 && !isRecordingDemo)
      stopDemoRecording(true);
    return isRecordingDemo;
  }

  bool Ep128VM::getIsPlayingDemo() const
  {
    return isPlayingDemo;
  }

  // --------------------------------------------------------------------------

  bool Ep128VM::getRewindDiskState(RewindDiskState& out) const
  {
    if (cbmIEC) return false;
    // P3 host-only integration: all four drives and WD177x must be idle.
    // No partial checkpoint is ever returned after an unsafe transfer.
    RewindDiskState tmp;
    tmp.hostIOEpoch = getRewindHostIOEpoch();
    for (int i = 0; i < 4; ++i) {
      if (!floppyDrives[i].getRewindIdleState(tmp.drives[i]))
        return false;
    }
    if (!wd177x.getRewindIdleState(tmp.controller, floppyDrives, 4))
      return false;
    if (getRewindHostIOEpoch() != tmp.hostIOEpoch)
      return false;
    out = tmp;
    return true;
  }

  bool Ep128VM::canRestoreRewindDiskState(const RewindDiskState& s) const
  {
    if (cbmIEC) return false;
    if (getRewindHostIOEpoch() != s.hostIOEpoch)
      return false;
    for (int i = 0; i < 4; ++i) {
      if (!floppyDrives[i].canRestoreRewindIdleState(s.drives[i]))
        return false;
    }
    // WD177x has no externally-visible side effects in the preflight.
    return wd177x.canRestoreRewindIdleState(
        s.controller, floppyDrives, 4);
  }

  bool Ep128VM::restoreRewindDiskState(const RewindDiskState& s)
  {
    // Explicit two-phase preflight; no partial drive mutation on an
    // ordinary mismatch. Caller must own the VMThread exclusive lock.
    if (!canRestoreRewindDiskState(s))
      return false;
    for (int i = 0; i < 4; ++i) {
      if (!floppyDrives[i].restoreRewindIdleState(s.drives[i]))
        return false; // invariant failure: VMThread lock is required
    }
    if(!wd177x.restoreRewindIdleState(s.controller, floppyDrives, 4))return false;
    floppyStepSound.clear();syncFdcTimingCallback();return true;
  }

  bool Ep128VM::getIsRewindDirectFrameRequired() const
  {
#ifdef ENABLE_A02_2DFX
    if (a02Device.enabled())
      return true;
#endif
    for (int i = 0; i < 4; ++i)
      if (floppyDrives[i].haveDisk())
        return true;
    return false;
  }

  unsigned int Ep128VM::getRewindUnavailableReason() const
  {
    // IDE stays guest-visible when mounted. An SDExt image path alone is
    // NOT guest-visible if the SD expansion is disabled/unmapped.
    for (int i = 0; i < 4; ++i)
      if (rewindAuxMediaMounted[i])
        return 1U;
#ifdef ENABLE_SDEXT
    if (rewindAuxMediaMounted[4] && sdext.isSDExtSegment(0x07U))
      return 1U;
#endif
    if (z80.hasOpenFiles())
      return 2U; // Host FILE: channel is open.
    if (haveTape() && getTapeButtonState() != 0 && getIsTapeMotorOn())
      return 3U;
    if (spectrumEmulatorEnabled)
      return 4U;
    return 5U; // Unrestorable floppy/FDC or other external media.
  }

  bool Ep128VM::getIsRewindRestoreSupported() const
  {
    if (cbmIEC) return false;
    // Only regular Enterprise IMG files with quiescent WD177x and a
    // completed-frame host-video checkpoint are eligible. Never replay
    // a disk operation to reconstruct the video while browsing history.
    if (z80.hasOpenFiles() || spectrumEmulatorEnabled)
      return false;
    if (haveTape() && getTapeButtonState() != 0 && getIsTapeMotorOn())
      return false;
    for (int i = 0; i < 4; ++i)
      if (rewindAuxMediaMounted[i])
        return false; // Guest-visible IDE state cannot be rewound.
#ifdef ENABLE_SDEXT
    if (rewindAuxMediaMounted[4] && sdext.isSDExtSegment(0x07U))
      return false; // Active SDExt media remains an external I/O owner.
#endif
    RewindDiskState d;
    return getRewindDiskState(d);
  }

  uint64_t Ep128VM::getRewindHostIOEpoch() const
  {
    // Write barrier is observed by VMThread before it publishes a new
    // frame. Mount/eject and host FILE: are tracked separately.
    uint64_t n = rewindHostIOEpoch;
    for (int i = 0; i < 4; ++i) {
      n += floppyDrives[i].getMediaWriteEpoch();
      // Detect external replacement and in-place changes between frames.
      n ^= (floppyDrives[i].getRewindImageIdentity() << (i + 1));
    }
    return n;
  }

  void Ep128VM::setRewindRenderMode(bool enabled)
  {
    if (enabled && cbmIEC)
      throw Ep128Emu::Exception("Disable CBM-MFT before rewind");
    rewindRenderMode = enabled;
    if (enabled) tapeQuietRelaySound.clear();
    for (int i = 0; i < 4; ++i)
      floppyDrives[i].setRewindWriteGuard(enabled);
  }

  void Ep128VM::setWorkingDirectory(const std::string& dirName_)
  {
    Ep128Emu::VirtualMachine::setWorkingDirectory(dirName_);
    ++rewindHostIOEpoch;
  }

  void Ep128VM::setEnableFileIO(bool enabled)
  {
    Ep128Emu::VirtualMachine::setEnableFileIO(enabled);
    ++rewindHostIOEpoch;
  }

  // Host-only v3 rewind disk envelope. Never touches the .ep128s format.
  static void diskRewindPut(std::vector<unsigned char>& v,
                            uint64_t n, unsigned int bytes)
  {
    for (unsigned int i = 0; i < bytes; ++i)
      v.push_back(uint8_t(n >> (8U * i)));
  }

  static bool diskRewindGet(const std::vector<unsigned char>& v,
                             size_t& pos, uint64_t& n,
                             unsigned int bytes)
  {
    if (pos > v.size() || size_t(bytes) > v.size() - pos)
      return false;
    n = 0U;
    for (unsigned int i = 0; i < bytes; ++i)
      n |= uint64_t(v[pos++]) << (8U * i);
    return true;
  }

  static bool diskRewindDecode(
      const std::vector<unsigned char>& v,
      Ep128VM::RewindDiskState& out)
  {
    if (v.size() < 14U || (v[0] != 3U && v[0] != 4U) || v.size() > 4640U)
      return false;
    size_t pos = 14U;
    uint64_t n = 0U;
    if (!diskRewindGet(v, pos, out.hostIOEpoch, 8))
      return false;
    for (int i = 0; i < 4; ++i) {
      Ep128Emu::FloppyDrive::RewindIdleState& d = out.drives[i];
      if (!diskRewindGet(v, pos, d.mediaWriteEpoch, 8) ||
          !diskRewindGet(v, pos, d.mediaMountEpoch, 8))
        return false;
      uint8_t *byteFields[] = { &d.currentTrack, &d.currentSide,
                                &d.nTracks, &d.nSides, &d.nSectorsPerTrack };
      for (size_t k = 0; k < 5U; ++k) {
        if (!diskRewindGet(v, pos, n, 1))
          return false;
        *byteFields[k] = uint8_t(n);
      }
      if (!diskRewindGet(v, pos, n, 2))
        return false;
      d.bytesPerSector = uint16_t(n);
      bool *boolFields[] = { &d.mounted, &d.writeProtected,
                            &d.diskChangeFlag, &d.motorOnInput, &d.isMotorOn };
      for (size_t k = 0; k < 5U; ++k) {
        if (!diskRewindGet(v, pos, n, 1) || n > 1U)
          return false;
        *boolFields[k] = bool(n);
      }
      if (!diskRewindGet(v, pos, n, 4))
        return false;
      d.ledStateCounter = uint32_t(n);
      d.rotationPhase=0;
      if(v[0]==4U){
        if(!diskRewindGet(v,pos,d.rotationPhase,8) ||
           d.rotationPhase>=Ep128Emu::FloppyDrive::rotationPeriod())return false;
      }
      if (!diskRewindGet(v, pos, n, 2) || n > 1024U ||
          pos > v.size() || size_t(n) > v.size() - pos)
        return false;
      d.imageFileName.assign(v.begin() + pos, v.begin() + pos + size_t(n));
      pos += size_t(n);
    }
    Ep128Emu::WD177x::RewindIdleState& w = out.controller;
    if (!diskRewindGet(v, pos, n, 1) || n > 4U)
      return false;
    w.selectedDrive = int(n) - 1;
    uint8_t *wdBytes[] = { &w.command, &w.status, &w.track, &w.sector,
                            &w.data, &w.writeTrackSectorsRemaining,
                            &w.writeTrackState };
    for (size_t k = 0; k < 7U; ++k) {
      if (!diskRewindGet(v, pos, n, 1))
        return false;
      *wdBytes[k] = uint8_t(n);
    }
    bool *wdFlags[] = { &w.irq, &w.drq, &w.isWD1773, &w.steppingIn,
                         &w.busyFlagHackEnabled, &w.busyFlagHack };
    for (size_t k = 0; k < 6U; ++k) {
      if (!diskRewindGet(v, pos, n, 1) || n > 1U)
        return false;
      *wdFlags[k] = bool(n);
    }
    return pos == v.size();
  }

  bool Ep128VM::getRewindRuntimeState(
      Ep128Emu::VirtualMachine::RewindRuntimeState& state) const
  {
    state.valid = false;
    state.deviceState.reset();
    if (cbmIEC) return false;
#ifdef ENABLE_A02_2DFX
    state.deviceState = a02Device.captureRewind();
#endif
    state.cyclePhaseLow = nickCyclesRemainingL;
    state.cyclePhaseHigh = nickCyclesRemainingH;
    // Preserve sound-only click debounce and motor spin-up independently.
    // Host-only rewind state must not change the external snapshot format.


    state.machineData.resize(14);
    state.machineData[0] = 2U;
    for (int i = 0; i < 4; i++) {
      state.machineData[size_t(i + 1)] =
          uint8_t(tapeSpinUpSamplesRemaining >> (8 * i));
      state.machineData[size_t(i + 5)] =
          uint8_t(tapeRelayPendingNickCycles >> (8 * i));
      state.machineData[size_t(i + 9)] =
          uint8_t(tapeRelayEngagementCount >> (8 * i));
    }
    state.machineData[13] = uint8_t(getIsTapeMotorOn());
    bool haveMountedDisk = false;
    for (int i = 0; i < 4; ++i)
      haveMountedDisk = (haveMountedDisk || floppyDrives[i].haveDisk());
    if (haveMountedDisk) {
      RewindDiskState d;
      if (!getRewindDiskState(d))
        return false;  // no checkpoint from an in-flight controller
      state.machineData[0] = wd177x.getStepTimingModel()?4U:3U;
      diskRewindPut(state.machineData, d.hostIOEpoch, 8);
      for (int i = 0; i < 4; ++i) {
        const Ep128Emu::FloppyDrive::RewindIdleState& f = d.drives[i];
        if (f.imageFileName.size() > 1024U)
          return false;
        diskRewindPut(state.machineData, f.mediaWriteEpoch, 8);
        diskRewindPut(state.machineData, f.mediaMountEpoch, 8);
        const uint8_t bytes[] = { f.currentTrack, f.currentSide, f.nTracks,
                                  f.nSides, f.nSectorsPerTrack };
        for (size_t k = 0; k < 5U; ++k)
          diskRewindPut(state.machineData, bytes[k], 1);
        diskRewindPut(state.machineData, f.bytesPerSector, 2);
        const bool flags[] = { f.mounted, f.writeProtected, f.diskChangeFlag,
                               f.motorOnInput, f.isMotorOn };
        for (size_t k = 0; k < 5U; ++k)
          diskRewindPut(state.machineData, flags[k] ? 1U : 0U, 1);
        diskRewindPut(state.machineData, f.ledStateCounter, 4);
        if(state.machineData[0]==4U)diskRewindPut(state.machineData,f.rotationPhase,8);
        diskRewindPut(state.machineData, f.imageFileName.size(), 2);
        state.machineData.insert(state.machineData.end(),
                                 f.imageFileName.begin(), f.imageFileName.end());
      }
      const Ep128Emu::WD177x::RewindIdleState& w = d.controller;
      diskRewindPut(state.machineData, unsigned(w.selectedDrive + 1), 1);
      const uint8_t wdBytes[] = { w.command, w.status, w.track, w.sector, w.data,
                                  w.writeTrackSectorsRemaining, w.writeTrackState };
      for (size_t k = 0; k < 7U; ++k)
        diskRewindPut(state.machineData, wdBytes[k], 1);
      const bool wdFlags[] = { w.irq, w.drq, w.isWD1773, w.steppingIn,
                               w.busyFlagHackEnabled, w.busyFlagHack };
      for (size_t k = 0; k < 6U; ++k)
        diskRewindPut(state.machineData, wdFlags[k] ? 1U : 0U, 1);
    }
    state.valid = true;
    return true;
  }

  bool Ep128VM::canRestoreRewindRuntimeState(
      const Ep128Emu::VirtualMachine::RewindRuntimeState& state) const
  {
    if (cbmIEC || !state.valid)
      return false;
#ifdef ENABLE_A02_2DFX
    if (!a02Device.canRestoreRewind(state.deviceState))
      return false;
#endif
    if (state.machineData.size() == 14U && state.machineData[0] == 2U) {
      // No disk checkpoint must not restore across a newly mounted disk.
      for (int i = 0; i < 4; ++i)
        if (floppyDrives[i].haveDisk())
          return false;
      return true;
    }
    if (state.machineData.size() == 5U && state.machineData[0] == 1U) {
      for (int i = 0; i < 4; ++i)
        if (floppyDrives[i].haveDisk())
          return false;
      return true;
    }
    RewindDiskState disk;
    return diskRewindDecode(state.machineData, disk)
           && canRestoreRewindDiskState(disk);
  }

  bool Ep128VM::restoreRewindRuntimeState(
      const Ep128Emu::VirtualMachine::RewindRuntimeState& state)
  {
    if (!canRestoreRewindRuntimeState(state))
      return false;
    const bool diskEnvelope = (state.machineData.size() >= 14U &&
                               (state.machineData[0] == 3U || state.machineData[0] == 4U));
    if (diskEnvelope) {
      RewindDiskState d;
      if (!diskRewindDecode(state.machineData, d) ||
          !canRestoreRewindDiskState(d))
        return false;  // no runtime state is modified on a bad envelope
      if (!restoreRewindDiskState(d))
        return false;
    }
    else if (state.machineData.size() != 14U ||
             state.machineData[0] != 2U) {
      // Preserve the legacy v1 runtime used by older headless tests.
      if (!(state.machineData.size() == 5U &&
            state.machineData[0] == 1U))
        return false;
    }
    // Device pages are trusted, process-local checkpoints, never file input.
#ifdef ENABLE_A02_2DFX
    a02Device.restoreRewind(state.deviceState);
    a02UpdateIRQ();
#endif
    nickCyclesRemainingL = state.cyclePhaseLow;
    nickCyclesRemainingH = state.cyclePhaseHigh;
    cancelPendingTapeRelayRelease();
    if ((state.machineData.size() == 14U && state.machineData[0] == 2U) ||
        diskEnvelope) {
      uint32_t startup = 0U, pending = 0U, engagements = 0U;
      for (int i = 0; i < 4; i++) {
        startup |= uint32_t(state.machineData[size_t(i + 1)]) << (8 * i);
        pending |= uint32_t(state.machineData[size_t(i + 5)]) << (8 * i);
        engagements |= uint32_t(state.machineData[size_t(i + 9)]) << (8 * i);
      }
      tapeSpinUpSamplesRemaining = startup;
      tapeRelayEngagementCount = engagements;
      setTapeMotorState(bool(state.machineData[13]));
      tapeRelayPendingNickCycles = pending;
      tapeRelaySoundArmed = (pending == 0U && remoteControlState == 0U);
      if (pending)
        setCallback(&tapeRelayReleaseCallback, this, true);
      tapeSpinUpRemoteArmed = false;
      tapeSpinUpRewindRestored = true;
    }
    else if (state.machineData.size() == 5U && state.machineData[0] == 1U) {
      uint32_t n = 0U;
      for (int i = 0; i < 4; i++)
        n |= uint32_t(state.machineData[size_t(i + 1)]) << (8 * i);
      tapeSpinUpSamplesRemaining = n;
      tapeRelayPendingNickCycles = 0U;
      tapeRelayEngagementCount = 0U;
      tapeRelaySoundArmed = (remoteControlState == 0U);
      setTapeMotorState(bool(remoteControlState));
      tapeSpinUpRemoteArmed = false;
      // Reconstructing a rewind frame must not re-arm the 1s delay.
      tapeSpinUpRewindRestored = true;
    }
    else {
      tapeSpinUpSamplesRemaining = 0U;
      tapeRelayPendingNickCycles = 0U;
      tapeRelayEngagementCount = 0U;
      tapeRelaySoundArmed = (remoteControlState == 0U);
      setTapeMotorState(bool(remoteControlState));
      tapeSpinUpRemoteArmed = false;
      tapeSpinUpRewindRestored = true;
    }
    return true;
  }

  void Ep128VM::setRewindRestoreMode(bool enabled)
  {
    if (enabled && cbmIEC)
      throw Ep128Emu::Exception("Disable CBM-MFT before rewind");
    rewindRestoreMode = enabled;
    if (enabled) tapeQuietRelaySound.clear();
    dave.setRewindRestoreMode(enabled);
    if (enabled)
      snapshotLoadFlag = false;
  }

  void Ep128VM::loadState(Ep128Emu::File::Buffer& buf)
  {
    if (cbmIEC)
      throw Ep128Emu::Exception("Disable CBM-MFT before snapshot or demo operations");
    buf.setPosition(0);
    // check version number
    unsigned int  version = buf.readUInt32();
    // bit 16 of the version is set if the snapshot includes SDExt state
    if (!(version >= 0x01000000 && (version & 0xFFFCFFFFU) <= 0x01000005)) {
      buf.setPosition(buf.getDataSize());
      throw Ep128Emu::Exception("incompatible ep128 snapshot version");
    }
    tapeQuietRelaySound.clear();
    if (!rewindRestoreMode) {
      remoteControlState = 0x00;
      cancelPendingTapeRelayRelease();
      setTapeMotorState(false);
      tapeRelayEngagementCount = 0U;
      tapeSpinUpSamplesRemaining = 0U;
      tapeSpinUpRewindRestored = false;
      tapeSpinUpRemoteArmed = false;
      stopDemo();
      snapshotLoadFlag = true;
      // Normal snapshot files do not include complete external I/O state,
      // therefore the historical load path intentionally resets it.
      resetFloppyDrives(true);
      ideInterface->reset(3);
      z80.closeAllFiles();
#ifdef ENABLE_MIDI_PORT
      midiPortWriteCallback((void *) this, 0xF6, 0x00);
#endif
    }
    else {
      // Rewind stays on the same live timeline. Do not trigger the normal
      // post-snapshot keyboard clear or destructive external-I/O reset.
      snapshotLoadFlag = false;
    }
    try {
#ifdef ENABLE_SDEXT
      if (!(version & 0x00010000)) {
        // reset and disable SDExt if the snapshot is from an old version
        sdext.reset(2);
        sdext.setEnabled(false);
        sdext.openROMFile((char *) 0);
      }
#endif
      bool      haveSIDState = bool(version & 0x00020000);
#ifdef ENABLE_RESID
      if (!haveSIDState) {
        if (sid)
          sid->reset();
        if (sidEnabled) {
          setCallback(&sidCallback, this, false);
          sidEnabled = false;
        }
        sidAddressRegister = 0x00;
      }
#endif
      version = version & 0xFFFCFFFFU;
      uint8_t   p0, p1, p2, p3;
      p0 = buf.readByte();
      p1 = buf.readByte();
      p2 = buf.readByte();
      p3 = buf.readByte();
      pageTable[0] = p0;
      memory.setPage(0, p0);
      pageTable[1] = p1;
      memory.setPage(1, p1);
      pageTable[2] = p2;
      memory.setPage(2, p2);
      pageTable[3] = p3;
      memory.setPage(3, p3);
      memoryWaitMode = buf.readByte() & 3;
      setMemoryWaitTiming();
      uint32_t  tmpCPUFrequency = buf.readUInt32();
      uint32_t  tmpDaveFrequency = buf.readUInt32();
      uint32_t  tmpNickFrequency = buf.readUInt32();
      if (version >= 0x01000003) {
        (void) buf.readUInt32();        // waitCycleCnt (ignored)
        (void) buf.readUInt32();        // videoMemoryLatency (ignored)
        if (version >= 0x01000004) {
          (void) buf.readUInt32();      // videoMemoryLatency_M1 (ignored)
          (void) buf.readUInt32();      // videoMemoryLatency_IO (ignored)
        }
      }
      else if (version < 0x01000002) {
        (void) buf.readUInt32();        // was videoMemoryLatency
      }
      (void) buf.readBoolean();         // memoryTimingEnabled (ignored)
      int64_t   tmp[2];
      tmp[0] = buf.readInt64();
      if (version < 0x01000002)
        (void) buf.readInt64();         // was cpuSyncToNickCnt
      tmp[1] = buf.readInt64();
      if (tmpCPUFrequency == cpuFrequency &&
          tmpDaveFrequency == daveFrequency &&
          tmpNickFrequency == nickFrequency) {
        cpuCyclesRemaining = tmp[0] - 1L;       // -1 for compatibility
        daveCyclesRemaining = tmp[1] - 1L;
      }
      else {
        cpuCyclesRemaining = -1L;
        daveCyclesRemaining = -1L;
      }
      if (version >= 0x01000001) {
        ioPorts.writeDebug(0x44, uint8_t(buf.readBoolean()) << 7);
        for (int i = 0; i < 4; i++)
          spectrumEmulatorIOPorts[i] = buf.readByte();
        cmosMemoryRegisterSelect = buf.readByte();
        prvRTCTime = buf.readInt64();
        for (int i = 0; i < 64; i++)
          cmosMemory[i] = buf.readByte();
      }
      else {
        // loading snapshot saved by old version without Spectrum emulator
        // and real time clock support
        ioPorts.writeDebug(0x44, 0x00);
        for (int i = 0; i < 4; i++)
          spectrumEmulatorIOPorts[i] = 0xFF;
        resetCMOSMemory();
      }
      if (version >= 0x01000005) {
        mouseEmulationEnabled = buf.readBoolean();
        prvB7PortState = buf.readByte();
        mouseTimer = buf.readUInt32();
        mouseData = buf.readUInt64();
        if (mouseTimer)
          setCallback(&mouseTimerCallback, this, true);
        else
          dave.clearMouseInput();
      }
      else {
        // snapshot from old version without mouse emulation
        mouseEmulationEnabled = false;
        prvB7PortState = 0x00;
        mouseTimer = 0U;
        mouseData = 0ULL;
        dave.setMouseInput(0xFF);
      }
      mouseDeltaX = 0;
      mouseDeltaY = 0;
      mouseButtonState = 0x00;
      mouseWheelDelta = 0x00;
      if (haveSIDState) {
#ifdef ENABLE_RESID
        bool    sidEnabled_ = buf.readBoolean();
        uint8_t sidAddressRegister_ = buf.readByte() & 0x1F;
        if (!sidModel) {
          sidEnabled_ = false;
          sidAddressRegister_ = 0x00;
        }
        if (sidEnabled_ != sidEnabled) {
          setCallback(&sidCallback, this, sidEnabled_);
          sidEnabled = sidEnabled_;
        }
        sidAddressRegister = sidAddressRegister_;
#else
        (void) buf.readBoolean();
        (void) buf.readByte();
#endif
      }
      if (buf.getPosition() != buf.getDataSize()) {
        throw Ep128Emu::Exception("trailing garbage at end of "
                                  "ep128 snapshot data");
      }
    }
    catch (...) {
      this->reset(true);
      throw;
    }
  }

  void Ep128VM::loadMachineConfiguration(Ep128Emu::File::Buffer& buf)
  {
    if (cbmIEC)
      throw Ep128Emu::Exception("Disable CBM-MFT before snapshot or demo operations");
    buf.setPosition(0);
    // check version number
    unsigned int  version = buf.readUInt32();
    if (!(version >= 0x01000000 && version <= 0x01000002)) {
      buf.setPosition(buf.getDataSize());
      throw Ep128Emu::Exception("incompatible ep128 "
                                "machine configuration format");
    }
    try {
      setCPUFrequency(buf.readUInt32());
      setSoundClockFrequency(buf.readUInt32());
      setVideoFrequency(buf.readUInt32());
      if (version >= 0x01000001) {
        uint32_t  tmpWaitCycleCnt = buf.readUInt32();
        uint32_t  tmpVideoMemoryLatency = buf.readUInt32();
        uint32_t  tmpVideoMemoryLatency_M1 = tmpVideoMemoryLatency - 2461U;
        uint32_t  tmpVideoMemoryLatency_IO = tmpVideoMemoryLatency + 2461U;
        if (version >= 0x01000002) {
          tmpVideoMemoryLatency_M1 = buf.readUInt32();
          tmpVideoMemoryLatency_IO = buf.readUInt32();
        }
        waitCycleCnt = int(tmpWaitCycleCnt);
        videoMemoryLatency = int(tmpVideoMemoryLatency);
        videoMemoryLatency_M1 = int(tmpVideoMemoryLatency_M1);
        videoMemoryLatency_IO = int(tmpVideoMemoryLatency_IO);
        updateTimingParameters();
      }
      else {
        (void) buf.readUInt32();        // was videoMemoryLatency
      }
      setEnableMemoryTimingEmulation(buf.readBoolean());
      if (buf.getPosition() != buf.getDataSize())
        throw Ep128Emu::Exception("trailing garbage at end of "
                                  "ep128 machine configuration data");
    }
    catch (...) {
      this->reset(true);
      throw;
    }
  }

  void Ep128VM::loadDemo(Ep128Emu::File::Buffer& buf)
  {
    if (cbmIEC)
      throw Ep128Emu::Exception("Disable CBM-MFT before snapshot or demo operations");
    buf.setPosition(0);
    // check version number
    unsigned int  version = buf.readUInt32();
#if 0
    if (version != 0x0002000B) {
      buf.setPosition(buf.getDataSize());
      throw Ep128Emu::Exception("incompatible ep128 demo format");
    }
#endif
    (void) version;
    // turn off tape motor, stop any previous demo recording or playback,
    // and reset keyboard state
    remoteControlState = 0x00;
    setTapeMotorState(false);
    dave.setTapeInput(0, 0);
    stopDemo();
    for (int i = 0; i < 128; i++)
      dave.setKeyboardState(i, 0);
    // floppy and IDE emulation are disabled while recording or playing demo
    resetFloppyDrives(false);
    ideInterface->reset(0);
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

  class ChunkType_Ep128VMConfig : public Ep128Emu::File::ChunkTypeHandler {
   private:
    Ep128VM&  ref;
   public:
    ChunkType_Ep128VMConfig(Ep128VM& ref_)
      : Ep128Emu::File::ChunkTypeHandler(),
        ref(ref_)
    {
    }
    virtual ~ChunkType_Ep128VMConfig()
    {
    }
    virtual Ep128Emu::File::ChunkType getChunkType() const
    {
      return Ep128Emu::File::EP128EMU_CHUNKTYPE_VM_CONFIG;
    }
    virtual void processChunk(Ep128Emu::File::Buffer& buf)
    {
      ref.loadMachineConfiguration(buf);
    }
  };

#ifdef ENABLE_A02_2DFX
  struct A02SnapshotLoad {
    Ep128Emu::File::Buffer bytes;
    std::unique_ptr<Ep128Emu::A02TwoDFX> device;
    uint32_t phaseLow;
    int32_t phaseHigh;
    bool present;
    explicit A02SnapshotLoad(Ep128Emu::File& f)
      : phaseLow(0), phaseHigh(0),
        present(f.getChunkData(Ep128Emu::File::EP128EMU_CHUNKTYPE_2DFX_STATE, bytes))
    {
      prepare();
    }
    void prepare()
    {
      if (!present || device)
        return;
      bytes.setPosition(0);
      phaseLow = bytes.readUInt32();
      phaseHigh = bytes.readInt32();
      std::unique_ptr<Ep128Emu::A02TwoDFX> candidate(
          new Ep128Emu::A02TwoDFX(TWODFX_EMU_ENTERPRISE));
      candidate->loadSnapshot(bytes);
      device.swap(candidate);
    }
  };
#endif

  class ChunkType_Ep128VMSnapshot : public Ep128Emu::File::ChunkTypeHandler {
   private:
    Ep128VM&  ref;
#ifdef ENABLE_A02_2DFX
    std::shared_ptr<A02SnapshotLoad> a02;
#endif
   public:
    ChunkType_Ep128VMSnapshot(Ep128VM& ref_
#ifdef ENABLE_A02_2DFX
                            , const std::shared_ptr<A02SnapshotLoad>& state
#endif
                            )
      : Ep128Emu::File::ChunkTypeHandler(), ref(ref_)
#ifdef ENABLE_A02_2DFX
        , a02(state)
#endif
    {
    }
    virtual ~ChunkType_Ep128VMSnapshot()
    {
    }
    virtual Ep128Emu::File::ChunkType getChunkType() const
    {
      return Ep128Emu::File::EP128EMU_CHUNKTYPE_VM_STATE;
    }
    virtual void processChunk(Ep128Emu::File::Buffer& buf)
    {
#ifdef ENABLE_A02_2DFX
      a02->prepare();
#endif
      ref.loadState(buf);
#ifdef ENABLE_A02_2DFX
      ref.restoreA02Snapshot(a02->device.get(), a02->phaseLow, a02->phaseHigh);
      a02->device.reset();
#endif
    }
  };

  class ChunkType_DemoStream : public Ep128Emu::File::ChunkTypeHandler {
   private:
    Ep128VM&  ref;
   public:
    ChunkType_DemoStream(Ep128VM& ref_)
      : Ep128Emu::File::ChunkTypeHandler(),
        ref(ref_)
    {
    }
    virtual ~ChunkType_DemoStream()
    {
    }
    virtual Ep128Emu::File::ChunkType getChunkType() const
    {
      return Ep128Emu::File::EP128EMU_CHUNKTYPE_DEMO_STREAM;
    }
    virtual void processChunk(Ep128Emu::File::Buffer& buf)
    {
      ref.loadDemo(buf);
    }
  };

  void Ep128VM::registerChunkTypes(Ep128Emu::File& f)
  {
    if (cbmIEC)
      throw Ep128Emu::Exception("Disable CBM-MFT before snapshot or demo operations");
#ifdef ENABLE_A02_2DFX
    std::shared_ptr<A02SnapshotLoad> a02(new A02SnapshotLoad(f));
#endif
    ChunkType_Ep128VMConfig   *p1 = (ChunkType_Ep128VMConfig *) 0;
    ChunkType_Ep128VMSnapshot *p2 = (ChunkType_Ep128VMSnapshot *) 0;
    ChunkType_DemoStream      *p3 = (ChunkType_DemoStream *) 0;

    try {
      p1 = new ChunkType_Ep128VMConfig(*this);
      f.registerChunkType(p1);
      p1 = (ChunkType_Ep128VMConfig *) 0;
      p2 = new ChunkType_Ep128VMSnapshot(*this
#ifdef ENABLE_A02_2DFX
                                       , a02
#endif
                                       );
      f.registerChunkType(p2);
      p2 = (ChunkType_Ep128VMSnapshot *) 0;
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
    ioPorts.registerChunkType(f);
    z80.registerChunkType(f);
    memory.registerChunkType(f);
    dave.registerChunkType(f);
    nick.registerChunkType(f);
#ifdef ENABLE_SDEXT
    sdext.registerChunkType(f);
#endif
#ifdef ENABLE_RESID
    if (sid)
      sid->registerChunkType(f);
#endif
  }

}       // namespace Ep128

