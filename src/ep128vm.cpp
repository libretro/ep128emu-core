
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
#include "z80/z80.hpp"
#include "memory.hpp"
#include "ioports.hpp"
#include "dave.hpp"
#include "nick.hpp"
#include "soundio.hpp"
#include "display.hpp"
#include "vm.hpp"
#include "ep128vm.hpp"
#include "rtc_battery.hpp"
#ifndef EP128EMU_LIBRETRO_CORE
#include "cbm_quickload.hpp"
#else
#include "../gui/sha256.hpp"
#endif
#include "disk_media.hpp"
#include "debuglib.hpp"
#include "videorec.hpp"
#include "ide.hpp"
#ifdef ENABLE_SDEXT
#  include "sdext.hpp"
#endif
#ifdef ENABLE_RESID
#  include "resid/sid.hpp"
#endif

#include <vector>
#include <ctime>

namespace Ep128 {

  inline void Ep128VM::updateCPUCycles(int cycles)
  {
    cpuCyclesRemaining -= (int64_t(cycles) << 32);
  }

  EP128EMU_REGPARM1 void Ep128VM::videoMemoryWait()
  {
    cpuCyclesRemaining -= (int64_t(2) << 32);   // 2 cycles
    uint32_t  tmp = uint32_t((uint64_t(cpuCyclesRemaining)
                              * nickCyclesPerCPUCycleD2) >> 45) & 0x0003FFFFU;
    cpuCyclesRemaining -= ((int64_t(videoMemoryWaitMult)
                            * int32_t(tmp + videoMemoryWaitCycles))
                           & (int64_t(-1) << 31));
  }

  EP128EMU_REGPARM1 void Ep128VM::videoMemoryWait_M1()
  {
    cpuCyclesRemaining -= (int64_t(3) << 31);   // 1.5 cycles
    uint32_t  tmp = uint32_t((uint64_t(cpuCyclesRemaining)
                              * nickCyclesPerCPUCycleD2) >> 45) & 0x0003FFFFU;
    cpuCyclesRemaining -= ((int64_t(videoMemoryWaitMult)
                            * int32_t(tmp + videoMemoryWaitCycles_M1))
                           & (int64_t(-1) << 31));
  }

  EP128EMU_REGPARM1 void Ep128VM::videoMemoryWait_IO()
  {
    // -1 cycle (3 is needed, but Z80_::doIn()/doOut() already waits 4)
    cpuCyclesRemaining += (int64_t(1) << 32);
    uint32_t  tmp = uint32_t((uint64_t(cpuCyclesRemaining)
                              * nickCyclesPerCPUCycleD2) >> 45) & 0x0003FFFFU;
    cpuCyclesRemaining -= ((int64_t(videoMemoryWaitMult)
                            * int32_t(tmp + videoMemoryWaitCycles_IO))
                           & (int64_t(-1) << 31));
  }

  Ep128VM::Z80_::Z80_(Ep128VM& vm_)
    : Z80(),
      vm(vm_),
      defaultDeviceIsFILE(true)
  {
  }

  Ep128VM::Z80_::~Z80_()
  {
    closeAllFiles();
  }

  EP128EMU_REGPARM1 void Ep128VM::Z80_::executeInterrupt()
  {
    if (vm.spectrumEmulatorEnabled) {
      vm.spectrumEmulatorIOPorts[0] = 0xFF;
      vm.spectrumEmulatorIOPorts[1] = 0xFF;
      vm.spectrumEmulatorIOPorts[2] = 0xFF;
      vm.spectrumEmulatorIOPorts[3] = 0x1F;
      this->NMI_();
    }
    Z80::executeInterrupt();
  }

  EP128EMU_REGPARM2 uint8_t Ep128VM::Z80_::readMemory(uint16_t addr)
  {
    if (vm.memoryTimingEnabled) {
      if (vm.pageTable[addr >> 14] < 0xFC)
        vm.cpuCyclesRemaining -= vm.memoryWaitCycles;
      else
        vm.videoMemoryWait();
    }
    else {
      vm.cpuCyclesRemaining -= (int64_t(3) << 32);
    }
    return vm.memory.read(addr);
  }

  EP128EMU_REGPARM2 uint16_t Ep128VM::Z80_::readMemoryWord(uint16_t addr)
  {
    if (vm.memoryTimingEnabled) {
      if (vm.pageTable[addr >> 14] < 0xFC)
        vm.cpuCyclesRemaining -= vm.memoryWaitCycles;
      else
        vm.videoMemoryWait();
      if (vm.pageTable[((addr + 1) & 0xFFFF) >> 14] < 0xFC)
        vm.cpuCyclesRemaining -= vm.memoryWaitCycles;
      else
        vm.videoMemoryWait();
    }
    else {
      vm.cpuCyclesRemaining -= (int64_t(6) << 32);
    }
    uint16_t  retval = vm.memory.read(addr);
    retval |= (uint16_t(vm.memory.read((addr + 1) & 0xFFFF) << 8));
    return retval;
  }

  EP128EMU_REGPARM1 uint8_t Ep128VM::Z80_::readOpcodeFirstByte()
  {
    uint16_t  addr = uint16_t(R.PC.W.l);
    if (vm.memoryTimingEnabled) {
      if (vm.pageTable[addr >> 14] < 0xFC)
        vm.cpuCyclesRemaining -= vm.memoryWaitCycles_M1;
      else
        vm.videoMemoryWait_M1();
    }
    else {
      vm.cpuCyclesRemaining -= (int64_t(4) << 32);
    }
    if (!vm.singleStepMode)
      return vm.memory.readOpcode(addr);
    // single step mode
    return vm.checkSingleStepModeBreak();
  }

  EP128EMU_REGPARM2 uint8_t Ep128VM::Z80_::readOpcodeSecondByte(
      const bool *invalidOpcodeTable)
  {
    uint16_t  addr = (uint16_t(R.PC.W.l) + uint16_t(1)) & uint16_t(0xFFFF);
    if (invalidOpcodeTable) {
      uint8_t b = vm.memory.readNoDebug(addr);
      if (EP128EMU_UNLIKELY(invalidOpcodeTable[b]))
        return b;
    }
    if (vm.memoryTimingEnabled) {
      if (vm.pageTable[addr >> 14] < 0xFC)
        vm.cpuCyclesRemaining -= vm.memoryWaitCycles_M1;
      else
        vm.videoMemoryWait_M1();
    }
    else {
      vm.cpuCyclesRemaining -= (int64_t(4) << 32);
    }
    return vm.memory.readOpcode(addr);
  }

  EP128EMU_REGPARM2 uint8_t Ep128VM::Z80_::readOpcodeByte(int offset)
  {
    uint16_t  addr = uint16_t((int(R.PC.W.l) + offset) & 0xFFFF);
    if (vm.memoryTimingEnabled) {
      if (vm.pageTable[addr >> 14] < 0xFC)
        vm.cpuCyclesRemaining -= vm.memoryWaitCycles;
      else
        vm.videoMemoryWait();
    }
    else {
      vm.cpuCyclesRemaining -= (int64_t(3) << 32);
    }
    return vm.memory.readOpcode(addr);
  }

  EP128EMU_REGPARM2 uint16_t Ep128VM::Z80_::readOpcodeWord(int offset)
  {
    uint16_t  addr = uint16_t((int(R.PC.W.l) + offset) & 0xFFFF);
    if (vm.memoryTimingEnabled) {
      if (vm.pageTable[addr >> 14] < 0xFC)
        vm.cpuCyclesRemaining -= vm.memoryWaitCycles;
      else
        vm.videoMemoryWait();
      if (vm.pageTable[((addr + 1) & 0xFFFF) >> 14] < 0xFC)
        vm.cpuCyclesRemaining -= vm.memoryWaitCycles;
      else
        vm.videoMemoryWait();
    }
    else {
      vm.cpuCyclesRemaining -= (int64_t(6) << 32);
    }
    uint16_t  retval = vm.memory.readOpcode(addr);
    retval |= (uint16_t(vm.memory.readOpcode((addr + 1) & 0xFFFF) << 8));
    return retval;
  }

  EP128EMU_REGPARM3 void Ep128VM::Z80_::writeMemory(uint16_t addr,
                                                    uint8_t value)
  {
    if (vm.memoryTimingEnabled) {
      if (vm.pageTable[addr >> 14] < 0xFC)
        vm.cpuCyclesRemaining -= vm.memoryWaitCycles;
      else
        vm.videoMemoryWait();
    }
    else {
      vm.cpuCyclesRemaining -= (int64_t(3) << 32);
    }
    vm.memory.write(addr, value);
    if (vm.spectrumEmulatorEnabled) {
      uint32_t  tmp = uint32_t(addr) & 0x3FFFU;
      tmp = tmp | (uint32_t(vm.pageTable[addr >> 14]) << 14);
      if (tmp >= 0x3F9800U && tmp <= 0x3F9AFFU)
        vm.spectrumEmulatorNMI_AttrWrite(tmp, value);
    }
  }

  EP128EMU_REGPARM3 void Ep128VM::Z80_::writeMemoryWord(uint16_t addr,
                                                        uint16_t value)
  {
    if (vm.spectrumEmulatorEnabled) {
      writeMemory(addr, uint8_t(value) & 0xFF);
      writeMemory((addr + 1) & 0xFFFF, uint8_t(value >> 8));
      return;
    }
    if (vm.memoryTimingEnabled) {
      if (vm.pageTable[addr >> 14] < 0xFC)
        vm.cpuCyclesRemaining -= vm.memoryWaitCycles;
      else
        vm.videoMemoryWait();
      if (vm.pageTable[((addr + 1) & 0xFFFF) >> 14] < 0xFC)
        vm.cpuCyclesRemaining -= vm.memoryWaitCycles;
      else
        vm.videoMemoryWait();
    }
    else {
      vm.cpuCyclesRemaining -= (int64_t(6) << 32);
    }
    vm.memory.write(addr, uint8_t(value) & 0xFF);
    vm.memory.write((addr + 1) & 0xFFFF, uint8_t(value >> 8));
  }

  EP128EMU_REGPARM2 void Ep128VM::Z80_::pushWord(uint16_t value)
  {
    vm.cpuCyclesRemaining -= (int64_t(1) << 32);
    R.SP.W -= 2;
    uint16_t  addr = R.SP.W;
    if (vm.spectrumEmulatorEnabled) {
      writeMemory((addr + 1) & 0xFFFF, uint8_t(value >> 8));
      writeMemory(addr, uint8_t(value) & 0xFF);
      return;
    }
    if (vm.memoryTimingEnabled) {
      if (vm.pageTable[((addr + 1) & 0xFFFF) >> 14] < 0xFC)
        vm.cpuCyclesRemaining -= vm.memoryWaitCycles;
      else
        vm.videoMemoryWait();
      if (vm.pageTable[addr >> 14] < 0xFC)
        vm.cpuCyclesRemaining -= vm.memoryWaitCycles;
      else
        vm.videoMemoryWait();
    }
    else {
      vm.cpuCyclesRemaining -= (int64_t(6) << 32);
    }
    vm.memory.write((addr + 1) & 0xFFFF, uint8_t(value >> 8));
    vm.memory.write(addr, uint8_t(value) & 0xFF);
  }

  EP128EMU_REGPARM3 void Ep128VM::Z80_::doOut(uint16_t addr, uint8_t value)
  {
    vm.cpuCyclesRemaining -= (int64_t(3) << 32);
    if (vm.cpuCyclesRemaining < -(vm.cpuCyclesPerNickCycle))
      vm.runDevices();
    vm.cpuCyclesRemaining -= (int64_t(1) << 32);
    vm.ioPorts.write(addr, value);
  }

  EP128EMU_REGPARM2 uint8_t Ep128VM::Z80_::doIn(uint16_t addr)
  {
    vm.cpuCyclesRemaining -= (int64_t(3) << 32);
    if (vm.cpuCyclesRemaining < -(vm.cpuCyclesPerNickCycle))
      vm.runDevices();
    vm.cpuCyclesRemaining -= (int64_t(1) << 32);
    return vm.ioPorts.read(addr);
  }

  EP128EMU_REGPARM1 void Ep128VM::Z80_::updateCycle()
  {
    vm.cpuCyclesRemaining -= (int64_t(1) << 32);
  }

  EP128EMU_REGPARM2 void Ep128VM::Z80_::updateCycles(int cycles)
  {
    vm.updateCPUCycles(cycles);
  }

  EP128EMU_REGPARM1 void Ep128VM::Z80_::tapePatch()
  {
    uint8_t n;
    if (!((R.PC.W.l & 0x3FFF) < 0x3FFC &&
          vm.memory.isSegmentROM(vm.memory.getPage(uint8_t(R.PC.W.l >> 14))) &&
          vm.readMemory(uint16_t(R.PC.W.l + 2), true) == 0xFE &&
          (n = vm.readMemory(uint16_t(R.PC.W.l + 3), true)) < 0x10)) {
      return;
    }
    // Handle device queries below the series guard. Ordinary recordings
    // end at the last replayable tick before the guest sees host state.
    if (vm.rewindRenderMode && vm.fileIOEnabled &&
        !vm.isRecordingDemo && !vm.isPlayingDemo) {
      throw Ep128Emu::Exception(
          "Rewind reconstruction encountered host FILE: I/O; history discarded");
    }
    // These are pure FILE: driver queries, not external I/O. Playback uses
    // the recorded answer without changing the user's host configuration.
    if (vm.demoPartMode && (vm.isRecordingDemo || vm.isPlayingDemo) &&
        n >= 0x0E) {
      if (vm.isPlayingDemo) {
        if (n == 0x0E) R.AF.B.h = uint8_t(vm.demoPartDefaultFILE);
        else if (vm.demoPartFileIOEnabled) vm.demoPartDefaultFILE = bool(R.AF.B.h);
      }
      else if (vm.fileIOEnabled) {
        if (n == 0x0E) R.AF.B.h = uint8_t(defaultDeviceIsFILE);
        else defaultDeviceIsFILE = bool(R.AF.B.h);
      }
      else if (n == 0x0E) R.AF.B.h = 0;
      return;
    }
    if (n >= 0x01 && n <= 0x0C) {
      if (vm.seriesRecording && vm.isRecordingDemo && vm.fileIOEnabled)
        vm.finishSeriesPart(true);  // commit before any host side effect
      if (vm.demoPartEnded) {
        R.AF.B.h = uint8_t(n <= 0x0B ? 0xE7 : 0);
        return; // an in-flight ED FE must never reach the host after EOF
      }
      if (vm.demoPartMode && vm.isPlayingDemo && vm.demoPartFileIOEnabled) {
        vm.seriesPlayback = false;
        vm.demoPartEnded = true;
        vm.seriesInternal = true;
        vm.stopDemoPlayback();
        vm.seriesInternal = false;
        throw Ep128Emu::Exception("Unexpected FILE: operation inside demo part");
      }
    }
    // Finish ordinary capture before a FILE: call needs real host state.
    // Playback keeps the original guard for existing demo files.
    if (vm.fileIOEnabled && vm.isRecordingDemo &&
        ((n >= 0x01 && n <= 0x0C) ||
         (n == 0x0E && defaultDeviceIsFILE) ||
         (n == 0x0F && bool(R.AF.B.h) != defaultDeviceIsFILE))) {
      // Legacy EOF is consumed on the next NICK tick, before this host call.
      if (vm.demoTimeCnt) --vm.demoTimeCnt;
      vm.stopDemoRecording(true);
    }
    if ((!vm.fileIOEnabled) | vm.isRecordingDemo | vm.isPlayingDemo) {
      // file I/O is disabled while recording or playing demo
      if (n != 0x0F)
        R.AF.B.h = uint8_t((n >= 0x01 && n <= 0x0B) ? 0xE7 : 0x00);
      return;
    }
    // This sequence invalidates snapshots across every real FILE: operation,
    // even when the guest receives an error or simply reads/seeks.
    if (n >= 0x01 && n <= 0x0F)
      vm.rewindHostIOEpoch++;
    std::map< uint8_t, std::FILE * >::iterator  i_ = fileChannels.end();
    if (n >= 0x01 && n <= 0x0B) {
      i_ = fileChannels.find(uint8_t(R.AF.B.h));
      if ((n < 0x03) != (i_ == fileChannels.end())) {
        // 0xF9 = channel already exists
        // 0xFB = channel does not exist
        R.AF.B.h = (n < 0x03 ? 0xF9 : 0xFB);
        return;
      }
    }
    switch (n) {
    case 0x00:                          // INTERRUPT
      R.AF.B.h = 0x00;
      break;
    case 0x01:                          // OPEN CHANNEL
    case 0x02:                          // CREATE CHANNEL
      {
        std::string fileName;
        uint16_t    nameAddr = uint16_t(R.DE.W);
        uint8_t     nameLen = vm.readMemory(nameAddr, true);
        while (nameLen) {
          nameAddr = (nameAddr + 1) & 0xFFFF;
          char  c = char(vm.readMemory(nameAddr, true));
          if (c == '\0')
            break;
          fileName += c;
          nameLen--;
        }
        uint8_t   chn = uint8_t(R.AF.B.h);
        std::FILE *f = (std::FILE *) 0;
        R.AF.B.h = 0x00;
        try {
#ifndef EP128EMU_LIBRETRO_CORE
          // One-shot original driver via ordinary EXOS FILE: channels.
          // Leave normal working directory and original bundle unchanged.
          using namespace Ep128EmuCbmQuickLoad;
#endif
          bool quickAlias = false;
#ifndef EP128EMU_LIBRETRO_CORE
          if (n == 0x01 && vm.cbmQuickLoadState == Running &&
              vm.cbmQuickLoadFileState == Armed) {
            std::string aliasName(fileName);
            Ep128Emu::stringToLowerCase(aliasName);
            quickAlias = (aliasName == "cbm.ext");
          }
#endif
          int err;
#ifndef EP128EMU_LIBRETRO_CORE
          if (quickAlias) {
            f = vm.cbmQuickLoadFile.release();
            vm.cbmQuickLoadFileState = f ? Opened : FileError;
            vm.cbmQuickLoadChannel = f ? int(chn) : -1;
            err = f ? 0 : -5;
          }
          else
#endif
            err = vm.openFileInWorkingDirectory(
                            f, fileName, (n == 0x01 ? "r+b" : "w+b"));
          if (err == -5) {
            if (n == 0x01 && !quickAlias) {
              // if opening the file in RW mode failed,
              // try again in read only mode
              f = Ep128Emu::fileOpen(fileName.c_str(), "rb");
              err = (!f ? err : 0);
            }
          }
          if (err == 0) {
            fileChannels.insert(std::pair< uint8_t, std::FILE * >(chn, f));
          }
          else {
            switch (err) {
            case -2:
              R.AF.B.h = 0xA6;
              break;
            case -3:
              R.AF.B.h = 0xCF;
              break;
            case -4:
            case -5:
              R.AF.B.h = 0xA1;
              break;
            default:
              R.AF.B.h = 0xBA;
            }
          }
        }
        catch (...) {
#ifndef EP128EMU_LIBRETRO_CORE
          if (vm.cbmQuickLoadChannel == int(chn) &&
              vm.cbmQuickLoadState == Ep128EmuCbmQuickLoad::Running) {
            vm.cbmQuickLoadFileState = Ep128EmuCbmQuickLoad::FileError;
            vm.cbmQuickLoadChannel = -1;
          }
#endif
          if (f)
            std::fclose(f);
          R.AF.B.h = 0xBA;
        }
      }
      break;
    case 0x03:                          // CLOSE CHANNEL
    case 0x04:                          // DESTROY CHANNEL (FIXME: same as 0x03)
      if (std::fclose((*i_).second) == 0)
        R.AF.B.h = 0x00;
      else
        R.AF.B.h = 0xE4;
#ifndef EP128EMU_LIBRETRO_CORE
      if (vm.cbmQuickLoadState == Ep128EmuCbmQuickLoad::Running &&
          vm.cbmQuickLoadChannel == int((*i_).first)) {
        vm.cbmQuickLoadFileState =
            R.AF.B.h == 0 ? Ep128EmuCbmQuickLoad::Closed :
                           Ep128EmuCbmQuickLoad::FileError;
        vm.cbmQuickLoadChannel = -1;
      }
#endif
      (*i_).second = (std::FILE *) 0;
      fileChannels.erase(i_);
      break;
    case 0x05:                          // READ CHARACTER
      {
        int   c = std::fgetc((*i_).second);
        R.AF.B.h = uint8_t(c != EOF ? 0x00 : 0xE4);
        R.BC.B.h = uint8_t(c & 0xFF);
      }
      break;
    case 0x06:                          // READ BLOCK
      R.AF.B.h = 0x00;
      while (R.BC.W != 0x0000) {
        int     c = std::fgetc((*i_).second);
        if (c == EOF) {
          R.AF.B.h = 0xE4;
          break;
        }
        writeUserMemory(uint16_t(R.DE.W), uint8_t(c & 0xFF));
        R.DE.W = (R.DE.W + 1) & 0xFFFF;
        R.BC.W = (R.BC.W - 1) & 0xFFFF;
      }
      break;
    case 0x07:                          // WRITE CHARACTER
      if (std::fputc(R.BC.B.h, (*i_).second) != EOF)
        R.AF.B.h = 0x00;
      else
        R.AF.B.h = 0xE4;
      if (std::fseek((*i_).second, 0L, SEEK_CUR) < 0)
        R.AF.B.h = 0xE4;
      break;
    case 0x08:                          // WRITE BLOCK
      R.AF.B.h = 0x00;
      while (R.BC.W != 0x0000) {
        uint8_t c = readUserMemory(uint16_t(R.DE.W));
        if (std::fputc(c, (*i_).second) == EOF) {
          R.AF.B.h = 0xE4;
          break;
        }
        R.DE.W = (R.DE.W + 1) & 0xFFFF;
        R.BC.W = (R.BC.W - 1) & 0xFFFF;
      }
      if (std::fseek((*i_).second, 0L, SEEK_CUR) < 0)
        R.AF.B.h = 0xE4;
      break;
    case 0x09:                          // CHANNEL READ STATUS
      R.BC.B.l = uint8_t(std::feof((*i_).second) == 0 ? 0x00 : 0xFF);
      R.AF.B.h = 0x00;
      break;
    case 0x0A:                          // SET/GET CHANNEL STATUS
      {
        long    filePos, fileSize;
        if (!(R.BC.B.l & 0x01)) {
          R.BC.B.l = 0x00;
          // if not setting a new file position, save the original position
          if ((filePos = std::ftell((*i_).second)) < 0L) {
            R.AF.B.h = 0xA1;            // invalid file attributes
            break;
          }
        }
        else {
          R.BC.B.l = 0x00;
          filePos = long(readUserMemory(uint16_t(R.DE.W)))
                    | (long(readUserMemory(uint16_t(R.DE.W + 1))) << 8)
                    | (long(readUserMemory(uint16_t(R.DE.W + 2))) << 16)
                    | (long(readUserMemory(uint16_t(R.DE.W + 3))) << 24);
          if (filePos & long(0x80000000UL)) {
            R.AF.B.h = 0xAE;            // negative position: invalid parameter
            break;
          }
        }
        // get file size
        if (std::fseek((*i_).second, 0L, SEEK_END) != 0 ||
            (fileSize = std::ftell((*i_).second)) < 0L) {
          R.AF.B.h = 0xA1;
          break;
        }
        // set or restore file position
        if (filePos > fileSize && filePos >= 0x02000000L) {
          R.AF.B.h = 0xAE;              // invalid parameter
          break;
        }
        if (std::fseek((*i_).second, filePos, SEEK_SET) != 0) {
          R.AF.B.h = 0xA1;
          break;
        }
        writeUserMemory(uint16_t(R.DE.W), uint8_t(filePos & 0xFFL));
        writeUserMemory(uint16_t(R.DE.W + 1), uint8_t((filePos >> 8) & 0xFFL));
        writeUserMemory(uint16_t(R.DE.W + 2), uint8_t((filePos >> 16) & 0xFFL));
        writeUserMemory(uint16_t(R.DE.W + 3), uint8_t((filePos >> 24) & 0xFFL));
        writeUserMemory(uint16_t(R.DE.W + 4), uint8_t(fileSize & 0xFFL));
        writeUserMemory(uint16_t(R.DE.W + 5), uint8_t((fileSize >> 8) & 0xFFL));
        writeUserMemory(uint16_t(R.DE.W + 6),
                        uint8_t((fileSize >> 16) & 0xFFL));
        writeUserMemory(uint16_t(R.DE.W + 7),
                        uint8_t((fileSize >> 24) & 0xFFL));
        R.AF.B.h = 0x00;
        R.BC.B.l = 0x03;                // file position and size are valid
      }
      break;
    case 0x0B:                          // SPECIAL FUNCTION
      R.AF.B.h = 0xE7;
      break;
    case 0x0C:                          // INITIALIZATION
#ifndef EP128EMU_LIBRETRO_CORE
      if (vm.cbmQuickLoadState == Ep128EmuCbmQuickLoad::Running &&
          vm.cbmQuickLoadFileState == Ep128EmuCbmQuickLoad::Opened) {
        vm.cbmQuickLoadFileState = Ep128EmuCbmQuickLoad::FileError;
        vm.cbmQuickLoadChannel = -1;
      }
#endif
      closeAllFiles();
      R.AF.B.h = 0x00;
      break;
    case 0x0D:                          // BUFFER MOVED
      R.AF.B.h = 0x00;
      break;
    case 0x0E:                          // get if default device is 'FILE:'
      R.AF.B.h = uint8_t(defaultDeviceIsFILE);
      break;
    case 0x0F:                          // set if default device is 'FILE:'
      defaultDeviceIsFILE = (R.AF.B.h != 0x00);
      break;
    default:
      R.AF.B.h = 0xE7;
    }
  }

  uint8_t Ep128VM::Z80_::readUserMemory(uint16_t addr)
  {
    uint8_t   segment = vm.memory.readRaw(0x003FFFFCU | uint32_t(addr >> 14));
    uint32_t  addr_ = (uint32_t(segment) << 14) | uint32_t(addr & 0x3FFF);
    return vm.memory.readRaw(addr_);
  }

  void Ep128VM::Z80_::writeUserMemory(uint16_t addr, uint8_t value)
  {
    uint8_t   segment = vm.memory.readRaw(0x003FFFFCU | uint32_t(addr >> 14));
    uint32_t  addr_ = (uint32_t(segment) << 14) | uint32_t(addr & 0x3FFF);
    vm.memory.writeRaw(addr_, value);
  }

  void Ep128VM::Z80_::closeAllFiles()
  {
    std::map< uint8_t, std::FILE * >::iterator  i;
    for (i = fileChannels.begin(); i != fileChannels.end(); i++) {
      if ((*i).second != (std::FILE *) 0) {
        std::fclose((*i).second);
        (*i).second = (std::FILE *) 0;
      }
    }
    fileChannels.clear();
  }

  // --------------------------------------------------------------------------

  Ep128VM::Memory_::Memory_(Ep128VM& vm_)
    : Memory(),
      vm(vm_)
  {
  }

  Ep128VM::Memory_::~Memory_()
  {
  }

  void Ep128VM::Memory_::breakPointCallback(bool isWrite,
                                            uint16_t addr, uint8_t value)
  {
    if (!vm.memory.checkIgnoreBreakPoint(vm.z80.getReg().PC.W.l)) {
      int     bpType = int(isWrite) + 1;
      if (!isWrite && uint16_t(vm.z80.getReg().PC.W.l) == addr)
        bpType = 0;
      vm.breakPointCallback(vm.breakPointCallbackUserData, bpType, addr, value);
    }
  }

  // --------------------------------------------------------------------------

  Ep128VM::IOPorts_::IOPorts_(Ep128VM& vm_)
    : IOPorts(),
      vm(vm_)
  {
  }

  Ep128VM::IOPorts_::~IOPorts_()
  {
  }

  void Ep128VM::IOPorts_::breakPointCallback(bool isWrite,
                                             uint16_t addr, uint8_t value)
  {
    if (!vm.memory.checkIgnoreBreakPoint(vm.z80.getReg().PC.W.l)) {
      vm.breakPointCallback(vm.breakPointCallbackUserData,
                            int(isWrite) + 5, addr, value);
    }
  }

  // --------------------------------------------------------------------------

  Ep128VM::Dave_::Dave_(Ep128VM& vm_)
    : Dave(),
      vm(vm_)
  {
  }

  Ep128VM::Dave_::~Dave_()
  {
  }

  void Ep128VM::Dave_::setMemoryPage(uint8_t page, uint8_t segment)
  {
    vm.pageTable[page] = segment;
    vm.memory.setPage(page, segment);
  }

  void Ep128VM::Dave_::setMemoryWaitMode(int mode)
  {
    mode = mode & 3;
    if (mode == int(vm.memoryWaitMode))
      return;
    vm.memoryWaitMode = uint8_t(mode);
    vm.setMemoryWaitTiming();
  }

  void Ep128VM::Dave_::setRemote1State(int state)
  {
    const uint8_t previousRemoteState = vm.remoteControlState;
    const bool previousMotorOn = vm.getIsTapeMotorOn();
    vm.remoteControlState =
        (vm.remoteControlState & 0x02) | uint8_t(bool(state));
    vm.setTapeMotorState(bool(vm.remoteControlState));
    vm.onTapeRemoteMotorTransition(previousMotorOn);
    vm.onTapeRemoteCommandChange(previousRemoteState);
  }

  void Ep128VM::Dave_::setRemote2State(int state)
  {
    const uint8_t previousRemoteState = vm.remoteControlState;
    const bool previousMotorOn = vm.getIsTapeMotorOn();
    vm.remoteControlState =
        (vm.remoteControlState & 0x01) | (uint8_t(bool(state)) << 1);
    vm.setTapeMotorState(bool(vm.remoteControlState));
    vm.onTapeRemoteMotorTransition(previousMotorOn);
    vm.onTapeRemoteCommandChange(previousRemoteState);
  }

  void Ep128VM::Dave_::interruptRequest()
  {
    vm.z80.triggerInterrupt();
  }

  void Ep128VM::Dave_::clearInterruptRequest()
  {
    vm.z80.clearInterrupt();
  }

  // --------------------------------------------------------------------------

  Ep128VM::Nick_::Nick_(Ep128VM& vm_)
    : Nick(vm_.memory),
      vm(vm_)
  {
  }

  Ep128VM::Nick_::~Nick_()
  {
  }

  void Ep128VM::Nick_::irqStateChange(bool newState)
  {
    // NICK exclusively owns DAVE INT1, including 2DFX-enabled builds.
    vm.dave.setInt1State(int(newState));
  }

  void Ep128VM::Nick_::drawLine(const uint8_t *buf, size_t nBytes)
  {
#ifdef ENABLE_A02_2DFX
    // Compose before advancing HSYNC so the current raw line is stable.
    buf = vm.a02Device.composeLine(buf, &nBytes,
                                    vm.nick.getA02CurrentPalette(),
                                    vm.nick.getA02ExternalColourGate());
#endif
    if (vm.getIsDisplayEnabled())
      vm.display.drawLine(buf, nBytes);
    if (vm.videoCapture)
      vm.videoCapture->horizontalSync(buf, nBytes);
#ifdef ENABLE_A02_2DFX
    vm.a02Device.hsync();
    vm.a02UpdateIRQ();
#endif
  }

  void Ep128VM::Nick_::vsyncStateChange(bool newState,
                                        unsigned int currentSlot_)
  {
#ifdef ENABLE_A02_2DFX
    if (newState)
      vm.a02Device.hardwareVsync();
    vm.a02UpdateIRQ();
#endif
    if (vm.getIsDisplayEnabled())
      vm.display.vsyncStateChange(newState, currentSlot_);
    if (vm.videoCapture)
      vm.videoCapture->vsyncStateChange(newState, currentSlot_);
  }

  // --------------------------------------------------------------------------

  void Ep128VM::stopDemoPlayback()
  {
    if (!seriesInternal && (seriesRecording || seriesPlayback ||
                            demoPartMode || demoPartEnded)) {
      stopDemo();
      return;
    }
    if (isPlayingDemo) {
      isPlayingDemo = false;
      setCallback(&demoPlayCallback, this, false);
      demoTimeCnt = 0U;
      demoBuffer.clear();
      // A part boundary preserves input until the next snapshot or resume.
      if (!demoPartMode)
        for (int i = 0; i < 128; i++)
          dave.setKeyboardState(i, 0);
    }
  }

  void Ep128VM::stopDemoRecording(bool writeFile_)
  {
    if (!seriesInternal && (seriesRecording || seriesPlayback)) {
      stopDemo();
      return;
    }
    demoRecordPendingFile = (Ep128Emu::File *) 0;
    isRecordingDemo = false;
    setCallback(&demoRecordCallback, this, false);
    if (writeFile_ && demoFile != (Ep128Emu::File *) 0) {
      try {
        // put end of demo event
        demoBuffer.writeUIntVLen(demoTimeCnt);
        demoTimeCnt = 0U;
        demoBuffer.writeByte(0x00);
        demoBuffer.writeByte(0x00);
        demoFile->addChunk(Ep128Emu::File::EP128EMU_CHUNKTYPE_DEMO_STREAM,
                           demoBuffer);
      }
      catch (...) {
        demoFile = (Ep128Emu::File *) 0;
        demoTimeCnt = 0U;
        demoBuffer.clear();
        throw;
      }
      demoFile = (Ep128Emu::File *) 0;
      demoTimeCnt = 0U;
      demoBuffer.clear();
    }
  }

  void Ep128VM::updateTimingParameters()
  {
    stopDemoPlayback();         // changing configuration implies stopping
    stopDemoRecording(false);   // any demo playback or recording
#ifndef EP128EMU_LIBRETRO_CORE
    if (cbmIEC) cbmIEC->setSlotFrequency(unsigned(nickFrequency));
#endif
    wd177x.setTimingClockFrequency(uint32_t(nickFrequency));
    floppyStepSound.setClock(uint32_t(daveFrequency));
    tapeQuietRelaySound.setClock(uint32_t(daveFrequency));
    daveCyclesPerNickCycle =
        (int64_t(daveFrequency) << 32) / int64_t(nickFrequency);
    if (haveTape()) {
      tapeSamplesPerNickCycle =
          (int64_t(getTapeSampleRate()) << 32) / int64_t(nickFrequency);
    }
    else {
      tapeSamplesPerNickCycle = 0L;
    }
    cpuCyclesRemaining = -1L;
    daveCyclesRemaining = -1L;
    waitCycleCnt = (waitCycleCnt > 0 ?
                    (waitCycleCnt < 4 ? waitCycleCnt : 4) : 0);
    setMemoryWaitTiming();
    videoMemoryLatency =
        (videoMemoryLatency > 100000 ?
         (videoMemoryLatency < 2000000 ? videoMemoryLatency : 2000000)
         : 100000);
    videoMemoryLatency_M1 =
        (videoMemoryLatency_M1 > 100000 ?
         (videoMemoryLatency_M1 < 2000000 ? videoMemoryLatency_M1 : 2000000)
         : 100000);
    videoMemoryLatency_IO =
        (videoMemoryLatency_IO > 100000 ?
         (videoMemoryLatency_IO < 2000000 ? videoMemoryLatency_IO : 2000000)
         : 100000);
    updateCPUTimingParameters();
    if (videoCapture)
      videoCapture->setClockFrequency(nickFrequency);
  }

  void Ep128VM::updateCPUTimingParameters()
  {
    cpuCyclesPerNickCycle =
        (int64_t(cpuFrequency) << 32) / int64_t(nickFrequency);
    nickCyclesPerCPUCycleD2 =
        (uint64_t(1) << 63) / uint64_t(cpuCyclesPerNickCycle);
    setMemoryWaitTiming();
    videoMemoryWaitMult = uint32_t((cpuCyclesPerNickCycle + 0x00020000L) >> 18);
    videoMemoryWaitCycles =
        uint32_t((int64_t(2) * int64_t(nickCyclesPerCPUCycleD2) + 8192L) >> 14)
        + uint32_t((int64_t(videoMemoryLatency) * int32_t(nickFrequency << 7)
                    + 244140625L) / 488281250L);        // = 10^12 / 2048
    videoMemoryWaitCycles_M1 =
        uint32_t((int64_t(5) * int64_t(nickCyclesPerCPUCycleD2) + 8192L) >> 14)
        + uint32_t((int64_t(videoMemoryLatency_M1) * int32_t(nickFrequency << 7)
                    + 244140625L) / 488281250L);
    videoMemoryWaitCycles_IO =
        uint32_t((int64_t(2) * int64_t(nickCyclesPerCPUCycleD2) + 8192L) >> 14)
        + uint32_t((int64_t(videoMemoryLatency_IO) * int32_t(nickFrequency << 7)
                    + 244140625L) / 488281250L);
  }

  void Ep128VM::changeCPUClock(size_t frequency)
  {
    if (frequency == cpuFrequency) return;
    // The accumulator is expressed in CPU cycles, not absolute time.
    // Preserve its phase in NICK time without resetting any other device.
    const int64_t old = int64_t(cpuFrequency);
    const int64_t next = int64_t(frequency);
    cpuCyclesRemaining = (cpuCyclesRemaining / old) * next +
                         ((cpuCyclesRemaining % old) * next) / old;
    cpuFrequency = frequency;
    waitCycleCnt = (frequency > 5000000 ? 2 : 1);
    updateCPUTimingParameters();
  }

  static size_t issue7Frequency(size_t frequency)
  {
    return std::max<size_t>(5, std::min<size_t>(254,
                             (frequency + 50000) / 100000)) * 100000;
  }

  uint8_t Ep128VM::getIssue7ClockValue() const
  {
    return issue7ClockEnabled ? uint8_t(cpuFrequency / 100000) : 0;
  }

  uint8_t Ep128VM::issue7ClockRead(void *user, uint16_t)
  {
    return static_cast<Ep128VM*>(user)->getIssue7ClockValue();
  }

  void Ep128VM::issue7ClockWrite(void *user, uint16_t, uint8_t value)
  {
    Ep128VM& vm = *static_cast<Ep128VM*>(user);
    if (!vm.issue7ClockEnabled || value < 5) return;
    if (value != 255) {
      vm.changeCPUClock(size_t(value) * 100000);
      return;
    }
    // FFh is ignored on real Issue 7 hardware. The host extension requires
    // separate user opt-in and must never affect deterministic replay.
    if (vm.basicHostCommandsEnabled && !vm.singleStepMode &&
        !vm.isRecordingDemo && !vm.isPlayingDemo && !vm.demoRecordPendingFile &&
        !vm.seriesRecording && !vm.seriesPlayback &&
        !vm.rewindRestoreMode && !vm.rewindRenderMode &&
        !vm.snapshotLoadFlag && vm.cbmQuickLoadState != 1U) {
      if (vm.basicHostFastSpeed || vm.issue7HostFastSpeed)
        vm.cancelBasicHostSpeed();
      else
        vm.issue7HostFastSpeed = true;
    }
  }

  void Ep128VM::configureIssue7ClockPort(bool enabled)
  {
    issue7ClockEnabled = enabled;
    issue7HostFastSpeed = false;
    ioPorts.setReadCallback(0x91, 0x91,
                            enabled ? &issue7ClockRead : nullptr, this, 0x91);
    ioPorts.setDebugReadCallback(0x91, 0x91,
                            enabled ? &issue7ClockRead : nullptr, this, 0x91);
    ioPorts.setWriteCallback(0x91, 0x91,
                            enabled ? &issue7ClockWrite : nullptr, this, 0x91);
  }

  void Ep128VM::setIssue7ClockEnabled(bool enabled)
  {
    if (enabled == issue7ClockEnabled) return;
    if (isRecordingDemo || isPlayingDemo || demoRecordPendingFile ||
        seriesRecording || seriesPlayback || demoPartMode || demoPartEnded)
      throw Ep128Emu::Exception("Finish recording or playing the demo before changing the Issue 7 clock port");
    configureIssue7ClockPort(enabled);
    changeCPUClock(enabled ? issue7Frequency(configuredCPUFrequency)
                            : configuredCPUFrequency);
    ++rewindHostIOEpoch;
  }

  bool Ep128VM::applyIssue7ClockProfile(bool enabled)
  {
    // Command-line snapshots/demos are loaded before the GUI profile.
    // Do not change their machine state or interrupt their playback.
    if (!snapshotLoadFlag && !isPlayingDemo && !seriesPlayback)
      setIssue7ClockEnabled(enabled);
    return issue7ClockEnabled;
  }

  uint8_t Ep128VM::turboExdosRead(void *user, uint16_t)
  {
    return static_cast<Ep128VM*>(user)->wd177x.getTurboClockSelector();
  }

  void Ep128VM::turboExdosWrite(void *user, uint16_t, uint8_t value)
  {
    static_cast<Ep128VM*>(user)->wd177x.setTurboClockSelector(value);
  }

  void Ep128VM::configureTurboExdosPort(bool enabled)
  {
    if (!wd177x.setTurboTimingEnabled(enabled))
      throw Ep128Emu::Exception("Finish the floppy command before changing Turbo EXDOS timing");
    ioPorts.setReadCallback(0x90, 0x90,
                            enabled ? &turboExdosRead : nullptr, this, 0x90);
    ioPorts.setDebugReadCallback(0x90, 0x90,
                            enabled ? &turboExdosRead : nullptr, this, 0x90);
    ioPorts.setWriteCallback(0x90, 0x90,
                            enabled ? &turboExdosWrite : nullptr, this, 0x90);
    syncFdcTimingCallback();
  }

  void Ep128VM::setTurboExdosEnabled(bool enabled)
  {
    if (enabled == getTurboExdosEnabled()) return;
    if (isRecordingDemo || isPlayingDemo || demoRecordPendingFile ||
        seriesRecording || seriesPlayback || demoPartMode || demoPartEnded)
      throw Ep128Emu::Exception("Finish recording or playing the demo before changing Turbo EXDOS timing");
    configureTurboExdosPort(enabled);
    floppyStepSound.clear();
    ++rewindHostIOEpoch;
  }

  bool Ep128VM::applyTurboExdosProfile(bool enabled)
  {
    if (!snapshotLoadFlag && !isPlayingDemo && !seriesPlayback)
      setTurboExdosEnabled(enabled);
    return getTurboExdosEnabled();
  }

  void Ep128VM::setMemoryWaitTiming()
  {
    switch (memoryWaitMode) {
    case 0:                     // wait on every memory access
      memoryWaitCycles_M1 = int64_t(waitCycleCnt + 4) << 32;
      memoryWaitCycles = int64_t(waitCycleCnt + 3) << 32;
      break;
    case 1:                     // wait on M1 reads only
      memoryWaitCycles_M1 = int64_t(waitCycleCnt + 4) << 32;
      memoryWaitCycles = int64_t(3) << 32;
      break;
    default:                    // no wait
      memoryWaitCycles_M1 = int64_t(4) << 32;
      memoryWaitCycles = int64_t(3) << 32;
      break;
    }
  }

  EP128EMU_REGPARM1 void Ep128VM::runDevices()
  {
    if (EP128EMU_UNLIKELY(demoPartEnded)) return;
    do {
      nick.runOneSlot();
      nickCyclesRemainingH--;
      Ep128VMCallback   *p = firstCallback;
      while (p) {
        Ep128VMCallback *nxt = p->nxt;
        p->func(p->userData);
        if (demoPartEnded)
          break;
        p = nxt;
      }
      if (demoPartEnded)
        break; // finish this CPU instruction without further device work
      daveCyclesRemaining += daveCyclesPerNickCycle;
      if (daveCyclesRemaining >= 0L) {
        do {
          daveCyclesRemaining -= (int64_t(1) << 32);
          soundOutputSignal = dave.runOneCycle();
          // Host audio represents the external stereo output, not the
          // internal speaker controlled by NICK port 80h bit 7.
          sendAudioOutput(mixMechanicalSound(soundOutputSignal + externalDACOutput));
        } while (EP128EMU_UNLIKELY(daveCyclesRemaining >= 0L));
      }
      cpuCyclesRemaining += cpuCyclesPerNickCycle;
    } while (cpuCyclesRemaining < -cpuCyclesPerNickCycle);
  }

  uint8_t Ep128VM::davePortReadCallback(void *userData, uint16_t addr)
  {
    Ep128VM& vm = *reinterpret_cast<Ep128VM *>(userData);
    uint8_t value = vm.dave.readPort(addr);
#ifndef EP128EMU_LIBRETRO_CORE
    if ((addr & 0x1FU) == 0x16U && vm.cbmIEC) {
      // Parallel printer disconnected, serial pins have the IEC owner.
      return uint8_t((value & 0xC7U) | 0x08U |
          (vm.cbmIEC->dataHigh() ? 0U : 0x10U) |
          (vm.cbmIEC->clockHigh() ? 0U : 0x20U));
    }
    // B6 bit3 is active-low READY. A full queue deasserts READY and
    // lets EXOS wait while the GUI asks for the host output filename.
    if ((addr & 0x1FU) == 0x16U && vm.printerDeviceConnected &&
        (!vm.printerCaptureEnabled ||
         vm.printerOutputQueue.size() < printerQueueLimit))
      value &= uint8_t(~0x08U);
#endif
    return value;
  }

  void Ep128VM::writePrinterStrobe(uint8_t value)
  {
    // B5 bit4 drives the inverted /STROBE pin; logical 0->1 means
    // the printer sees the active-going strobe. Ignore repeated writes.
    bool active = ((value & 0x10U) != 0U);
    if (active && !printerStrobeActive && printerCaptureEnabled &&
        !rewindRestoreMode && !rewindRenderMode && !isPlayingDemo) {
      if (printerOutputQueue.size() < printerQueueLimit)
        printerOutputQueue.push_back(printerDataLatch);
      else
        printerOverflowCount++;
    }
    printerStrobeActive = active;
  }

  void Ep128VM::davePortWriteCallback(void *userData,
                                      uint16_t addr, uint8_t value)
  {
    Ep128VM& vm = *reinterpret_cast<Ep128VM *>(userData);
    if ((addr & 0x1FU) == 0x16U)
      vm.printerDataLatch = value; // 8-bit Centronics DATA register
    else if ((addr & 0x1FU) == 0x15U) {
#ifndef EP128EMU_LIBRETRO_CORE
      if (vm.cbmIEC)
        vm.printerStrobeActive = bool(value & 0x10U);
      else
#endif
        vm.writePrinterStrobe(value);
    }
    vm.dave.writePort(addr, value);
#ifndef EP128EMU_LIBRETRO_CORE
    if (vm.cbmIEC) {
      switch (addr & 0x1FU) {
      case 0x15: vm.cbmIEC->setReset(bool(value & 0x10U)); vm.wakeCbmIECClock(); break;
      case 0x16: vm.cbmIEC->setAttention(bool(value & 0x80U)); vm.wakeCbmIECClock(); break;
      case 0x17: vm.cbmIEC->setHostLines(!(value & 2U), !(value & 1U)); vm.wakeCbmIECClock(); break;
      }
    }
#endif
  }
#ifndef EP128EMU_LIBRETRO_CORE
  void Ep128VM::cbmIECSlotCallback(void *userData)
  {
    Ep128VM& vm = *static_cast<Ep128VM *>(userData);
    if (vm.cbmIEC) vm.cbmIEC->advanceSlot();
  }

  void Ep128VM::setCbmIECClock(bool enabled)
  {
    if (cbmIECClockRegistered == enabled) return;
    setCallback(&cbmIECSlotCallback, this, enabled);
    cbmIECClockRegistered = enabled;
  }

  void Ep128VM::wakeCbmIECClock()
  {
    if (!cbmIECClockRegistered && cbmIEC && cbmIEC->needsClock())
      setCbmIECClock(true);
  }

  void Ep128VM::clearCbmMouseOwner()
  {
    setCallback(&mouseTimerCallback, this, false);
    mouseTimer = 0U;
    mouseData = 0ULL;
    mouseEmulationEnabled = false;
    mouseDeltaX = mouseDeltaY = 0;
    mouseButtonState = mouseWheelDelta = 0;
    dave.setMouseInput(0xFF);
  }

  void Ep128VM::enableCbmMFT(const uint8_t *rom, size_t size,
                            const char *disk, bool eoiCompatibility,
                            bool diskReadOnly)
  {
    if (isRecordingDemo || isPlayingDemo || demoRecordPendingFile ||
        seriesRecording || seriesPlayback || rewindRestoreMode || rewindRenderMode)
      throw Ep128Emu::Exception("CBM-MFT cannot be enabled during demo or rewind");
    if (cbmIEC)
      throw Ep128Emu::Exception("CBM-MFT already enabled");
    std::unique_ptr<CbmIEC> candidate(new CbmIEC(rom, size, unsigned(nickFrequency)));
    if (disk && *disk) {
      if (diskReadOnly) candidate->mountReadOnly(disk);
      else candidate->mountWritable(disk);
    }
    activateCbmMFT(std::move(candidate),eoiCompatibility);
  }

  void Ep128VM::enableCbmMFTConfigured(const CbmMFTDriveConfig* drives,bool eoiCompatibility,bool printer)
  {
    if (isRecordingDemo || isPlayingDemo || demoRecordPendingFile ||
        seriesRecording || seriesPlayback || rewindRestoreMode || rewindRenderMode)
      throw Ep128Emu::Exception("CBM-MFT cannot be enabled during demo or rewind");
    if (cbmIEC) throw Ep128Emu::Exception("CBM-MFT already enabled");
    std::unique_ptr<CbmIEC> candidate(new CbmIEC(unsigned(nickFrequency)));
    for (unsigned i=0;i<4;++i)
      if (drives[i].rom)
        candidate->attachDrive(i+8,drives[i].rom,drives[i].size,drives[i].disk,drives[i].readOnly);
    if (printer) {
      { std::lock_guard<std::mutex> g(cbmPrinterMutex); cbmPrinterOutputQueue.reserve(printerQueueLimit); }
      candidate->configurePrinter(&cbmPrinterSink,this);
    }
    activateCbmMFT(std::move(candidate),eoiCompatibility);
  }

  void Ep128VM::enableCbmMFTBus(bool eoiCompatibility)
  {
    if (isRecordingDemo || isPlayingDemo || demoRecordPendingFile ||
        seriesRecording || seriesPlayback || rewindRestoreMode || rewindRenderMode)
      throw Ep128Emu::Exception("CBM-MFT cannot be enabled during demo or rewind");
    if (cbmIEC) throw Ep128Emu::Exception("CBM-MFT already enabled");
    activateCbmMFT(std::unique_ptr<CbmIEC>(new CbmIEC(unsigned(nickFrequency))),eoiCompatibility);
  }

  void Ep128VM::enableCbmMFTDrive(unsigned unit,const uint8_t* rom,size_t size,const char* disk,bool readOnly)
  {
    if (!cbmIEC) throw Ep128Emu::Exception("CBM-MFT is disabled");
    const bool registered = cbmIECClockRegistered;
    setCbmIECClock(true);
    try { cbmIEC->attachDrive(unit,rom,size,disk,readOnly); }
    catch (...) {
      if (!registered) setCbmIECClock(false);
      throw;
    }
    ++rewindHostIOEpoch;
  }

  void Ep128VM::disableCbmMFTDrive(unsigned unit)
  {
    if (!cbmIEC || !cbmIEC->driveEnabled(unit)) return;
    cbmIEC->detachDrive(unit);
    ++rewindHostIOEpoch;
  }

  void Ep128VM::activateCbmMFT(std::unique_ptr<CbmIEC> candidate,bool eoiCompatibility)
  {
    candidate->setEOICompatibility(eoiCompatibility);
    // Align physical pins to the existing latches without a ghost printer write.
    candidate->setAttention(bool(printerDataLatch & 0x80U));
    candidate->setHostLines(!(prvB7PortState & 2U), !(prvB7PortState & 1U));
    candidate->setReset(printerStrobeActive);
    setCbmIECClock(candidate->needsClock());
    clearCbmMouseOwner();
    cbmIEC = std::move(candidate);
    ++rewindHostIOEpoch;
  }

  void Ep128VM::disableCbmMFT()
  {
    syncCbmMFTDisk();
    cancelCbmMFTQuickLoad();
    if (!cbmIEC) return;
    setCbmIECClock(false);
    cbmIEC.reset();
    clearCbmMouseOwner();
    ++rewindHostIOEpoch;
  }

  namespace {
    struct CbmReadPhysical {
      const Ep128VM& vm;
      CbmReadPhysical(const Ep128VM& v) : vm(v) {}
      uint8_t operator()(uint32_t p) const { return vm.readMemory(p,false); }
    };
    struct CbmIsRAM {
      const Memory& memory;
      CbmIsRAM(const Memory& m) : memory(m) {}
      bool operator()(uint8_t s) const { return memory.isSegmentRAM(s); }
    };
    struct CbmIsROM {
      const Memory& memory;
      CbmIsROM(const Memory& m) : memory(m) {}
      bool operator()(uint8_t s) const { return memory.isSegmentROM(s); }
    };
  }

  int Ep128VM::getCbmMFTActiveDrive() const
  {
    using namespace Ep128EmuCbmQuickLoad;
    if(!cbmIEC || cbmQuickLoadState==Running || !memory.isSegmentROM(0))
      return -1;
    CbmReadPhysical read(*this); CbmIsRAM ram(memory);
    if(!knownKernel(read)) return -1;
    const uint32_t p=unitOwner(read,ram);
    return p ? int(read(p+0x8CAU)) : -1;
  }
  void Ep128VM::setCbmMFTActiveDrive(unsigned unit)
  {
    using namespace Ep128EmuCbmQuickLoad;
    if(unit<8 || unit>11 || !getCbmMFTDriveEnabled(unit))
      throw Ep128Emu::Exception("Enable the selected CBM drive first");
    if(defaultDeviceCommandKind || cbmQuickLoadState==Running ||
       isPlayingDemo || isRecordingDemo || demoRecordPendingFile ||
       rewindRestoreMode || rewindRenderMode || !memory.isSegmentROM(0))
      throw Ep128Emu::Exception("CBM-MFT: guest busy");
    CbmReadPhysical read(*this); CbmIsRAM ram(memory);
    const uint32_t p=knownKernel(read) ? unitOwner(read,ram) : 0U;
    if(!p) throw Ep128Emu::Exception("CBM-MFT: original registered driver required");
    if(read(p+0x8CAU)==unit) return;
    uint8_t pages[4];
    for(unsigned i=0;i<4;++i) pages[i]=memory.getPage(uint8_t(i));
    if(cbmIEC->resetAsserted() || !cbmIEC->attentionHigh() ||
       !cbmIEC->clockHigh() || !cbmIEC->dataHigh() ||
       !unitSelectionQuiescent(read,p,pages,getZ80Registers().SP.W))
      throw Ep128Emu::Exception("CBM-MFT: close files and return to BASIC prompt before selecting a drive");
    writeMemory(p+0x8CAU,uint8_t(unit),false);
    ++rewindHostIOEpoch;
  }
  int Ep128VM::getCbmMFTDefaultDrive() const
  {
    using namespace Ep128EmuCbmQuickLoad;
    if(!cbmIEC || cbmQuickLoadState==Running || !memory.isSegmentROM(0))
      return -1;
    CbmReadPhysical read(*this); CbmIsRAM ram(memory);
    if(!knownKernel(read)) return -1;
    const uint32_t p=unitOwner(read,ram);
    if(!p) return -1;
    // Exact FF system segment descriptor in verified EXOS 2.1 / 2.4 UK.
    if(read(0x3FFF19U)!=3 || read(0x3FFF1AU)!='C' ||
       read(0x3FFF1BU)!='B' || read(0x3FFF1CU)!='M') return 0;
    const unsigned explicitUnit=read(0x3FFF18U);
    const unsigned unit=explicitUnit ? explicitUnit : read(p+0x8CAU);
    return unit>=8 && unit<=11 ? int(unit) : 0;
  }
  bool Ep128VM::getCbmNativeSelectAvailable() const
  {
    return cbmIEC && Ep128EmuCbmQuickLoad::nativeKeepROM(
        CbmReadPhysical(*this),
        CbmIsROM(memory));
  }

  uint8_t Ep128VM::cbmNativeSelectKey() const
  {
    switch (cbmNativeSelectIndex) {
    case 0: return 0x35; // :
    case 1: return 0x32; // K
    case 2: return cbmNativeSelectUnit==8 ? 0x28 :
                   cbmNativeSelectUnit==9 ? 0x2A : 0x19;
    case 3: return cbmNativeSelectUnit==10 ? 0x2C :
                   cbmNativeSelectUnit==11 ? 0x19 : 0x3E;
    default: return 0x3E; // Enter
    }
  }
#endif
  // Native EPFileIO extension commands. Values below are guest keyboard codes;
  // the high bit selects left Shift, so Shift+0 enters the underscore.
  uint8_t Ep128VM::defaultDeviceCommandKey() const
  {
    static const uint8_t fileKeys[] = {
      0x35,0x0B,0x15,0x0C,0xAC,0x0B,0x15,0x04,0xAC,
      0x0C,0x48,0x34,0x15,0x3E
    };
    static const uint8_t diskKeys[] = {
      0x35,0x0B,0x15,0x0C,0xAC,0x0B,0x15,0x04,0xAC,
      0x0B,0x48,0x0D,0x32,0x3E
    };
    return (defaultDeviceCommandKind == 2U ? fileKeys : diskKeys)
        [defaultDeviceCommandIndex];
  }

  void Ep128VM::setDefaultDeviceCommandKey(bool down)
  {
    const uint8_t key = defaultDeviceCommandKey();
    if (down && (key & 0x80U))
      dave.setKeyboardState(0x07,1);
    dave.setKeyboardState(key & 0x7FU,int(down));
    if (!down && (key & 0x80U))
      dave.setKeyboardState(0x07,0);
    defaultDeviceCommandDown = down;
  }

  bool Ep128VM::defaultDeviceCommandEditorReady() const
  {
    // Additional read-only guard for recognized kernels. The explicit empty
    // BASIC prompt remains a user contract; this does not detect line content.
    if (!defaultDeviceCommandCheckEditor)
      return true;
#ifndef EP128EMU_LIBRETRO_CORE
    const CbmReadPhysical read(*this);
    const uint16_t sp = getZ80Registers().SP.W;
    const uint8_t depth = read(0x3FFF79U);
    return memory.isSegmentRAM(0xFFU) &&
           Ep128EmuCbmQuickLoad::word(read,0x3FFFF8U) == 0x0104U &&
           memory.getPage(2) == 0xFFU &&
           sp >= 0xB000U && sp <= 0xB1FDU &&
           depth >= 0x81U && depth <= 0x83U &&
           Ep128EmuCbmQuickLoad::word(read,0x3FF1FDU) == 0xC948U;
#endif
  }

  void Ep128VM::requestDefaultDeviceCommand(bool isFILE)
  {
    if (!fileIOEnabled)
      throw Ep128Emu::Exception("Enable Enterprise FILE I/O first");
#ifndef EP128EMU_LIBRETRO_CORE
    if (defaultDeviceCommandKind || cbmNativeSelectUnit ||
        cbmQuickLoadState == Ep128EmuCbmQuickLoad::Running ||
        isPlayingDemo || isRecordingDemo || getIsDemoRecordingPending() ||
        rewindRestoreMode || rewindRenderMode || z80.hasOpenFiles() ||
        spectrumEmulatorEnabled)
      throw Ep128Emu::Exception("Native default-device command: guest busy");
    // There is no host-side write to EXOS RAM, and no dependence on the
    // EPFileIO ROM's slot. A known kernel permits an additional BASIC-context
    // check; other firmware executes the same ordinary keyboard command.
    const CbmReadPhysical read(*this);
    const bool checkEditor = memory.isSegmentROM(0) &&
                             Ep128EmuCbmQuickLoad::knownKernel(read);
#else
    const bool checkEditor = false;
#endif

#ifndef EP128EMU_LIBRETRO_CORE
    if (checkEditor &&
        (!memory.isSegmentRAM(0xFFU) ||
         Ep128EmuCbmQuickLoad::word(read,0x3FFFF8U) != 0x0104U))
      throw Ep128Emu::Exception("Return to an empty BASIC prompt first");
#endif
    defaultDeviceCommandKind = uint8_t(isFILE ? 2 : 1);
    defaultDeviceCommandIndex = 0U;
    defaultDeviceCommandDown = false;
    defaultDeviceCommandStarted = false;
    defaultDeviceCommandCheckEditor = checkEditor;
    defaultDeviceCommandElapsed = 0U;
    defaultDeviceCommandWait = 0U;
    ++rewindHostIOEpoch;
  }

  void Ep128VM::cancelDefaultDeviceCommand()
  {
    if (!defaultDeviceCommandKind)
      return;
    if (defaultDeviceCommandDown)
      setDefaultDeviceCommandKey(false);
    defaultDeviceCommandKind = 0U;
    defaultDeviceCommandIndex = 0U;
    defaultDeviceCommandStarted = false;
    defaultDeviceCommandCheckEditor = false;
    defaultDeviceCommandElapsed = 0U;
    defaultDeviceCommandWait = 0U;
  }

  void Ep128VM::advanceDefaultDeviceCommand(size_t microseconds)
  {
    if (!fileIOEnabled || isPlayingDemo || isRecordingDemo ||
        getIsDemoRecordingPending() || rewindRestoreMode || rewindRenderMode ||
        z80.hasOpenFiles() || spectrumEmulatorEnabled) {
      cancelDefaultDeviceCommand();
      return;
    }
    const uint64_t delta = std::min<uint64_t>(uint64_t(microseconds),80000U);
    if (!defaultDeviceCommandStarted) {
      // A configurable shortcut can be requested while Shift is held.
      // Permit normal releases, then require a quiet interval before typing.
      if (!dave.isKeyboardIdle()) {
        if (defaultDeviceCommandElapsed)
          defaultDeviceCommandWait = 0U;
        defaultDeviceCommandElapsed = 0U;
        defaultDeviceCommandWait += delta;
        // Guest time runs much faster at No Limit. Allow the user to
        // release the physical chord normally even at very high speed.
        if (defaultDeviceCommandWait >= 60000000U)
          cancelDefaultDeviceCommand();
        return;
      }
      if (!defaultDeviceCommandElapsed)
        defaultDeviceCommandWait = 0U;
      defaultDeviceCommandWait += delta;
      if (defaultDeviceCommandWait >= 2000000U) {
        cancelDefaultDeviceCommand();
        return;
      }
      defaultDeviceCommandElapsed =
          std::min<uint64_t>(80000U,defaultDeviceCommandElapsed + delta);
      if (defaultDeviceCommandElapsed < 80000U ||
          !defaultDeviceCommandEditorReady())
        return;
      defaultDeviceCommandStarted = true;
      defaultDeviceCommandElapsed = 0U;
      setDefaultDeviceCommandKey(true);
      return;
    }
    defaultDeviceCommandElapsed += delta;
    // Leave the native command time to dispatch after Enter. This is only
    // completion of the keyboard sequence, not a claim that EXOS succeeded.
    if (defaultDeviceCommandIndex >= 14U) {
      if (defaultDeviceCommandElapsed >= 160000U)
        cancelDefaultDeviceCommand();
      return;
    }
    if (defaultDeviceCommandElapsed < 80000U)
      return;
    defaultDeviceCommandElapsed = 0U;
    if (defaultDeviceCommandDown) {
      setDefaultDeviceCommandKey(false);
      ++defaultDeviceCommandIndex;
    }
    else {
      if (!dave.isKeyboardIdle()) {
        cancelDefaultDeviceCommand();
        return;
      }
      setDefaultDeviceCommandKey(true);
    }
  }
#ifndef EP128EMU_LIBRETRO_CORE
  void Ep128VM::startCbmNativeSelect(unsigned unit)
  {
    if(unit<8 || unit>11 || !getCbmMFTDriveEnabled(unit) ||
       !getCbmNativeSelectAvailable())
      throw Ep128Emu::Exception("Compatible CBMKEEP ROM and enabled drive required");
    if(defaultDeviceCommandKind || cbmNativeSelectUnit ||
       cbmQuickLoadState==Ep128EmuCbmQuickLoad::Running ||
       isPlayingDemo || isRecordingDemo || demoRecordPendingFile ||
       rewindRestoreMode || rewindRenderMode || z80.hasOpenFiles() ||
       !dave.isKeyboardIdle())
      throw Ep128Emu::Exception("CBMKEEP: guest or keyboard busy");
    cbmNativeSelectIndex=0;
    cbmNativeSelectDown=false;
    cbmNativeSelectElapsed=0;
    cbmNativeSelectUnit=uint8_t(unit);
  }

  void Ep128VM::cancelHostKeyboardSequence()
  {
    cancelDefaultDeviceCommand();
    if(!cbmNativeSelectUnit) return;
    if(cbmNativeSelectDown)
      dave.setKeyboardState(cbmNativeSelectKey(),0);
    cbmNativeSelectUnit=0;
    cbmNativeSelectDown=false;
    cbmNativeSelectIndex=0;
    cbmNativeSelectElapsed=0;
  }

  void Ep128VM::advanceCbmNativeSelect(size_t microseconds)
  {
    if(!getCbmMFTDriveEnabled(cbmNativeSelectUnit) ||
       cbmQuickLoadState==Ep128EmuCbmQuickLoad::Running ||
       isPlayingDemo || isRecordingDemo || demoRecordPendingFile ||
       rewindRestoreMode || rewindRenderMode) {
      cancelHostKeyboardSequence();
      return;
    }
    // Same 80ms guest-time key cadence as the proven four-frame worker
    // test, independent of host speed, rendering or GUI timer precision.
    cbmNativeSelectElapsed+=std::min<uint64_t>(uint64_t(microseconds),80000U);
    if(cbmNativeSelectElapsed<80000U) return;
    cbmNativeSelectElapsed=0;
    const unsigned key=cbmNativeSelectKey();
    if(!cbmNativeSelectDown) {
      if(!dave.isKeyboardIdle()) {cancelHostKeyboardSequence();return;}
      dave.setKeyboardState(key,1);
      cbmNativeSelectDown=true;
    } else {
      dave.setKeyboardState(key,0);
      cbmNativeSelectDown=false;
      if(++cbmNativeSelectIndex >= (cbmNativeSelectUnit<10 ? 4 : 5))
        cancelHostKeyboardSequence(); // sent, not a host success claim
    }
  }

  bool Ep128VM::trySetCbmMFTDefaultDrive(unsigned unit, std::string* refusal)
  {
    using namespace Ep128EmuCbmQuickLoad;
    if(refusal) refusal->clear();
    if(unit<8 || unit>11 || !getCbmMFTDriveEnabled(unit))
      throw Ep128Emu::Exception("Enable the selected CBM drive first");
    if(defaultDeviceCommandKind || cbmQuickLoadState==Running ||
       isPlayingDemo || isRecordingDemo || demoRecordPendingFile ||
       rewindRestoreMode || rewindRenderMode ||
       !memory.isSegmentROM(0) || z80.hasOpenFiles())
      throw Ep128Emu::Exception("CBM-MFT: guest busy");
    CbmReadPhysical read(*this); CbmIsRAM ram(memory);
    // A native interface declaration never authorizes direct RAM writes.
    // Even an incompatible declared ABI must not fall through to legacy.
    if(findKeepInterface(read,
        CbmIsROM(memory))!=-1)
      throw Ep128Emu::Exception("CBMKEEP: use compatible native Select");
    const uint32_t p=knownKernel(read) ? unitOwner(read,ram) : 0U;
    if(!p) throw Ep128Emu::Exception("CBM-MFT: original registered driver required");
    uint32_t keep=0;
    if(memory.isSegmentROM(5)&&knownKeepROM(read)) {
      keep=keepStateOwner(read);
      if(!keep || read(p+0x8C7U)!=200 ||
         read(p+0x8CAU)<8 || read(p+0x8CAU)>11)
        throw Ep128Emu::Exception("CBMKEEP: unsupported allocation or driver variable base");
    }
    const bool same=read(p+0x8CAU)==unit && read(0x3FFF18U)==unit &&
      read(0x3FFF19U)==3 && read(0x3FFF1AU)=='C' && read(0x3FFF1BU)=='B' &&
      read(0x3FFF1CU)=='M' && read(0x3FFFC8U)==1 && (!keep || read(keep)==unit);
    if(same) return true;
    uint8_t pages[4];
    for(unsigned i=0;i<4;++i) pages[i]=memory.getPage(uint8_t(i));
    const uint16_t sp=getZ80Registers().SP.W;
    const char* why=cbmIEC->resetAsserted() ? "IEC_RESET" :
      !cbmIEC->attentionHigh() ? "IEC_ATN_LOW" :
      !cbmIEC->clockHigh() ? "IEC_CLOCK_LOW" :
      !cbmIEC->dataHigh() ? "IEC_DATA_LOW" :
      unitSelectionRefusal(read,p,pages,sp);
    if(why) {
      if(refusal) {
        char detail[240];
        unsigned channels=0;
        for(unsigned i=0;i<13;++i) if(read(p+0x8A2U+i)) channels|=1U<<i;
        std::snprintf(detail,sizeof(detail),
          "%s; PC=%04X SP=%04X pages=%02X/%02X/%02X/%02X\n"
          "depth=%02X marker=%04X owner=%02X channels=%04X\n"
          "IEC R/A/C/D=%u/%u/%u/%u",
          why,unsigned(getProgramCounter()),unsigned(sp),
          unsigned(pages[0]),unsigned(pages[1]),unsigned(pages[2]),unsigned(pages[3]),
          unsigned(read(0x3FFF79U)),unsigned(word(read,0x3FF1FDU)),unsigned(p>>14),channels,
          unsigned(cbmIEC->resetAsserted()),unsigned(cbmIEC->attentionHigh()),
          unsigned(cbmIEC->clockHigh()),unsigned(cbmIEC->dataHigh()));
        *refusal=detail;
      }
      return false;
    }
    // One locked host action, equivalent persistent fields to native DIO
    // CBMn and SET BV+3,n, plus exact CBMKEEP state when registered.
    // Do not intercept guest commands or change state on background polling.
    writeMemory(p+0x8CAU,uint8_t(unit),false);
    writeMemory(0x3FFF18U,uint8_t(unit),false);
    writeMemory(0x3FFF19U,3,false);
    writeMemory(0x3FFF1AU,'C',false);
    writeMemory(0x3FFF1BU,'B',false);
    writeMemory(0x3FFF1CU,'M',false);
    writeMemory(0x3FFFC8U,1,false);
    if(keep) writeMemory(keep,uint8_t(unit),false);
    ++rewindHostIOEpoch;
    return true;
  }
#endif
  void Ep128VM::setBasicHostCommandsEnabled(bool enabled)
  {
    basicHostCommandsEnabled = enabled;
    cancelBasicHostSpeed();
    basicHostROMRevision = uint64_t(-1);
    memory.setBasicCommandObserver(enabled ? &Ep128VM::basicHostOpcode : nullptr,
                                   enabled ? this : nullptr);
  }

  void Ep128VM::basicHostOpcode(void *user, uint16_t addr)
  {
    static_cast<Ep128VM *>(user)->observeBasicHostOpcode(addr);
  }

  void Ep128VM::observeBasicHostOpcode(uint16_t addr)
  {
    if (addr == 0xC2ECU && !basicHostFastSpeed) return;
    if (!basicHostCommandsEnabled || singleStepMode || isRecordingDemo ||
        isPlayingDemo || demoRecordPendingFile || seriesRecording ||
        seriesPlayback || rewindRestoreMode || rewindRenderMode ||
        snapshotLoadFlag || cbmQuickLoadState == 1U)
      return;
    const auto& r = z80.getReg();
    // Operand fetches share the opcode hook; only real instruction starts
    // count. Validate the ROM's physical identity, not its segment number.
    if (uint16_t(r.PC.W.l) != addr) return;
    const uint8_t seg = memory.getPage(uint8_t(addr >> 14));
    if (!memory.isSegmentROM(seg)) return;
    const uint64_t revision = memory.getROMRevision();
    if (revision != basicHostROMRevision || seg != basicHostROMSegment) {
      basicHostROMRevision = revision;
      basicHostROMSegment = seg;
      basicHostROMProfile = 0;
      const uint32_t base = uint32_t(seg) << 14;
      std::vector<uint8_t> bytes(16384);
      for (size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = memory.readRaw(base + uint32_t(i));
      const std::string hash = Ep128EmuC15SHA256::hex(bytes);
      if (hash == "142084e0ce310cf3cd1b02edf41072c8bfeb2de2846c099f64956b3f26e2b141")
        basicHostROMProfile = 20;
      else if (hash == "c46ffd233b473092c99af3ca8aa321c3bf0605208157738ae46af661eeda7ccf")
        basicHostROMProfile = 21;
    }
    if (!basicHostROMProfile) return;
    const bool newer = basicHostROMProfile == 21;
    // Both ROMs re-enter their top-level command loop here, resetting
    // the interpreter stack after END, STOP or a fatal error.
    if (addr == 0xC2ECU) {
      basicHostFastSpeed = false;
      return;
    }
    if (addr != (newer ? 0xEFEFU : 0xEFE2U) ||
        r.HL.W != (newer ? 0xCA9CU : 0xCAC5U) ||
        (r.BC.B.l != 0x3DU && r.BC.B.l != 0x51U))
      return;
    const auto word = [this](uint16_t a) {
      return uint16_t(unsigned(memory.readNoDebug(a)) |
                      (unsigned(memory.readNoDebug(uint16_t(a + 1U))) << 8));
    };
    // Only the stored-program execution caller, never the input/tokenizer.
    if (word(r.SP.W) != (newer ? 0xCDC8U : 0xCD99U)) return;
    const uint16_t ptr = word(0x0214U);
    char text[65];
    unsigned n = 0;
    bool terminated = false;
    for (unsigned i = 0; i < 64U; ++i) {
      const uint16_t a = uint16_t(ptr + i);
      if (!memory.isSegmentRAM(memory.getPage(uint8_t(a >> 14)))) return;
      uint8_t c = memory.readNoDebug(a);
      if (c == 0) { terminated = true; break; }
      if (!n && c == ' ') continue;
      if (c >= 'a' && c <= 'z') c = uint8_t(c - ('a' - 'A'));
      text[n++] = char(c);
    }
    if (!terminated) return;
    while (n && text[n - 1] == ' ') --n;
    text[n] = '\0';
    if (std::strcmp(text, "EP128EMU MAXSPEED-ON") == 0)
      basicHostFastSpeed = true;
    else if (std::strcmp(text, "EP128EMU MAXSPEED-OFF") == 0)
      cancelBasicHostSpeed();
  }
#ifndef EP128EMU_LIBRETRO_CORE
  void Ep128VM::cbmQuickLoadOpcode(void *user, uint16_t addr)
  {
    static_cast<Ep128VM *>(user)->observeCbmQuickLoadOpcode(addr);
  }

  void Ep128VM::observeCbmQuickLoadOpcode(uint16_t addr)
  {
    if (cbmLoadObserveStage >= ObserveComplete) return;
    const auto& r = z80.getReg();
    // Operand fetches also use readOpcode; only an instruction boundary
    // with the exact logical/physical return identity can acknowledge EXOS.
    if (uint16_t(r.PC.W.l) != addr) return;
    if (cbmLoadObserveFunction && addr == cbmLoadObservePC &&
        r.SP.W == cbmLoadObserveSP &&
        memory.getPage(uint8_t(addr >> 14)) == cbmLoadObserveSegment) {
      const uint8_t status = r.AF.B.h;
      const bool valid = cbmLoadObserveStage == ObserveEnd ?
                         status == 0xECU : status == 0U;
      cbmLoadObserveFunction = 0U;
      if (!valid) cbmLoadObserveStage = ObserveFailed;
      else cbmLoadObserveStage = CbmLoadObserveStage(cbmLoadObserveStage + 1U);
      return;
    }
    // RST 30 is normally dispatched through the guest page-0 RAM stub,
    // not necessarily through the physical kernel ROM segment.
    if (addr != 0x0030U) return;
    const uint16_t sp = r.SP.W;
    const uint16_t ret = uint16_t(unsigned(memory.readNoDebug(sp)) |
        (unsigned(memory.readNoDebug(uint16_t(sp + 1U))) << 8));
    if (memory.readNoDebug(uint16_t(ret - 1U)) != 0xF7U) return;
    const uint8_t fn = memory.readNoDebug(ret);
    const uint8_t ch = r.AF.B.h;
    if (fn == 1U) {
      const char *name = cbmQuickLoadUsingTape ? "TAPE:CBM.EXT" : "FILE:CBM.EXT";
      const uint16_t de = r.DE.W;
      if (memory.readNoDebug(de) != 12U) return;
      for (unsigned i = 0; i < 12U; ++i) {
        uint8_t b = memory.readNoDebug(uint16_t(de + i + 1U));
        if (b >= 'a' && b <= 'z') b = uint8_t(b - 'a' + 'A');
        if (b != uint8_t(name[i])) return;
      }
      if (cbmLoadObserveStage != ObserveOpen || cbmLoadObserveFunction) {
        cbmLoadObserveStage = ObserveFailed; return;
      }
      cbmLoadObserveChannel = ch;
    }
    else {
      if (cbmLoadObserveStage == ObserveOpen || ch != cbmLoadObserveChannel ||
          (fn != 29U && fn != 3U)) return;
      if (cbmLoadObserveFunction ||
          (fn == 29U && cbmLoadObserveStage != ObserveModule && cbmLoadObserveStage != ObserveEnd) ||
          (fn == 3U && cbmLoadObserveStage != ObserveClose)) {
        cbmLoadObserveStage = ObserveFailed; return;
      }
    }
    cbmLoadObserveFunction = fn;
    cbmLoadObservePC = uint16_t(ret + 1U);
    cbmLoadObserveSP = uint16_t(sp + 2U);
    cbmLoadObserveSegment = memory.getPage(uint8_t(cbmLoadObservePC >> 14));
  }

  uint32_t Ep128VM::startCbmMFTQuickLoad(const char *path)
  {
    using namespace Ep128EmuCbmQuickLoad;
    if (!cbmIEC)
      throw Ep128Emu::Exception("Enable CBM-MFT first");
    if (defaultDeviceCommandKind || cbmNativeSelectUnit ||
        cbmQuickLoadState == Running || z80.hasOpenFiles() ||
        isPlayingDemo || isRecordingDemo || demoRecordPendingFile ||
        rewindRestoreMode || rewindRenderMode)
      throw Ep128Emu::Exception("CBM-MFT quick load: guest or FILE channels busy");
    CbmReadPhysical read(*this);
    CbmIsRAM ram(memory);
    if (!memory.isSegmentROM(0) || !ram(0xFFU))
      throw Ep128Emu::Exception("CBM-MFT quick load: EXOS system memory unavailable");
    const uint16_t vector = word(read,rstVector);
    // Coarse legacy reset-vector safety, NOT proof of an empty editor.
    // The explicit one-click action still requires an empty BASIC prompt.
    if (vector != 0x0104U)
      throw Ep128Emu::Exception("CBM-MFT quick load: enter an empty BASIC prompt first");
    if (stockDriverCodePresent(read,ram))
      throw Ep128Emu::Exception("CBM-MFT driver code already present; use existing driver");
    std::unique_ptr<std::FILE, int(*)(std::FILE*)> f(
        Ep128Emu::fileOpen(path,"rb"), &std::fclose);
    if (!f)
      throw Ep128Emu::Exception("Bundled CBM.EXT is unavailable");
    std::vector<uint8_t> bytes(driverSize+1U);
    const size_t n = std::fread(bytes.data(),1,bytes.size(),f.get());
    if (n != driverSize || std::ferror(f.get()))
      throw Ep128Emu::Exception("Bundled CBM.EXT size is invalid");
    bytes.resize(n);
    if (Ep128EmuC15SHA256::hex(bytes) != driverSHA256 ||
        std::fseek(f.get(),0,SEEK_SET) != 0)
      throw Ep128Emu::Exception("Bundled CBM.EXT integrity check failed");
    // FILE: is fast, but its guest ROM is optional. Do not silently
    // change the machine configuration or the user's SD card.
    const bool useTape = !fileIOEnabled || !memory.isSegmentROM(0x10) ||
                         !knownFileIO(read);
    if (useTape) {
      if (haveTape() || getTapeButtonState() != 0 ||
          getIsTapeMotorOn() || getIsTapeMotorForcedOn())
        throw Ep128Emu::Exception("CBM-MFT: eject/stop tape first, or enable EPFileIO with its ROM at segment 10h");
      const std::string tapePath = std::string(path) + ".tap";
      std::unique_ptr<std::FILE, int(*)(std::FILE*)> tf(
          Ep128Emu::fileOpen(tapePath.c_str(),"rb"), &std::fclose);
      if (!tf) throw Ep128Emu::Exception("Bundled CBM-MFT tape is unavailable");
      std::vector<uint8_t> tb(tapeSize+1U);
      const size_t tn=std::fread(tb.data(),1,tb.size(),tf.get());
      if(tn!=tapeSize || std::ferror(tf.get()))
        throw Ep128Emu::Exception("Bundled CBM-MFT tape size is invalid");
      tb.resize(tn);
      if(Ep128EmuC15SHA256::hex(tb)!=tapeSHA256)
        throw Ep128Emu::Exception("Bundled CBM-MFT tape integrity check failed");
      tf.reset();
      try {
        setTapeFileName(tapePath);
        tapePlay();
      }
      catch (...) {
        tapeStop();
        setTapeFileName("");
        throw;
      }
    }
    else
      cbmQuickLoadFile = std::move(f);
    cbmQuickLoadUsingTape = useTape;
    cbmQuickLoadTapeVerifiedUS = 0U;
    cbmQuickLoadFileState = useTape ? NoFile : Armed;
    cbmQuickLoadChannel = -1;
    cbmQuickLoadResetVector = vector;
    cbmQuickLoadKeyIndex = 0;
    cbmQuickLoadKeyDown = false;
    cbmQuickLoadElapsed = 0;
    if (++cbmQuickLoadGeneration == 0U) ++cbmQuickLoadGeneration;
    cbmQuickLoadState = Running;
    cbmLoadObserveStage = ObserveOpen;
    cbmLoadObserveFunction = 0U;
    memory.setOpcodeObserver(&Ep128VM::cbmQuickLoadOpcode, this);
    ++rewindHostIOEpoch;
    return cbmQuickLoadGeneration;
  }

  void Ep128VM::finishCbmQuickLoad(uint8_t state)
  {
    using namespace Ep128EmuCbmQuickLoad;
    if (cbmQuickLoadKeyDown && cbmQuickLoadKeyIndex < commandSize) {
      const Key k = (cbmQuickLoadUsingTape ? tapeCommand : command)[cbmQuickLoadKeyIndex];
      dave.setKeyboardState(k.code,0);
      if (k.shift) dave.setKeyboardState(7,0);
    }
    cbmQuickLoadKeyDown = false;
    memory.setOpcodeObserver(nullptr, nullptr);
    cbmLoadObserveFunction = 0U;
    cbmQuickLoadFile.reset();
    // An opened FILE channel remains guest-owned until normal EXOS close
    // or reset. Do not remove it behind the guest's back.
    cbmQuickLoadFileState = NoFile;
    cbmQuickLoadChannel = -1;
    cbmQuickLoadState = state;
    // Mark ownership released before the normal tape APIs, so their
    // external-action cancellation guard cannot recurse.
    if (cbmQuickLoadUsingTape) {
      cbmQuickLoadUsingTape = false;
      tapeStop();
      setTapeFileName("");
    }
    cbmQuickLoadTapeVerifiedUS = 0U;
    ++rewindHostIOEpoch;
  }

  void Ep128VM::cancelCbmMFTQuickLoad()
  {
    cancelHostKeyboardSequence();
    using namespace Ep128EmuCbmQuickLoad;
    if (cbmQuickLoadState == Running)
      finishCbmQuickLoad(Cancelled);
  }

  void Ep128VM::advanceCbmQuickLoad(size_t microseconds)
  {
    using namespace Ep128EmuCbmQuickLoad;
    try {
      if (!cbmIEC || (!cbmQuickLoadUsingTape && !fileIOEnabled) ||
          (cbmQuickLoadUsingTape && (!haveTape() || getTapeButtonState()!=1 ||
                                    getIsTapeMotorForcedOn())) ||
          isPlayingDemo || isRecordingDemo) {
        finishCbmQuickLoad(Cancelled);
        return;
      }
      cbmQuickLoadElapsed += std::min<uint64_t>(uint64_t(microseconds),timeoutUS);
      if (cbmQuickLoadKeyIndex < commandSize) {
        if (cbmQuickLoadElapsed < keyUS) return;
        cbmQuickLoadElapsed = 0;
        const Key k = (cbmQuickLoadUsingTape ? tapeCommand : command)[cbmQuickLoadKeyIndex];
        if (!cbmQuickLoadKeyDown) {
          if (k.shift) dave.setKeyboardState(7,1);
          dave.setKeyboardState(k.code,1);
          cbmQuickLoadKeyDown = true;
        }
        else {
          dave.setKeyboardState(k.code,0);
          if (k.shift) dave.setKeyboardState(7,0);
          cbmQuickLoadKeyDown = false;
          ++cbmQuickLoadKeyIndex;
        }
        return;
      }
      if (cbmQuickLoadFileState == FileError || cbmLoadObserveStage == ObserveFailed ||
          cbmQuickLoadElapsed >= (cbmQuickLoadUsingTape ? tapeTimeoutUS : timeoutUS)) {
        finishCbmQuickLoad(Failed);
        return;
      }
      if (cbmQuickLoadElapsed < settleUS || z80.hasOpenFiles() ||
          cbmLoadObserveStage != ObserveComplete) return;
      if (cbmQuickLoadUsingTape) {
        if (getIsTapeMotorOn() || getTapePosition() <= 0.0) {
          cbmQuickLoadTapeVerifiedUS=0U; return;
        }
      }
      else if(cbmQuickLoadFileState != Closed) return;
      // Require native EXOS close and a quiescent owned tape for the
      // settle interval; inspect the exact stock code only once, below.
      if(cbmQuickLoadUsingTape) {
        cbmQuickLoadTapeVerifiedUS+=std::min<uint64_t>(microseconds,settleUS);
        if(cbmQuickLoadTapeVerifiedUS<settleUS)return;
      }
      CbmReadPhysical read(*this);
      CbmIsRAM ram(memory);
      if (!memory.isSegmentROM(0) || !ram(0xFFU) ||
          word(read,rstVector) != cbmQuickLoadResetVector ||
          !stockDriverCodePresent(read,ram)) {
        finishCbmQuickLoad(Failed);
        return;
      }
      // Native module success, NOMOD and close, owned transport and exact
      // stock code. No EXOS kernel SHA or private registration-chain walk.
      finishCbmQuickLoad(Complete);
    }
    catch (...) {
      finishCbmQuickLoad(Failed);
    }
  }

  void Ep128VM::mountCbmMFTDisk(const char *disk, unsigned unit)
  {
    if (!cbmIEC) throw Ep128Emu::Exception("CBM-MFT is disabled");
    cbmIEC->mountReadOnly(disk,unit);
    ++rewindHostIOEpoch;
  }

  void Ep128VM::mountCbmMFTDiskWritable(const char *disk, unsigned unit)
  {
    if (!cbmIEC) throw Ep128Emu::Exception("CBM-MFT is disabled");
    cbmIEC->mountWritable(disk,unit);
    ++rewindHostIOEpoch;
  }

  void Ep128VM::syncCbmMFTDisk()
  {
    if (cbmIEC && !cbmIEC->syncDisk())
      throw Ep128Emu::Exception("CBM-MFT: D64 write/sync failed; restore access and retry");
  }

  void Ep128VM::ejectCbmMFTDisk(unsigned unit)
  {
    if (!cbmIEC) return;
    cbmIEC->eject(unit);
    ++rewindHostIOEpoch;
  }

  void Ep128VM::setCbmMFTEOICompatibility(bool enabled)
  {
    if (!cbmIEC) throw Ep128Emu::Exception("CBM-MFT is disabled");
    cbmIEC->setEOICompatibility(enabled);
    wakeCbmIECClock();
    ++rewindHostIOEpoch;
  }

  bool Ep128VM::cbmPrinterSink(void* owner,uint16_t value)
  {
    Ep128VM& vm=*static_cast<Ep128VM*>(owner);
    std::lock_guard<std::mutex> g(vm.cbmPrinterMutex);
    if (vm.cbmPrinterOutputQueue.size()>=printerQueueLimit) {
      ++vm.cbmPrinterOverflowCount;
      return false; // no IEC acknowledgement when the raw sink is full
    }
    const bool wasEmpty=vm.cbmPrinterOutputQueue.empty();
    vm.cbmPrinterOutputQueue.push_back(value);
    if (wasEmpty) vm.cbmPrinterDrainPending.store(true,std::memory_order_release);
    return true;
  }

  void Ep128VM::setCbmMFTPrinterEnabled(bool enabled)
  {
    if (!cbmIEC) throw Ep128Emu::Exception("CBM-MFT is disabled");
    if (cbmIEC->printerEnabled()==enabled) return;
    if (enabled) { std::lock_guard<std::mutex> g(cbmPrinterMutex); cbmPrinterOutputQueue.reserve(printerQueueLimit); }
    cbmIEC->configurePrinter(enabled ? &cbmPrinterSink : 0,this);
    wakeCbmIECClock();
    ++rewindHostIOEpoch;
  }

  void Ep128VM::copyCbmMFTPrinterOutput(std::string& data) const
  {
    std::lock_guard<std::mutex> g(cbmPrinterMutex);
    data.clear(); data.reserve(cbmPrinterOutputQueue.size());
    for (size_t i=0;i<cbmPrinterOutputQueue.size();++i)
      if (!(cbmPrinterOutputQueue[i]&0x1000U)) data.push_back(char(cbmPrinterOutputQueue[i]&255U));
  }

  bool Ep128VM::consumeCbmMFTPrinterOutput(const std::string& prefix)
  {
    // Legacy byte-only diagnostic API. Never discard an unseen command-only
    // event, or erase anything on a mismatching byte prefix.
    std::lock_guard<std::mutex> g(cbmPrinterMutex);
    if (prefix.size()>cbmPrinterOutputQueue.size()) return false;
    for (size_t i=0;i<prefix.size();++i)
      if ((cbmPrinterOutputQueue[i]&0x1000U) || uint8_t(cbmPrinterOutputQueue[i])!=uint8_t(prefix[i])) return false;
    cbmPrinterOutputQueue.erase(cbmPrinterOutputQueue.begin(),cbmPrinterOutputQueue.begin()+prefix.size());
    if (cbmPrinterOutputQueue.empty()) cbmPrinterDrainPending.store(false,std::memory_order_release);
    return true;
  }

  void Ep128VM::takeCbmMFTPrinterRecords(std::vector<uint16_t>& empty, uint64_t& overflow)
  {
    if (!empty.empty()) throw Ep128Emu::Exception("CBM-MFT printer staging not empty");
    empty.reserve(printerQueueLimit);
    std::lock_guard<std::mutex> g(cbmPrinterMutex);
    overflow=cbmPrinterOverflowCount;
    if (!cbmPrinterOutputQueue.empty()) {
      empty.swap(cbmPrinterOutputQueue);
      cbmPrinterDrainPending.store(false,std::memory_order_release);
    }
  }

  void Ep128VM::takeCbmMFTPrinterOutput(std::string& empty, uint64_t& overflow)
  {
    // Legacy diagnostics only. Refuse loss of command-only records.
    if (!empty.empty()) throw Ep128Emu::Exception("CBM-MFT printer staging not empty");
    empty.reserve(printerQueueLimit);
    std::lock_guard<std::mutex> g(cbmPrinterMutex);
    overflow=cbmPrinterOverflowCount;
    for (size_t i=0;i<cbmPrinterOutputQueue.size();++i)
      if (cbmPrinterOutputQueue[i]&0x1000U) throw Ep128Emu::Exception("CBM-MFT addressed records require record drain");
    for (size_t i=0;i<cbmPrinterOutputQueue.size();++i) empty.push_back(char(cbmPrinterOutputQueue[i]&255U));
    cbmPrinterOutputQueue.clear();
    cbmPrinterDrainPending.store(false,std::memory_order_release);
  }
#endif
  void Ep128VM::setPrinterCaptureEnabled(bool enabled)
  {
    printerDeviceConnected = true; // GUI opted into virtual printer
    printerCaptureEnabled = enabled;
    if (!enabled)
      printerOutputQueue.clear();
  }

  void Ep128VM::drainPrinterOutput(std::string& data)
  {
    data.clear();
    data.reserve(printerOutputQueue.size());
    while (!printerOutputQueue.empty()) {
      data.push_back(char(printerOutputQueue.front()));
      printerOutputQueue.pop_front();
    }
  }

  uint8_t Ep128VM::nickPortReadCallback(void *userData, uint16_t addr)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    if (vm.memoryTimingEnabled)
      vm.videoMemoryWait_IO();
    return (vm.nick.readPort(addr));
  }

  void Ep128VM::nickPortWriteCallback(void *userData,
                                      uint16_t addr, uint8_t value)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    if (vm.memoryTimingEnabled)
      vm.videoMemoryWait_IO();
    vm.nick.writePort(addr, value);
    if ((addr & 3) == 0) {
      vm.speakerDisabled = (value & 0x80) ? true : false;
      }
  }

  uint8_t Ep128VM::nickPortDebugReadCallback(void *userData, uint16_t addr)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    return (vm.nick.readPortDebug(addr));
  }

  uint8_t Ep128VM::exdosPortReadCallback(void *userData, uint16_t addr)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    // floppy emulation is disabled while recording or playing demo
    if (vm.isRecordingDemo | vm.isPlayingDemo)
      return uint8_t((addr & 0x0008) ? 0x7D : 0x00);
    switch (addr) {
    case 0x00:
      return vm.wd177x.readStatusRegister();
    case 0x01:
      return vm.wd177x.readTrackRegister();
    case 0x02:
      return vm.wd177x.readSectorRegister();
    case 0x03:
      return vm.wd177x.readDataRegister();
    }
    return uint8_t(  (vm.wd177x.getInterruptRequestFlag() ? 0x3E : 0x3C)
                   | (vm.wd177x.getFloppyDrive().getDiskChangeFlag() ?
                      0x00 : 0x40)
                   | (vm.wd177x.getDataRequestFlag() ? 0x80 : 0x00)
                   | (vm.wd177x.getFloppyDrive().getIsReady() ? 0x00 : 0x01));
  }

  void Ep128VM::syncFdcTimingCallback()
  {
    const bool pending=wd177x.needsTimingClock();
    if(wd177x.getFloppyDrive().isPhysicalDevice()||(!wd177x.getStepTimingModel()&&!getTurboExdosEnabled()))
      floppyStepSound.clear();
    else if(!wd177x.isTimedDriveBusy())floppyStepSound.setMotorActive(false);
    if (pending==fdcTimingCallbackRegistered) return;
    setCallback(&fdcTimingCallback,this,pending);
    fdcTimingCallbackRegistered=pending;
  }

  void Ep128VM::fdcTimingCallback(void* userData)
  {
    Ep128VM& vm=*static_cast<Ep128VM*>(userData);
    const uint64_t before=vm.wd177x.getStepPulseCount();
    vm.wd177x.clockTiming();
    if (before!=vm.wd177x.getStepPulseCount() &&
        !vm.rewindRestoreMode && !vm.rewindRenderMode &&
        !vm.isRecordingDemo && !vm.isPlayingDemo)
      vm.floppyStepSound.pulse(vm.wd177x.isLongSeekSound());
    vm.floppyStepSound.setMotorActive(vm.wd177x.isTimedDriveBusy() &&
      !vm.rewindRestoreMode && !vm.rewindRenderMode &&
      !vm.isRecordingDemo && !vm.isPlayingDemo);
    if (!vm.wd177x.needsTimingClock()) vm.syncFdcTimingCallback();
  }

  bool Ep128VM::setFloppyStepTimingModel(unsigned model)
  {
    if (model==wd177x.getStepTimingModel()) return true;
    if (!wd177x.setStepTimingModel(model)) return false;
    floppyStepSound.clear();syncFdcTimingCallback();
    ++rewindHostIOEpoch;
    return true;
  }

  void Ep128VM::exdosPortWriteCallback(void *userData,
                                       uint16_t addr, uint8_t value)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    // floppy emulation is disabled while recording or playing demo
    if (vm.isRecordingDemo | vm.isPlayingDemo)
      return;
    if (addr & 0x0008) {
      if (!(value & 0x0F)) {
        vm.wd177x.setFloppyDrive((Ep128Emu::FloppyDrive *) 0);
        vm.syncFdcTimingCallback();
        return;
      }
      if (value & 0x01)
        vm.wd177x.setFloppyDrive(&(vm.floppyDrives[0]));
      else if (value & 0x02)
        vm.wd177x.setFloppyDrive(&(vm.floppyDrives[1]));
      else if (value & 0x04)
        vm.wd177x.setFloppyDrive(&(vm.floppyDrives[2]));
      else
        vm.wd177x.setFloppyDrive(&(vm.floppyDrives[3]));
      if (value & 0x40)
        vm.wd177x.getFloppyDrive().setDiskChangeFlag(false);
      const uint8_t side=uint8_t((value & 0x10) >> 4);
      if(vm.getTurboExdosEnabled() &&
         !vm.wd177x.getFloppyDrive().isPhysicalDevice() &&
         vm.wd177x.getFloppyDrive().getCurrentSide()!=side) {
        Ep128Emu::FloppyDrive* selected=&vm.wd177x.getFloppyDrive();
        vm.wd177x.setFloppyDrive(nullptr);
        vm.wd177x.setFloppyDrive(selected);
      }
      vm.wd177x.getFloppyDrive().setSide(side);
      vm.syncFdcTimingCallback();
    }
    else {
      switch (addr) {
      case 0x00:
        vm.wd177x.writeCommandRegister(value);
        vm.syncFdcTimingCallback();
        break;
      case 0x01:
        vm.wd177x.writeTrackRegister(value);
        break;
      case 0x02:
        vm.wd177x.writeSectorRegister(value);
        break;
      case 0x03:
        vm.wd177x.writeDataRegister(value);
        break;
      }
    }
  }

  uint8_t Ep128VM::exdosPortDebugReadCallback(void *userData, uint16_t addr)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    switch (addr) {
    case 0x00:
      return vm.wd177x.readStatusRegisterDebug();
    case 0x01:
      return vm.wd177x.readTrackRegister();
    case 0x02:
      return vm.wd177x.readSectorRegister();
    case 0x03:
      return vm.wd177x.readDataRegisterDebug();
    }
    return uint8_t(  (vm.wd177x.getInterruptRequestFlag() ? 0x3E : 0x3C)
                   | (vm.wd177x.getFloppyDrive().getDiskChangeFlag() ?
                      0x00 : 0x40)
                   | (vm.wd177x.getDataRequestFlag() ? 0x80 : 0x00)
                   | (vm.wd177x.getFloppyDrive().getIsReady() ? 0x00 : 0x01));
  }

  uint8_t Ep128VM::spectrumEmulatorIOReadCallback(void *userData, uint16_t addr)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    switch (addr & 0xFF) {
    case 0x40:
    case 0x41:
    case 0x42:
    case 0x43:
      return vm.spectrumEmulatorIOPorts[addr & 3];
    case 0xFE:
      if (vm.spectrumEmulatorEnabled) {
        uint32_t  tmp = vm.z80.getReg().BC.B.h;
        if (vm.memory.readNoDebug(vm.z80.getReg().PC.W.l) == 0xDB)
          tmp = vm.z80.getReg().AF.B.h;
        tmp = ((tmp & 0xFFU) << 8) | (uint32_t(addr) & 0xFFU);
        tmp = (tmp & 0x3FFFU) | (uint32_t(vm.pageTable[tmp >> 14]) << 14);
        vm.spectrumEmulatorIOPorts[0] = uint8_t((tmp >> 8) & 0xFF);
        vm.spectrumEmulatorIOPorts[1] = uint8_t(tmp & 0xFF);
        vm.spectrumEmulatorIOPorts[2] = 0xFF;
        vm.spectrumEmulatorIOPorts[3] = 0x3F;
        vm.z80.NMI_();
      }
      break;
    }
    return 0xFF;
  }

  void Ep128VM::spectrumEmulatorIOWriteCallback(void *userData,
                                                uint16_t addr, uint8_t value)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    switch (addr & 0xFF) {
    case 0x44:
      vm.spectrumEmulatorEnabled = bool(value & 0x80);
      break;
    case 0xFE:
      if (vm.spectrumEmulatorEnabled) {
        uint32_t  tmp = vm.z80.getReg().BC.B.h;
        if (vm.memory.readNoDebug(vm.z80.getReg().PC.W.l) == 0xD3)
          tmp = vm.z80.getReg().AF.B.h;
        tmp = ((tmp & 0xFFU) << 8) | (uint32_t(addr) & 0xFFU);
        tmp = (tmp & 0x3FFFU) | (uint32_t(vm.pageTable[tmp >> 14]) << 14);
        vm.spectrumEmulatorIOPorts[0] = uint8_t((tmp >> 8) & 0xFF);
        vm.spectrumEmulatorIOPorts[1] = uint8_t(tmp & 0xFF);
        vm.spectrumEmulatorIOPorts[2] =
            uint8_t(((value & 0x06) >> 1) | ((value & 0x01) << 2)
                    | ((value & 0x40) >> 3) | (value & 0x30)
                    | ((value & 0x08) << 3) | ((value & 0x40) << 1));
        vm.spectrumEmulatorIOPorts[3] = 0x9F;
        vm.z80.NMI_();
      }
      break;
    }
  }

  uint8_t Ep128VM::externalDACIOReadCallback(void *userData, uint16_t addr)
  {
#if 0
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    return vm.externalDACIOPorts[addr & 3];
#else
    (void) userData;
    (void) addr;
#endif
    return 0xFF;
  }

  void Ep128VM::externalDACIOWriteCallback(void *userData,
                                           uint16_t addr, uint8_t value)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    if (value != vm.externalDACIOPorts[addr & 3]) {
      vm.externalDACIOPorts[addr & 3] = value;
      vm.externalDACOutput =
          (uint32_t(vm.externalDACIOPorts[0])
           + uint32_t(vm.externalDACIOPorts[1])
           + ((uint32_t(vm.externalDACIOPorts[2])
               + uint32_t(vm.externalDACIOPorts[3])) << 16U)) * 45U;
    }
  }

#ifdef ENABLE_MIDI_PORT
  uint8_t Ep128VM::midiPortReadCallback(void *userData, uint16_t addr)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    uint8_t   value = 0xFF;
    if (!(vm.isRecordingDemo | vm.isPlayingDemo)) {
      vm.midiBufferMutex.lock();
      if (!(addr & 1)) {
        value = vm.midiDevFlags;
        if (vm.midiBufferReadPos == vm.midiBufferWritePos)
          value = value | 0x80;
        if (vm.midiBufferReadPos == ((vm.midiBufferWritePos + 1) & 0xFF))
          value = value | 0x40;
      }
      else if (!(vm.midiDevFlags & 0x01) &&
               vm.midiBufferReadPos != vm.midiBufferWritePos) {
        value = vm.midiBuffer[vm.midiBufferReadPos];
        vm.midiBufferReadPos = (vm.midiBufferReadPos + 1) & 0xFF;
      }
      vm.midiBufferMutex.unlock();
    }
    return value;
  }

  void Ep128VM::midiPortWriteCallback(void *userData,
                                      uint16_t addr, uint8_t value)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    if (!(vm.isRecordingDemo | vm.isPlayingDemo)) {
      vm.midiBufferMutex.lock();
      if (!(addr & 1)) {
        if (value == 0x00) {
          vm.midiBufferReadPos = 0;
          vm.midiBufferWritePos = 0;
          vm.midiSavedStatus = 0x00;
          vm.midiInputDecoder.reset();
        }
      }
      else if (!(vm.midiDevFlags & 0x02) &&
               vm.midiBufferReadPos != ((vm.midiBufferWritePos + 1) & 0xFF)) {
        vm.midiBuffer[vm.midiBufferWritePos] = value;
        vm.midiBufferWritePos = (vm.midiBufferWritePos + 1) & 0xFF;
      }
      vm.midiBufferMutex.unlock();
    }
  }

  uint8_t Ep128VM::midiPortDebugReadCallback(void *userData, uint16_t addr)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    uint8_t   value = 0xFF;
    vm.midiBufferMutex.lock();
    if (!(addr & 1)) {
      value = vm.midiDevFlags;
      if (vm.midiBufferReadPos == vm.midiBufferWritePos)
        value = value | 0x80;
      if (vm.midiBufferReadPos == ((vm.midiBufferWritePos + 1) & 0xFF))
        value = value | 0x40;
    }
    else if (!(vm.midiDevFlags & 0x01) &&
             vm.midiBufferReadPos != vm.midiBufferWritePos) {
      value = vm.midiBuffer[vm.midiBufferReadPos];
    }
    vm.midiBufferMutex.unlock();
    return value;
  }
#endif

#ifdef ENABLE_A02_2DFX
  void Ep128VM::setA02Model122(bool newer)
  {
    if (isRecordingDemo || isPlayingDemo || seriesRecording || seriesPlayback ||
        demoRecordPendingFile)
      throw Ep128Emu::Exception("cannot switch 2DFX model while recording or playing a demo");
    if (a02Device.newer() == newer) return;
    a02Device.setNewer(newer);
    ++rewindHostIOEpoch;
    a02UpdateIRQ();
  }

  void Ep128VM::setA02Enabled(bool enabled)
  {
    if (isRecordingDemo || isPlayingDemo || seriesRecording || seriesPlayback ||
        demoRecordPendingFile)
      throw Ep128Emu::Exception("cannot switch 2DFX while recording or playing a demo");
    if (a02Device.enabled() == enabled)
      return;
    // GUI takes the VMThread lock before entering this method. Never leave
    // host RRAM, pending raster IRQ or an old rewind epoch after switch.
    a02Device.setEnabled(enabled);
    ++rewindHostIOEpoch;
    a02ConnectPorts();
    a02UpdateIRQ();
  }

  void Ep128VM::a02ConnectPorts()
  {
    const bool enabled = a02Device.enabled();
    ioPorts.setReadCallback(0xF8, 0xF9,
                            enabled ? &a02PortReadCallback : 0, this, 0x00);
    ioPorts.setDebugReadCallback(0xF8, 0xF9,
                                 enabled ? &a02PortDebugReadCallback : 0,
                                 this, 0x00);
    ioPorts.setWriteCallback(0xF8, 0xF9,
                             enabled ? &a02PortWriteCallback : 0, this, 0x00);
  }

  void Ep128VM::restoreA02Snapshot(Ep128Emu::A02TwoDFX *state,
                                   uint32_t phaseLow, int32_t phaseHigh)
  {



    if (!state && rewindRestoreMode)
      return;
    a02DemoStatePresent = (state != 0);
    if (state) {
      a02Device.swapSnapshot(*state);
      nickCyclesRemainingL = phaseLow;
      nickCyclesRemainingH = phaseHigh;
      a02ConnectPorts();
    }
    else if (!rewindRestoreMode) {
      // A legacy file carries no card state. Never retain stale resources.
      a02Device.reset();
    }
    // DAVE's saved pin level is already restored; an equal level creates no edge.
    a02UpdateIRQ();
    if (!rewindRestoreMode)
      ++rewindHostIOEpoch;
  }

  void Ep128VM::a02UpdateIRQ()
  {
    // DAVE external INT2 is active-low and negative-edge latched.
    // Never combine active-high 2DFX pending with NICK's INT1 edge.
    dave.setInt2State(int(!a02Device.irq()));
  }

  uint8_t Ep128VM::a02PortReadCallback(void *userData, uint16_t addr)
  {
    Ep128VM& vm = *reinterpret_cast<Ep128VM *>(userData);
    // Legacy demos were recorded with the expansion bus disconnected.
    if (vm.isPlayingDemo && !vm.a02DemoStatePresent)
      return 0xFF;
    uint8_t value = vm.a02Device.read(addr);
    vm.a02UpdateIRQ();
    return value;
  }

  uint8_t Ep128VM::a02PortDebugReadCallback(void *userData, uint16_t addr)
  {
    Ep128VM& vm = *reinterpret_cast<Ep128VM *>(userData);
    return vm.a02Device.debugRead(addr);
  }

  void Ep128VM::a02PortWriteCallback(void *userData, uint16_t addr,
                                     uint8_t value)
  {
    Ep128VM& vm = *reinterpret_cast<Ep128VM *>(userData);
    if (vm.isPlayingDemo && !vm.a02DemoStatePresent)
      return;
    vm.a02Device.write(addr, value);
    // Internal device RAM and parser state are part of rewind checkpoints.
    vm.a02UpdateIRQ();
  }
#endif

  uint8_t Ep128VM::cmosMemoryIOReadCallback(void *userData, uint16_t addr)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    switch (addr) {
    case 0x00:
      return vm.cmosMemoryRegisterSelect;
    case 0x01:
      {
        uint8_t tmp = vm.cmosMemoryRegisterSelect & 0x3F;
        switch (tmp) {
        case 0x0A:
          // NOTE: this register is assumed to be checked
          // before reading time and date
          vm.updateRTC();
          return 0x00;
        case 0x0B:
          return (vm.cmosMemory[tmp] & uint8_t(0x06));
        case 0x0C:
          return 0x00;
        case 0x0D:
          return 0x80;
        default:
          return (vm.cmosMemory[tmp]);
        }
      }
    }
    return 0xFF;
  }

  void Ep128VM::cmosMemoryIOWriteCallback(void *userData,
                                          uint16_t addr, uint8_t value)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    switch (addr) {
    case 0x00:
      vm.cmosMemoryRegisterSelect = value;
      break;
    case 0x01:
      vm.cmosMemory[vm.cmosMemoryRegisterSelect & 0x3F] = value;
      if (!(vm.isRecordingDemo || vm.isPlayingDemo || vm.rewindRestoreMode || vm.rewindRenderMode))
        vm.writeCMOSBattery(vm.cmosMemoryRegisterSelect & 0x3F, value);
      break;
    }
  }

  uint8_t Ep128VM::ideDriveIOReadCallback(void *userData, uint16_t addr)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    // IDE emulation is disabled while recording or playing demo
    if (!(vm.isRecordingDemo | vm.isPlayingDemo))
      return vm.ideInterface->readPort(addr);
    return 0xFF;
  }

  void Ep128VM::ideDriveIOWriteCallback(void *userData,
                                        uint16_t addr, uint8_t value)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    // IDE emulation is disabled while recording or playing demo
    if (!(vm.isRecordingDemo | vm.isPlayingDemo))
      vm.ideInterface->writePort(addr, value);
  }

  void Ep128VM::mouseRTSWriteCallback(void *userData,
                                      uint16_t addr, uint8_t value)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
#ifndef EP128EMU_LIBRETRO_CORE
    if (vm.cbmIEC) {
      vm.prvB7PortState = value;
      vm.davePortWriteCallback(userData, addr, value);
      return;
    }
#endif
    if ((value ^ vm.prvB7PortState) & 0x02) {
      if (!vm.mouseTimer) {
        if (EP128EMU_UNLIKELY(!vm.mouseEmulationEnabled)) {
          // mouse data is requested for the first time since reset()
          vm.mouseEmulationEnabled = true;
          vm.mouseDeltaX = 0;
          vm.mouseDeltaY = 0;
          vm.mouseButtonState = 0x00;
          vm.mouseWheelDelta = 0x00;
        }
        vm.setCallback(&mouseTimerCallback, userData, true);
        uint8_t   dx = uint8_t(vm.mouseDeltaX) & 0xFF;
        uint8_t   dy = uint8_t(vm.mouseDeltaY) & 0xFF;
        uint32_t  mouseData_ =
            uint32_t(vm.mouseWheelDelta)
            | (uint32_t(((vm.mouseButtonState >> 2) & 0x07) | 0x10) << 8)
            | (uint32_t(dx) << 24) | (uint32_t(dy) << 16);
        // ExCnt = 4
        // PS/2 mouse ID = 4
        // hardware version = 0x14
        // firmware version = 0x19
        // EnterMice ID = 0x5D
        vm.mouseData = (uint64_t(mouseData_) << 32) | 0x4414195DULL;
        vm.mouseDeltaX = 0;
        vm.mouseDeltaY = 0;
        vm.mouseWheelDelta = 0x00;
      }
      // send next nibble to DAVE (port 0xB6)
      uint8_t daveInput = uint8_t(vm.mouseData >> 60) & 0x0F;
      vm.mouseData = vm.mouseData << 4;
      daveInput = daveInput | (((~vm.mouseButtonState) & 0x03) << 4);
      vm.dave.setMouseInput(daveInput);
      // 1500 us
      vm.mouseTimer = (uint32_t(vm.nickFrequency) * 1573U + 0x00080000U) >> 20;
    }
    vm.prvB7PortState = value;
    vm.davePortWriteCallback(userData, addr, value);
  }

#ifdef ENABLE_RESID

  uint8_t Ep128VM::sidPortReadCallback(void *userData, uint16_t addr)
  {
    // write-only ports
    (void) userData;
    (void) addr;
    return 0xFF;
  }

  void Ep128VM::sidPortWriteCallback(void *userData,
                                     uint16_t addr, uint8_t value)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    if (!vm.sidModel)
      return;
    if (!(addr & 1)) {
      vm.sidAddressRegister = value & 0x1F;
    }
    else {
      if (EP128EMU_UNLIKELY(!vm.sidEnabled)) {
        vm.setCallback(&Ep128VM::sidCallback, &vm, true);
        vm.sidEnabled = true;
      }
      vm.sid->write(vm.sidAddressRegister, value);
    }
  }

  uint8_t Ep128VM::sidPortDebugReadCallback(void *userData, uint16_t addr)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    if (!vm.sidModel)
      return 0xFF;
    if (!(addr & 1))
      return vm.sidAddressRegister;
    return uint8_t(vm.sid->readDebug(vm.sidAddressRegister));
  }

#endif

  void Ep128VM::mouseTimerCallback(void *userData)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    if (EP128EMU_EXPECT(vm.mouseTimer > 1U)) {
      vm.mouseTimer--;
      return;
    }
    vm.mouseTimer = 0U;
    vm.mouseData = 0ULL;
    vm.setCallback(&mouseTimerCallback, userData, false);
    vm.dave.clearMouseInput();
  }

  void Ep128VM::cancelPendingTapeRelayRelease()
  {
    if (tapeRelayPendingNickCycles != 0U) {
      tapeRelayPendingNickCycles = 0U;
      setCallback(&tapeRelayReleaseCallback, this, false);
    }
  }

  void Ep128VM::tapeRelayReleaseCallback(void *userData)
  {
    Ep128VM& vm = *(reinterpret_cast<Ep128VM *>(userData));
    if (vm.tapeRelayPendingNickCycles == 0U)
      return;
    if (--vm.tapeRelayPendingNickCycles != 0U)
      return;
    vm.setCallback(&tapeRelayReleaseCallback, &vm, false);
    // A long REM OFF qualifies the NEXT audible relay click only.
    // Crucially this does NOT delay the actual tape motor or spin-up.
    vm.tapeRelaySoundArmed = (vm.remoteControlState == 0U);
  }

  void Ep128VM::onTapeRemoteCommandChange(uint8_t previousRemoteState)
  {
    const uint8_t changed = (remoteControlState ^ previousRemoteState) & 3U;
    const bool soundAllowed = !getIsTapeMotorForcedOn() &&
        !rewindRestoreMode && !rewindRenderMode && !snapshotLoadFlag &&
        !isPlayingDemo && !getIsTemporaryFastLoadActive();
    // STOP hears the electrical relay itself, not the combined motor signal.
    // The two REM outputs can switch independently even when the motor stays on.
    if (soundAllowed && !isRecordingDemo && getTapeButtonState()==0) {
      if (changed & 1U) tapeQuietRelaySound.pulse();
      if (changed & 2U) tapeQuietRelaySound.pulse();
    }
    const bool remoteOn = bool(remoteControlState);
    if (remoteOn == bool(previousRemoteState))
      return;  // REM1/REM2 overlap and unchanged combined motor command.
    if (remoteOn) {
      const bool audibleEngagement = tapeRelaySoundArmed &&
          !getIsTapeMotorForcedOn() && !rewindRestoreMode;
      cancelPendingTapeRelayRelease();
      tapeRelaySoundArmed = false;
      if (audibleEngagement) {
        ++tapeRelayEngagementCount;
        if (soundAllowed && getTapeButtonState()!=0)
          ++tapeMotorClickCount;
      }
    }
    else {


      cancelPendingTapeRelayRelease();
      if (tapeRelayReleaseDelayMs == 0U) {
        tapeRelaySoundArmed = true;
      }
      else {
        tapeRelaySoundArmed = false;
        tapeRelayPendingNickCycles =
            uint32_t((uint64_t(nickFrequency) *
                      uint64_t(tapeRelayReleaseDelayMs) + 999U) / 1000U);
        if (tapeRelayPendingNickCycles == 0U)
          tapeRelayPendingNickCycles = 1U;
        setCallback(&tapeRelayReleaseCallback, this, true);
      }
    }
  }

  void Ep128VM::onTapeRemoteMotorTransition(bool previouslyOn)
  {
    const bool motorOn = getIsTapeMotorOn();
    if (previouslyOn == motorOn || rewindRestoreMode)
      return; // No actual motor edge (including REM1/REM2 overlap or FORCE).

    if (!motorOn) {
      tapeSpinUpSamplesRemaining = 0U;
      tapeSpinUpRemoteArmed = false;
      dave.setTapeInput(0, 0);
    }
    else if (haveTape() && getTapeButtonState() == 1) {


      tapeSpinUpSamplesRemaining =
          uint32_t((uint64_t(getTapeSampleRate()) *
                    uint64_t(tapeMotorSpinUpDelayMs) + 999U) / 1000U);
      tapeSpinUpRemoteArmed = true;
    }
  }

  void Ep128VM::tapeCallback(void *userData)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    vm.tapeSamplesRemaining += vm.tapeSamplesPerNickCycle;
    if (vm.tapeSamplesRemaining > 0) {
      // assume tape sample rate < nickFrequency
      vm.tapeSamplesRemaining -= (int64_t(1) << 32);
      if (vm.tapeSpinUpSamplesRemaining > 0U) {
        // A motor has started, but the capstan has not reached speed.
        // Neither consume a tape sample nor expose input to the DAVE.
        --vm.tapeSpinUpSamplesRemaining;
        vm.dave.setTapeInput(0, 0);
      }
      else {
        int daveTapeInput =
            vm.runTape(int(vm.soundOutputSignal & 0xFFFFU));
        vm.dave.setTapeInput(daveTapeInput, daveTapeInput);
      }
    }
  }

  void Ep128VM::demoPlayCallback(void *userData)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    while (!vm.demoTimeCnt) {
      if (vm.haveTape() &&
          vm.getIsTapeMotorOn() && vm.getTapeButtonState() != 0) {
        vm.stopDemoPlayback();
      }
      try {
        uint8_t   evtType = vm.demoBuffer.readByte();
        uint8_t   evtBytes = vm.demoBuffer.readByte();
        uint32_t  evtData_ = 0U;
        unsigned char *evtData = reinterpret_cast< unsigned char * >(&evtData_);
        for (uint8_t i = 0; i < evtBytes; i++)
          evtData[i & 3] = vm.demoBuffer.readByte();
        switch (evtType) {
        case 0x00:
          if (vm.demoPartMode) {
            vm.demoPartEnded = true;
            vm.setCallback(&demoPlayCallback, &vm, false);
            vm.demoTimeCnt = 0;
            vm.demoBuffer.clear();
            // Keep the playback I/O guards until the CPU instruction completes.
            return;
          }
          vm.stopDemoPlayback();
          break;
        case 0x01:
          vm.dave.setKeyboardState(evtData[0], 1);
          break;
        case 0x02:
          vm.dave.setKeyboardState(evtData[0], 0);
          break;
        case 0x03:
          // FIXME: ugly hack to enable mouse input only from the demo file
          vm.isPlayingDemo = false;
          vm.setMouseState(int8_t(evtData[0]), int8_t(evtData[1]),
                           evtData[2], evtData[3]);
          vm.isPlayingDemo = true;
          break;
        }
        if (vm.isPlayingDemo)
          vm.demoTimeCnt = vm.demoBuffer.readUIntVLen();
      }
      catch (...) {
        if (vm.demoPartMode) {
          vm.demoPartEnded = true;
          vm.seriesPlayback = false;
          const bool internal = vm.seriesInternal;
          vm.seriesInternal = true;
          vm.stopDemoPlayback();
          vm.seriesInternal = internal;
          throw;
        }
        vm.stopDemoPlayback();
      }
      if (!vm.isPlayingDemo) {
        vm.demoBuffer.clear();
        vm.demoTimeCnt = 0U;
        break;
      }
    }
    if (vm.demoTimeCnt)
      vm.demoTimeCnt--;
  }

  void Ep128VM::demoRecordCallback(void *userData)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    vm.demoTimeCnt++;
    if (vm.seriesRecording)
      ++vm.seriesPartTicks;
  }

  void Ep128VM::videoCaptureCallback(void *userData)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    // Capture the same external stereo mix as the live audio output.
    vm.videoCapture->runOneCycle(vm.soundOutputSignal + vm.externalDACOutput);
  }

#ifdef ENABLE_RESID

  void Ep128VM::sidCallback(void *userData)
  {
    Ep128VM&  vm = *(reinterpret_cast<Ep128VM *>(userData));
    int64_t   tmp = vm.daveCyclesRemaining + vm.daveCyclesPerNickCycle;
    if (tmp >= 0L) {
      do {
        tmp -= (int64_t(1) << 32);
        vm.sidOutputAccumulator = 0;
        SID::clockCallback(vm.sid);
        SID::clockCallback(vm.sid);
        // FIXME: this is the maximum safe range with all 4 DAVE channels
        // active, but it can overflow with tape feedback (unlikely in
        // practice)
        const int32_t sidOutputMax = (65535 - (63 * 4 * 128)) << 15;
        const int32_t sidOutputOffs = (65535 - (63 * 4 * 128) + 1) << 14;
        int32_t outL = vm.sidOutputAccumulator * vm.sidVolumeL + sidOutputOffs;
        int32_t outR = vm.sidOutputAccumulator * vm.sidVolumeR + sidOutputOffs;
        outL = (outL >= 0 ? (outL < sidOutputMax ? outL : sidOutputMax) : 0);
        outR = (outR >= 0 ? (outR < sidOutputMax ? outR : sidOutputMax) : 0);
        vm.externalDACOutput = uint32_t((outL >> 15) | ((outR >> 15) << 16));
      } while (EP128EMU_UNLIKELY(tmp >= 0L));
    }
  }

#endif

  uint8_t Ep128VM::checkSingleStepModeBreak()
  {
    uint16_t  addr = z80.getReg().PC.W.l;
    uint8_t   b0 = 0x00;
    if (singleStepMode == 3) {
      b0 = memory.readOpcode(addr);
      if (!singleStepMode)
        return b0;
    }
    else
      b0 = memory.readNoDebug(addr);
    int32_t   nxtAddr = int32_t(-1);
    if (singleStepMode == 2 || singleStepMode == 4) {
      // 'step over' or 'step into' mode
      if (singleStepModeNextAddr >= 0 &&
          int32_t(addr) != singleStepModeNextAddr) {
        return b0;
      }
      int     opType = 0;
      if (b0 < 0x80) {
        if (b0 == 0x10)
          opType = 0x12;                // DJNZ
        else if ((b0 & 0xE7) == 0x20)
          opType = 0x22;                // conditional JR
        else if (b0 == 0x76)
          opType = 0x71;                // HLT
      }
      else if (b0 != 0xED) {
        if (b0 == 0xCD)
          opType = 0x43;                // CALL
        else if ((b0 & 0xC7) == 0xC2 || (b0 & 0xC7) == 0xC4)
          opType = 0x33;                // conditional JP or CALL
        else if ((b0 & 0xC7) == 0xC7)
          opType = (b0 == 0xF7 ? 0x52 : 0x61);  // EXOS, RST
      }
      else {
        uint8_t b1 = memory.readNoDebug((addr + 1) & 0xFFFF);
        if ((b1 & 0xF4) == 0xB0)
          opType = 0x82;                // LDIR etc.
      }
      if (singleStepMode == 2) {
        // step over
        if (opType != 0)
          nxtAddr = int32_t((addr + uint16_t(opType & 0x0F)) & 0xFFFF);
      }
      else if (opType == 0x22 || opType == 0x33) {
        // step into
        uint16_t  tmp = memory.readNoDebug((addr + 1) & 0xFFFF);
        if (opType == 0x22) {           // conditional JR
          if (tmp & 0x80)
            tmp = tmp | 0xFF00;
          nxtAddr = int32_t((addr + 2 + tmp) & 0xFFFF);
        }
        else {                          // conditional JP or CALL
          tmp = tmp | (uint16_t(memory.readNoDebug((addr + 2) & 0xFFFF)) << 8);
          nxtAddr = int32_t(tmp);
        }
      }
    }
    singleStepModeNextAddr = nxtAddr;
    if (!memory.checkIgnoreBreakPoint(addr))
      breakPointCallback(breakPointCallbackUserData, 3, addr, b0);
    return b0;
  }

  void Ep128VM::spectrumEmulatorNMI_AttrWrite(uint32_t addr, uint8_t value)
  {
    spectrumEmulatorIOPorts[0] = uint8_t((addr >> 8) & 0xFF);
    spectrumEmulatorIOPorts[1] = uint8_t(addr & 0xFF);
    spectrumEmulatorIOPorts[2] =
        uint8_t(((value & 0x06) >> 1) | ((value & 0x01) << 2)
                | ((value & 0x40) >> 3) | (value & 0x30)
                | ((value & 0x08) << 3) | ((value & 0x40) << 1));
    spectrumEmulatorIOPorts[3] = 0xDF;
    z80.NMI_();
  }

  void Ep128VM::updateRTC()
  {
    std::time_t newTime = std::time((std::time_t *) 0);
    if (int64_t(newTime) == prvRTCTime)
      return;
    if (isRecordingDemo | isPlayingDemo)
      return;
    prvRTCTime = int64_t(newTime);
    std::tm   tmp;
    std::memcpy(&tmp, std::localtime(&newTime), sizeof(std::tm));
    cmosMemory[0x00] = uint8_t(tmp.tm_sec);
    cmosMemory[0x02] = uint8_t(tmp.tm_min);
    cmosMemory[0x04] = uint8_t(tmp.tm_hour);
    cmosMemory[0x06] = uint8_t(tmp.tm_wday + 1);
    cmosMemory[0x07] = uint8_t(tmp.tm_mday);
    cmosMemory[0x08] = uint8_t(tmp.tm_mon + 1);
    cmosMemory[0x09] = uint8_t((tmp.tm_year + 20) % 100);
    if (cmosMemory[0x0B] & 0x02) {
      // 12 hours mode
      int     h = cmosMemory[0x04];
      h = (h > 12 ? ((h - 12) | 0x80) : (h < 12 ? (h > 0 ? h : 12) : 0x8C));
      cmosMemory[0x04] = uint8_t(h);
    }
    if (!(cmosMemory[0x0B] & 0x04)) {
      // BCD mode
      for (int i = 0; i < 10; i++) {
        if (i < 6) {
          if (i & 1)
            continue;
          if (i == 4) {
            uint8_t b7 = cmosMemory[i] & 0x80;
            uint8_t b0to6 = cmosMemory[i] & 0x7F;
            cmosMemory[i] = uint8_t(((b0to6 / 10) << 4) | (b0to6 % 10)) | b7;
            continue;
          }
        }
        cmosMemory[i] =
            uint8_t(((cmosMemory[i] / 10) << 4) | (cmosMemory[i] % 10));
      }
    }
  }

  // The host battery is distinct from historical guest CMOS state.
  static bool cmosBatteryRegister(unsigned n)
  {
    return n >= 0x0E || n == 1 || n == 3 || n == 5 || n == 0x0B;
  }

  void Ep128VM::loadCMOSBattery()
  {
    if (cmosBatteryPending) return;
    try {
      uint8_t b[72];
      if (Ep128Emu::RTCBattery::read(Ep128Emu::RTCBattery::path("cmos-rtc.dat"), "CMO1", b, sizeof(b))) {
        for (unsigned i=0;i<64;i++)
          if (cmosBatteryRegister(i)) cmosBattery[i]=b[4+i];
      }
    } catch (...) {}  // Missing/corrupt/unavailable optional battery is nonfatal.
  }

  void Ep128VM::writeCMOSBattery(uint8_t addr,uint8_t value)
  {
    if (!cmosBatteryRegister(addr)) return;
    cmosBattery[addr]=value;
    cmosBatteryDirty[addr]=true;
    if (!cmosBatteryPending) cmosBatteryFlushTimer.reset();
    cmosBatteryPending=true;
  }

  void Ep128VM::saveCMOSBattery()
  {
    if (!cmosBatteryPending) return;
    cmosBatteryFlushTimer.reset();
    try {
      const std::string p=Ep128Emu::RTCBattery::path("cmos-rtc.dat");
      Ep128Emu::RTCBattery::Lock lock(p);
      if (!lock) return;
      uint8_t b[72];
      if (!Ep128Emu::RTCBattery::read(p,"CMO1",b,sizeof(b))) {
        std::memcpy(b,"CMO1",4);
        std::memset(b+4,0,64);
        for(unsigned i=0;i<64;i++)
          if(cmosBatteryRegister(i)) b[4+i]=cmosBattery[i];
      }
      for(unsigned i=0;i<64;i++)
        if(cmosBatteryDirty[i]) b[4+i]=cmosBattery[i];
      if(!Ep128Emu::RTCBattery::replace(p,b,sizeof(b))) return;
      for(unsigned i=0;i<64;i++)
        if(cmosBatteryRegister(i)) cmosBattery[i]=b[4+i];
      std::memset(cmosBatteryDirty,0,sizeof(cmosBatteryDirty));
      cmosBatteryPending=false;
    } catch (...) {}
  }

  void Ep128VM::resetCMOSMemory(bool restoreBattery)
  {
    cmosMemoryRegisterSelect = 0xFF;
    std::memset(cmosMemory,0,sizeof(cmosMemory));
    cmosMemory[63] = 0xFF;
    prvRTCTime = -1L;
    if(restoreBattery) {
      // Reset is a real hardware operation, not a way to clear battery RAM.
      // Keep pending live bytes even if storage is temporarily unavailable.
      if (!(isRecordingDemo || isPlayingDemo || rewindRestoreMode || rewindRenderMode))
        saveCMOSBattery();
      loadCMOSBattery();
      for(unsigned i=0;i<64;i++)
        if(cmosBatteryRegister(i)) cmosMemory[i]=cmosBattery[i];
    }
  }

  void Ep128VM::resetFloppyDrives(bool isColdReset)
  {
    wd177x.setFloppyDrive((Ep128Emu::FloppyDrive *) 0);
    wd177x.reset(isColdReset);
    floppyStepSound.clear();
    syncFdcTimingCallback();
    for (int i = 0; i < 4; i++) {
      floppyDrives[i].reset();
      if (isColdReset)
        floppyDrives[i].setDiskChangeFlag(true);
    }
  }

  void Ep128VM::setCallback(void (*func)(void *userData), void *userData_,
                            bool isEnabled)
  {
    if (!func)
      return;
    const size_t  maxCallbacks = sizeof(callbacks) / sizeof(Ep128VMCallback);
    int     ndx = -1;
    for (size_t i = 0; i < maxCallbacks; i++) {
      if (callbacks[i].func == func && callbacks[i].userData == userData_) {
        ndx = int(i);
        break;
      }
    }
    if (ndx >= 0) {
      Ep128VMCallback   *prv = (Ep128VMCallback *) 0;
      Ep128VMCallback   *p = firstCallback;
      while (p) {
        if (p == &(callbacks[ndx])) {
          if (prv)
            prv->nxt = p->nxt;
          else
            firstCallback = p->nxt;
          break;
        }
        prv = p;
        p = p->nxt;
      }
      if (!isEnabled) {
        callbacks[ndx].func = (void (*)(void *)) 0;
        callbacks[ndx].userData = (void *) 0;
        callbacks[ndx].nxt = (Ep128VMCallback *) 0;
      }
    }
    if (!isEnabled)
      return;
    if (ndx < 0) {
      for (size_t i = 0; i < maxCallbacks; i++) {
        if (callbacks[i].func == (void (*)(void *)) 0) {
          ndx = int(i);
          break;
        }
      }
      if (ndx < 0)
        throw Ep128Emu::Exception("Ep128VM: too many callbacks");
    }
    callbacks[ndx].func = func;
    callbacks[ndx].userData = userData_;
    callbacks[ndx].nxt = (Ep128VMCallback *) 0;
    if (isEnabled) {
      Ep128VMCallback   *prv = (Ep128VMCallback *) 0;
      Ep128VMCallback   *p = firstCallback;
      while (p) {
        prv = p;
        p = p->nxt;
      }
      p = &(callbacks[ndx]);
      if (prv)
        prv->nxt = p;
      else
        firstCallback = p;
    }
  }

  // --------------------------------------------------------------------------

  Ep128VM::Ep128VM(Ep128Emu::VideoDisplay& display_,
                   Ep128Emu::AudioOutput& audioOutput_)
    : VirtualMachine(display_, audioOutput_),
      z80(*this),
      memory(*this),
      ioPorts(*this),
      dave(*this),
      nick(*this),
      nickCyclesRemainingL(0U),
      nickCyclesRemainingH(0),
      cpuCyclesPerNickCycle(0L),
      cpuCyclesRemaining(-1L),
      daveCyclesPerNickCycle(0L),
      daveCyclesRemaining(-1L),
      memoryWaitCycles_M1(0L),
      memoryWaitCycles(0L),
      memoryWaitMode(1),
      memoryTimingEnabled(true),
      singleStepMode(0),
      singleStepModeNextAddr(int32_t(-1)),
      tapeCallbackFlag(false),
      tapeMotorSpinUpDelayMs(0U),
      tapeSpinUpSamplesRemaining(0U),
      tapeSpinUpRewindRestored(false),
      tapeSpinUpRemoteArmed(false),
      tapeRelayReleaseDelayMs(0U),
      tapeRelayPendingNickCycles(0U),
      tapeRelayEngagementCount(0U),
      tapeMotorClickCount(0U),
      tapeRelaySoundArmed(true),
      remoteControlState(0x00),
      printerDataLatch(0x00),
      printerStrobeActive(false),
      printerCaptureEnabled(false),
      printerDeviceConnected(false),
      printerOutputQueue(),
      printerOverflowCount(0U),
      cbmPrinterDrainPending(false),
#ifndef EP128EMU_LIBRETRO_CORE
      cbmIEC(),
#endif
      cbmQuickLoadFile((std::FILE *) 0, &std::fclose),
      soundOutputSignal(0U),
      externalDACOutput(0U),
      speakerDisabled(false),
      demoFile((Ep128Emu::File *) 0),
      demoRecordPendingFile((Ep128Emu::File *) 0),
      seriesRecording(false), seriesPlayback(false), seriesInternal(false),
      seriesOverwrite(false), seriesReplacePending(false),
      demoPartMode(false), demoPartEnded(false), demoPartDefaultFILE(false),
      demoPartFileIOEnabled(false),
      seriesPlayIndex(0), seriesPartNumber(0),
      seriesStartFrame(0), seriesPartTicks(0),
      demoBuffer(),
      isRecordingDemo(false),
      isPlayingDemo(false),
      snapshotLoadFlag(false),
      rewindRestoreMode(false),
      rewindRenderMode(false),
      rewindHostIOEpoch(0U),
      demoTimeCnt(0U),
      breakPointPriorityThreshold(0),
      cmosMemoryRegisterSelect(0xFF),
      spectrumEmulatorEnabled(false),
      cmosBatteryPending(false),
      prvRTCTime(-1L),
      firstCallback((Ep128VMCallback *) 0),
      videoCapture((Ep128Emu::VideoCapture *) 0),
      nickCyclesPerCPUCycleD2(0U),
      videoMemoryWaitMult(0U),
      videoMemoryWaitCycles(0U),
      videoMemoryWaitCycles_M1(0U),
      videoMemoryWaitCycles_IO(0U),
      tapeSamplesPerNickCycle(0),
      tapeSamplesRemaining(0),
      cpuFrequency(4000000),
      daveFrequency(500000),
      nickFrequency(889846),
      waitCycleCnt(1),
      videoMemoryLatency(359455),
      videoMemoryLatency_M1(355589),
      videoMemoryLatency_IO(362928),
      ideInterface((IDEInterface *) 0),
      mouseEmulationEnabled(false),
      prvB7PortState(0x00),
      mouseTimer(0U),
      mouseData(0U),
      mouseDeltaX(0),
      mouseDeltaY(0),
      mouseButtonState(0x00),
      mouseWheelDelta(0x00)
#ifdef ENABLE_A02_2DFX
      , a02Device(TWODFX_EMU_ENTERPRISE), a02DemoStatePresent(false)
#endif
#ifdef ENABLE_RESID
      , sid((SID *) 0),
      sidEnabled(false),
      sidModel(0),
      sidAddressRegister(0x00),
      sidOutputAccumulator(0),
      sidVolumeL(1039),
      sidVolumeR(1039)
#endif
#ifdef ENABLE_MIDI_PORT
      , midiBufferReadPos(0),
      midiBufferWritePos(0),
      midiDevFlags(0xFF),
      midiSavedStatus(0x00),
      midiAllowSystemMessages(false)
#endif
  {
#ifdef ENABLE_SDEXT
    sdRTCClockRegistered = false;
#endif
#ifdef ENABLE_SDEXT
    memory.setSDExtPtr(&sdext);
#endif
    for (size_t i = 0; i < (sizeof(callbacks) / sizeof(Ep128VMCallback)); i++) {
      callbacks[i].func = (void (*)(void *)) 0;
      callbacks[i].userData = (void *) 0;
      callbacks[i].nxt = (Ep128VMCallback *) 0;
    }
    for (size_t i = 0; i < 5; ++i)
      rewindAuxMediaMounted[i] = false;
    for (size_t i = 0; i < 4; i++) {
      pageTable[i] = 0x00;
      spectrumEmulatorIOPorts[i] = 0xFF;
      externalDACIOPorts[i] = 0x00;
    }
    updateTimingParameters();
    // register I/O callbacks
    ioPorts.setReadCallback(0xA0, 0xBF, &davePortReadCallback, this, 0xA0);
    ioPorts.setWriteCallback(0xA0, 0xBF, &davePortWriteCallback, this, 0xA0);
    ioPorts.setDebugReadCallback(0xB0, 0xB6, &davePortReadCallback, this, 0xA0);
    ioPorts.setWriteCallback(0xB7, 0xB7, &mouseRTSWriteCallback, this, 0xA0);
    for (uint16_t i = 0x80; i <= 0x8F; i++) {
      ioPorts.setReadCallback(i, i, &nickPortReadCallback, this, (i & 0x8C));
      ioPorts.setWriteCallback(i, i, &nickPortWriteCallback, this, (i & 0x8C));
      ioPorts.setDebugReadCallback(i, i, &nickPortDebugReadCallback,
                                   this, (i & 0x8C));
    }
    // set up initial memory (segments 0xFC to 0xFF are always present)
    memory.loadSegment(0xFC, false, (uint8_t *) 0, 0);
    memory.loadSegment(0xFD, false, (uint8_t *) 0, 0);
    memory.loadSegment(0xFE, false, (uint8_t *) 0, 0);
    memory.loadSegment(0xFF, false, (uint8_t *) 0, 0);
    // hack to get some programs using interrupt mode 2 working
    z80.setVectorBase(0xFF);
    // use NICK colormap
    Ep128Emu::VideoDisplay::DisplayParameters
        dp(display.getDisplayParameters());
    dp.indexToRGBFunc = &Nick::convertPixelToRGB;
    display.setDisplayParameters(dp);
    setAudioConverterSampleRate(float(long(daveFrequency)));
    wd177x.setIsWD1773(false);
    ideInterface = new IDEInterface();
    for (uint16_t i = 0x0010; i <= 0x001F; i++) {
      ioPorts.setReadCallback(i, i, &exdosPortReadCallback, this, i & 0x14);
      ioPorts.setWriteCallback(i, i, &exdosPortWriteCallback, this, i & 0x14);
      ioPorts.setDebugReadCallback(i, i,
                                   &exdosPortDebugReadCallback, this, i & 0x14);
    }
    ioPorts.setReadCallback(0x40, 0x43,
                            &spectrumEmulatorIOReadCallback, this, 0x00);
    ioPorts.setDebugReadCallback(0x40, 0x43,
                                 &spectrumEmulatorIOReadCallback, this, 0x00);
    ioPorts.setWriteCallback(0x44, 0x44,
                             &spectrumEmulatorIOWriteCallback, this, 0x00);
    ioPorts.setReadCallback(0xFE, 0xFE,
                            &spectrumEmulatorIOReadCallback, this, 0x00);
    ioPorts.setWriteCallback(0xFE, 0xFE,
                             &spectrumEmulatorIOWriteCallback, this, 0x00);
    ioPorts.setReadCallback(0xF0, 0xF3,
                            &externalDACIOReadCallback, this, 0xF0);
    ioPorts.setWriteCallback(0xF0, 0xF3,
                             &externalDACIOWriteCallback, this, 0xF0);
#ifdef ENABLE_MIDI_PORT
    ioPorts.setReadCallback(0xF6, 0xF7, &midiPortReadCallback, this, 0xF6);
    ioPorts.setDebugReadCallback(0xF6, 0xF7,
                                 &midiPortDebugReadCallback, this, 0xF6);
    ioPorts.setWriteCallback(0xF6, 0xF7, &midiPortWriteCallback, this, 0xF6);
#endif
#ifdef ENABLE_A02_2DFX
    ioPorts.setReadCallback(0xF8, 0xF9, &a02PortReadCallback, this, 0x00);
    ioPorts.setDebugReadCallback(0xF8, 0xF9,
                                 &a02PortDebugReadCallback, this, 0x00);
    ioPorts.setWriteCallback(0xF8, 0xF9, &a02PortWriteCallback, this, 0x00);
#endif
    ioPorts.setReadCallback(0x7E, 0x7F, &cmosMemoryIOReadCallback, this, 0x7E);
    ioPorts.setDebugReadCallback(0x7E, 0x7F,
                                 &cmosMemoryIOReadCallback, this, 0x7E);
    ioPorts.setWriteCallback(0x7E, 0x7F,
                             &cmosMemoryIOWriteCallback, this, 0x7E);
    ioPorts.setReadCallback(0xEC, 0xEF, &ideDriveIOReadCallback, this, 0xEC);
    ioPorts.setDebugReadCallback(0xEC, 0xEF,
                                 &ideDriveIOReadCallback, this, 0xEC);
    ioPorts.setWriteCallback(0xEC, 0xEF, &ideDriveIOWriteCallback, this, 0xEC);
#ifdef ENABLE_RESID
    ioPorts.setReadCallback(0x0E, 0x0F, &sidPortReadCallback, this, 0x08);
    ioPorts.setWriteCallback(0x0E, 0x0F, &sidPortWriteCallback, this, 0x08);
    ioPorts.setDebugReadCallback(0x0E, 0x0F,
                                 &sidPortDebugReadCallback, this, 0x08);
#endif
    // Initialize the separate virtual battery before the first cold reset.
    std::memset(cmosBattery,0,sizeof(cmosBattery));
    cmosBattery[63]=0xFF;
    std::memset(cmosBatteryDirty,0,sizeof(cmosBatteryDirty));
    // reset
    this->reset(true);
  }

  Ep128VM::~Ep128VM()
  {
    saveCMOSBattery();
#ifndef EP128EMU_LIBRETRO_CORE
    // Forced teardown cannot cancel process shutdown. Final drive
    // writeback failure is logged by the nonthrowing drive destructor.
    try { disableCbmMFT(); }
    catch (...) {
      setCbmIECClock(false);
      cbmIEC.reset();
    }
#endif
    if (videoCapture) {
      delete videoCapture;
      videoCapture = (Ep128Emu::VideoCapture *) 0;
    }
    try {
      // FIXME: cannot handle errors here
      stopDemo();
    }
    catch (...) {
    }
    delete ideInterface;
  }

#ifdef ENABLE_SDEXT
  void Ep128VM::sdRTCClockCallback(void *userData)
  {
    Ep128VM& vm=*reinterpret_cast<Ep128VM *>(userData);
    vm.sdext.tickRTC(unsigned(vm.nickFrequency));
  }
#endif

  void Ep128VM::run(size_t microseconds)
  {
#ifndef EP128EMU_LIBRETRO_CORE
    if (cbmIEC && cbmIEC->diskWritebackFailed())
      throw Ep128Emu::Exception("CBM-MFT: D64 write/sync failed; restore access and retry");
#endif
    serviceDemoSeries();
    if (isRecordingDemo || isPlayingDemo || demoRecordPendingFile ||
        seriesRecording || seriesPlayback || rewindRestoreMode ||
        rewindRenderMode || snapshotLoadFlag)
      cancelBasicHostSpeed();
    if (demoPartEnded)
      return; // the caller must acknowledge the boundary before guest I/O
    // Start only between VM slices, outside the Z80 FILE: trap.
    if (!rewindRestoreMode && !rewindRenderMode &&
        demoRecordPendingFile && !z80.hasOpenFiles()) {
      Ep128Emu::File *f = demoRecordPendingFile;
      demoRecordPendingFile = (Ep128Emu::File *) 0;
      try {
        startDemoRecording(*f);
      }
      catch (...) {
        demoFile = (Ep128Emu::File *) 0;
        stopDemoRecording(false);
        demoBuffer.clear();
        f->resetForReuse();
        throw;
      }
    }
    const bool rtcDeterministic = isRecordingDemo || isPlayingDemo || rewindRestoreMode || rewindRenderMode;
    if(!rtcDeterministic && cmosBatteryPending && cmosBatteryFlushTimer.getRealTime() >= 0.5)
      saveCMOSBattery();
#ifdef ENABLE_SDEXT
    const bool rtcClock = sdext.getRTCActive() && rtcDeterministic;
    sdext.syncRTC(rtcDeterministic);
    sdext.flushRTCWhenDue();
    if (rtcClock != sdRTCClockRegistered) {
      setCallback(&sdRTCClockCallback, this, rtcClock);
      sdRTCClockRegistered=rtcClock;
    }
#endif
    Ep128Emu::VirtualMachine::run(microseconds);
    if (snapshotLoadFlag) {
      snapshotLoadFlag = false;
      // if just loaded a snapshot, and not playing a demo,
      // clear keyboard state
      if (!isPlayingDemo) {
        for (int i = 0; i < 128; i++)
          dave.setKeyboardState(i, 0);
      }
    }
    bool    newTapeCallbackFlag =
        (haveTape() && getIsTapeMotorOn() && getTapeButtonState() != 0);
    if (newTapeCallbackFlag != tapeCallbackFlag) {
      tapeCallbackFlag = newTapeCallbackFlag;
      if (!tapeCallbackFlag) {
        tapeSpinUpSamplesRemaining = 0U;
        dave.setTapeInput(0, 0);
      }
      else if (!tapeSpinUpRewindRestored && !tapeSpinUpRemoteArmed &&
               getTapeButtonState() == 1) {
        // Count emulated source samples, not host real time: the tape stays
        // at exactly the same position until the motor has spun up.
        tapeSpinUpSamplesRemaining =
            uint32_t((uint64_t(getTapeSampleRate()) *
                      uint64_t(tapeMotorSpinUpDelayMs) + 999U) / 1000U);
      }
      setCallback(&tapeCallback, this, tapeCallbackFlag);
    }
    tapeSpinUpRewindRestored = false;
    tapeSpinUpRemoteArmed = false;
    {
      int64_t tmp =
          int64_t(nickCyclesRemainingL) | (int64_t(nickCyclesRemainingH) << 32);
      tmp += ((int64_t(microseconds) << 26) * int64_t(nickFrequency)
              / int64_t(15625));        // 10^6 / 2^6
      nickCyclesRemainingL = uint32_t(tmp & 0xFFFFFFFFLL);
      nickCyclesRemainingH = int32_t(uint32_t(uint64_t(tmp) >> 32));
    }
    if (EP128EMU_UNLIKELY(nickCyclesRemainingH < 1))
      return;
    do {
      Ep128VMCallback   *p = firstCallback;
      while (p) {
        Ep128VMCallback *nxt = p->nxt;
        p->func(p->userData);
        if (demoPartEnded) break;
        p = nxt;
      }
      if (demoPartEnded) break;
      daveCyclesRemaining += daveCyclesPerNickCycle;
      if (daveCyclesRemaining >= 0L) {
        do {
          daveCyclesRemaining -= (int64_t(1) << 32);
          soundOutputSignal = dave.runOneCycle();
          // Host audio represents the external stereo output, not the
          // internal speaker controlled by NICK port 80h bit 7.
          sendAudioOutput(mixMechanicalSound(soundOutputSignal + externalDACOutput));
        } while (EP128EMU_UNLIKELY(daveCyclesRemaining >= 0L));
      }
      cpuCyclesRemaining += cpuCyclesPerNickCycle;
      while (cpuCyclesRemaining >= 0L) {
        z80.executeInstruction();
        if (demoPartEnded) break;
      }
      if (demoPartEnded) break;
      nick.runOneSlot();
    } while (EP128EMU_EXPECT(--nickCyclesRemainingH > 0));
#ifndef EP128EMU_LIBRETRO_CORE
    // Retire only at a safe slice boundary, never within traversal
    // of the callback chain. Port events rearm before the next slot.
    if (cbmIECClockRegistered && cbmIEC && !cbmIEC->needsClock())
      setCbmIECClock(false);
    if (cbmIEC && cbmIEC->diskWritebackFailed())
      throw Ep128Emu::Exception("CBM-MFT: D64 write/sync failed; restore access and retry");
    // Once per ordinary VM slice, never per Z80 T-state or NICK slot.
    if (cbmQuickLoadState == Ep128EmuCbmQuickLoad::Running)
      advanceCbmQuickLoad(microseconds);
    if (cbmNativeSelectUnit)
      advanceCbmNativeSelect(microseconds);
#endif
    if (defaultDeviceCommandKind)
      advanceDefaultDeviceCommand(microseconds);
    serviceDemoSeries();
  }

  void Ep128VM::reset(bool isColdReset)
  {
    cancelBasicHostSpeed();
    for (int n = 0; n < 4; ++n)
      if (!syncFloppyDisk(n))
        throw Ep128Emu::Exception("FDD: write/sync failed; reset cancelled; retry");
#ifndef EP128EMU_LIBRETRO_CORE
    syncCbmMFTDisk();
    cancelCbmMFTQuickLoad();
    // EXOS discards RAM extensions on cold boot. Release the live IEC
    // owner too, rather than leaving B5/B6/B7 owned by an unloaded driver.
    // Warm reset (including the verified quick-load reset) retains it.
    if (isColdReset && cbmIEC) {
      disableCbmMFT();
      ++cbmColdResetEpoch;
    }
#endif
    stopDemoPlayback();         // TODO: should be recorded as an event ?
    stopDemoRecording(false);
    // EXOS loses its live FILE: channel table across CPU reset. Do not keep
    // host FILE* cursors from the old program, or rewind will remain disabled
    // despite the guest no longer owning those channels.
    if (z80.hasOpenFiles()) {
      z80.closeAllFiles();
      ++rewindHostIOEpoch;
    }
    if (isColdReset && issue7ClockEnabled)
      changeCPUClock(issue7Frequency(configuredCPUFrequency));
    z80.reset();
    ioPorts.reset();
#ifdef ENABLE_A02_2DFX
    a02Device.reset();
    a02DemoStatePresent = false;
#endif
    for (uint16_t i = 0x00A0; i <= 0x00BF; i++)
      ioPorts.writeDebug(i, 0x00);
    dave.reset(isColdReset);
#ifndef EP128EMU_LIBRETRO_CORE
    if (cbmIEC) {
      cbmIEC->setReset(true);
      cbmIEC->setReset(false);
      cbmIEC->setAttention(false);
      cbmIEC->setHostLines(true, true);
      wakeCbmIECClock();
      ++rewindHostIOEpoch;
    }
#endif
    setMemoryWaitTiming();
    remoteControlState = 0x00;
    cancelPendingTapeRelayRelease();
    tapeRelayEngagementCount = 0U;
    tapeQuietRelaySound.clear();
    tapeRelaySoundArmed = true;
    // Host printer FIFO is an external output stream, not guest RAM.
    // Preserve undrained output across reset, but reset physical latch pins.
    printerDataLatch = 0x00;
    printerStrobeActive = false;
    setTapeMotorState(false);
    tapeSpinUpSamplesRemaining = 0U;
    tapeSpinUpRewindRestored = false;
    tapeSpinUpRemoteArmed = false;
    resetFloppyDrives(isColdReset);
    ideInterface->reset(int(isColdReset) + 1);
    ioPorts.writeDebug(0x44, 0x00);     // disable Spectrum emulator
    for (int i = 0; i < 4; i++) {
      spectrumEmulatorIOPorts[i] = 0xFF;
      // reset external DAC
      ioPorts.writeDebug(uint16_t(0xF0 + i), 0x00);
    }
    externalDACOutput = 0U;
    cmosMemoryRegisterSelect = 0xFF;
    if (isColdReset) {
      nick.randomizeRegisters();
      resetCMOSMemory();
      writeMemory(0x003FFFF8U, 0x00, false);
      writeMemory(0x003FFFF9U, 0x00, false);
      for (uint32_t i = 0x003FF200U; i <= 0x003FF2FFU; i++)
        writeMemory(i, 0xFF, false);
    }
    dave.setMouseInput(0xFF);
    mouseEmulationEnabled = false;
    prvB7PortState = 0x00;
    mouseTimer = 0U;
    mouseData = 0ULL;
    mouseDeltaX = 0;
    mouseDeltaY = 0;
    mouseButtonState = 0x00;
    mouseWheelDelta = 0x00;
#ifdef ENABLE_SDEXT
    sdext.reset(int(isColdReset));
#endif
#ifdef ENABLE_RESID
    if (isColdReset)
      sidAddressRegister = 0x00;
    if (sid) {
      if (sidEnabled) {
        setCallback(&sidCallback, this, false);
        sidEnabled = false;
      }
      sid->reset();
    }
#endif
#ifdef ENABLE_MIDI_PORT
    midiBufferMutex.lock();
    midiBufferReadPos = 0;
    midiBufferWritePos = 0;
    midiSavedStatus = 0x00;
    midiInputDecoder.reset();
    midiBufferMutex.unlock();
#endif
  }

#ifdef ENABLE_RESID

  void Ep128VM::setSIDConfiguration(int n, int model,
                                    double volumeL, double volumeR)
  {
    if (n != 3)
      return;
    if (model <= 0 || model > 2) {
      if (sidEnabled) {
        setCallback(&sidCallback, this, false);
        sidEnabled = false;
      }
      model = 0;
    }
    else if (!sid) {
      sid = new SID(sidOutputAccumulator);
    }
    if (bool(model) != bool(sidModel) && sid)
      sid->reset();
    sidModel = uint8_t(model);
    if (model)
      sid->set_chip_model(model == 1 ? MOS6581 : MOS8580);
    sidVolumeL = int32_t(volumeL * 1039.75);
    sidVolumeR = int32_t(volumeR * 1039.75);
  }

#endif

#ifdef ENABLE_SPRITEEXT
  void Ep128VM::setSpriteExtConfiguration(int model)
  {
    // for Enterprise, there is only 2DFX or none
    if (model <= 0 || model == 1 || model > 2) {
/*      if (sidEnabled) {
        setCallback(&sidCallback, this, false);
        sidEnabled = false;*/
      }
      model = 0;
      spriteExtModel = (uint8_t) model;
  }
#endif

  void Ep128VM::setCPUFrequency(size_t freq_)
  {
    // Preserve the host configuration range. The programmable board has
    // its own 0.5..25.4 MHz range independent of that setting.
    size_t freq = std::max<size_t>(2000000, std::min<size_t>(250000000, freq_));
    if (issue7ClockEnabled && configuredCPUFrequency == freq)
      return; // unrelated config applies must not reset a guest clock change
    configuredCPUFrequency = freq;
    if (issue7ClockEnabled) freq = issue7Frequency(freq);
    int waitCycleCnt_ = (freq > 5000000 ? 2 : 1);
    if (cpuFrequency != freq || waitCycleCnt != waitCycleCnt_) {
      cpuFrequency = freq;
      waitCycleCnt = waitCycleCnt_;
      updateTimingParameters();
    }
  }

  void Ep128VM::setVideoFrequency(size_t freq_)
  {
    size_t  freq;
    // allow refresh rates in the range 10 Hz to 100 Hz
    freq = (freq_ > 178125 ? (freq_ < 1781250 ? freq_ : 1781250) : 178125);
    // calculate 5/16 NICK cycles + 8.271 ns in picoseconds
    int     videoMemoryLatency_ =
        int(((int64_t(1220703125L) << 8) + int64_t(freq >> 1))  // 10^12 * 5/16
            / int32_t(freq))
        + 8271;
    int     videoMemoryLatency_M1_ = videoMemoryLatency_ - 3866;
    int     videoMemoryLatency_IO_ = videoMemoryLatency_ + 3473;
    if (nickFrequency != freq ||
        videoMemoryLatency != videoMemoryLatency_ ||
        videoMemoryLatency_M1 != videoMemoryLatency_M1_ ||
        videoMemoryLatency_IO != videoMemoryLatency_IO_) {
      nickFrequency = freq;
      videoMemoryLatency = videoMemoryLatency_;
      videoMemoryLatency_M1 = videoMemoryLatency_M1_;
      videoMemoryLatency_IO = videoMemoryLatency_IO_;
      updateTimingParameters();
    }
  }

  void Ep128VM::setSoundClockFrequency(size_t freq_)
  {
    size_t  freq;
    freq = (freq_ > 250000 ? (freq_ < 1250000 ? freq_ : 1250000) : 250000);
    if (daveFrequency != freq) {
      daveFrequency = freq;
      updateTimingParameters();
      setAudioConverterSampleRate(float(long(daveFrequency)));
    }
  }

  void Ep128VM::setEnableMemoryTimingEmulation(bool isEnabled)
  {
    if (memoryTimingEnabled != isEnabled) {
      stopDemoPlayback();       // changing configuration implies stopping
      stopDemoRecording(false); // any demo playback or recording
      memoryTimingEnabled = isEnabled;
    }
  }

  void Ep128VM::setKeyboardState(int keyCode, bool isPressed)
  {
    // Physical input cancels a menu-driven sequence, not vice versa.
    // A queued modifier press can arrive after the host shortcut request;
    // while waiting for release, allow modifiers and all key-up events.
    const int key = keyCode & 0x7F;
    const bool modifier = key == 0x07 || key == 0x45 ||
                          key == 0x0F || key == 0x3F;
    const bool waitingForRelease =
        defaultDeviceCommandKind && !defaultDeviceCommandStarted &&
        (!isPressed || modifier);
#ifndef EP128EMU_LIBRETRO_CORE
    if (!waitingForRelease) {
      cancelHostKeyboardSequence();
      if (isPressed)
        cancelCbmMFTQuickLoad();
    }
#endif
    if (!isPlayingDemo)
      dave.setKeyboardState(keyCode, int(isPressed));
    if (isRecordingDemo) {
      if (haveTape() && getIsTapeMotorOn() && getTapeButtonState() != 0) {
        stopDemoRecording(false);
        return;
      }
      demoBuffer.writeUIntVLen(demoTimeCnt);
      demoTimeCnt = 0U;
      demoBuffer.writeByte(isPressed ? 0x01 : 0x02);
      demoBuffer.writeByte(0x01);
      demoBuffer.writeByte(uint8_t(keyCode & 0x7F));
    }
  }

  void Ep128VM::setMouseState(int8_t dX, int8_t dY,
                              uint8_t buttonState, uint8_t mouseWheelEvents)
  {
#ifndef EP128EMU_LIBRETRO_CORE
    if (cbmIEC) return;
#endif
    if (EP128EMU_UNLIKELY(isRecordingDemo | isPlayingDemo)) {
      if (isPlayingDemo)
        return;
      if (EP128EMU_UNLIKELY(haveTape() && getIsTapeMotorOn() &&
                            getTapeButtonState() != 0)) {
        stopDemoRecording(false);
      }
      else if (mouseEmulationEnabled) {
        demoBuffer.writeUIntVLen(demoTimeCnt);
        demoTimeCnt = 0U;
        demoBuffer.writeByte(0x03);     // event type (mouse)
        demoBuffer.writeByte(0x04);     // number of data bytes
        demoBuffer.writeByte(uint8_t(dX));
        demoBuffer.writeByte(uint8_t(dY));
        demoBuffer.writeByte(buttonState);
        demoBuffer.writeByte(mouseWheelEvents);
      }
    }
    int     dX_ = int(dX) + int(mouseDeltaX);
    int     dY_ = int(dY) + int(mouseDeltaY);
    mouseDeltaX = int8_t(dX_ > -128 ? (dX_ < 127 ? dX_ : 127) : -128);
    mouseDeltaY = int8_t(dY_ > -128 ? (dY_ < 127 ? dY_ : 127) : -128);
    mouseButtonState = buttonState;
    if (!(mouseTimer | (buttonState & 0x03)))
      dave.setMouseInput(0xFF);
    if (mouseWheelEvents) {
      if (mouseWheelEvents & 0x01)      // up
        mouseWheelDelta = (mouseWheelDelta + 1) & 0xFF;
      if (mouseWheelEvents & 0x02)      // down
        mouseWheelDelta = (mouseWheelDelta - 1) & 0xFF;
      if (((mouseWheelDelta + 0x10) & 0xFF) >= 0x20)    // overflow
        mouseWheelDelta = ((mouseWheelDelta & 0x80) ? 0xF8 : 0x07);
    }
  }

  void Ep128VM::getVMStatus(VMStatus& vmStatus_)
  {
    vmStatus_.issue7ClockValue = getIssue7ClockValue();
    vmStatus_.turboExdosEnabled = getTurboExdosEnabled();
    vmStatus_.cbmDriveLEDState = 0U;
#ifndef EP128EMU_LIBRETRO_CORE
    if (cbmIEC)
      for (unsigned unit=8;unit<=11;++unit)
        if (cbmIEC->driveEnabled(unit))
          vmStatus_.cbmDriveLEDState |= uint8_t((2U | (cbmIEC->ledState(unit)&1U)) << (2*(unit-8)));
#endif
    vmStatus_.cbmColdResetEpoch = cbmColdResetEpoch;
    vmStatus_.cbmQuickLoadGeneration = cbmQuickLoadGeneration;
    vmStatus_.cbmQuickLoadState = cbmQuickLoadState;
    vmStatus_.tapeReadOnly = getIsTapeReadOnly();
    vmStatus_.tapePosition = getTapePosition();
    vmStatus_.tapeLength = getTapeLength();
    vmStatus_.tapeSampleRate = getTapeSampleRate();
    vmStatus_.tapeSampleSize = getTapeSampleSize();
    uint32_t  n = 0U;
    for (int i = 3; i >= 0; i--) {
      n = n << 8;
      n |= uint32_t(floppyDrives[i].getLEDState());
    }
#ifdef ENABLE_SDEXT
    n = n | sdext.getLEDState();
#endif
    vmStatus_.floppyDriveLEDState = n | ideInterface->getLEDState();
    vmStatus_.tapeRemoteState = remoteControlState & 0x03U;
    vmStatus_.tapeMechanicalEngagementCount = tapeRelayEngagementCount;
    vmStatus_.tapeMotorClickCount = tapeMotorClickCount;
    vmStatus_.videoCaptureDurationSeconds =
        (videoCapture ? videoCapture->getRecordedDurationSeconds() : 0.0);
    vmStatus_.isPlayingDemo = isPlayingDemo;
    if (demoFile != (Ep128Emu::File *) 0 && !isRecordingDemo)
      stopDemoRecording(true);
    vmStatus_.isRecordingDemo = isRecordingDemo;
  }

  void Ep128VM::openVideoCapture(
      int frameRate_,
      bool yuvFormat_,
      void (*errorCallback_)(void *userData, const char *msg),
      void (*fileNameCallback_)(void *userData, std::string& fileName),
      void *userData_,
      bool preserveAllVideoFrames_)
  {
    if (!videoCapture) {
      if (yuvFormat_) {
        videoCapture = new Ep128Emu::VideoCapture_YV12(&Nick::convertPixelToRGB,
                                                       frameRate_);
      }
      else {
        videoCapture = new Ep128Emu::VideoCapture_RLE8(&Nick::convertPixelToRGB,
                                                       frameRate_, preserveAllVideoFrames_);
      }
      videoCapture->setClockFrequency(nickFrequency);
      setCallback(&videoCaptureCallback, this, true);
    }
    videoCapture->setErrorCallback(errorCallback_, userData_);
    videoCapture->setFileNameCallback(fileNameCallback_, userData_);
  }

  void Ep128VM::setVideoCaptureFile(const std::string& fileName_)
  {
    if (!videoCapture) {
      throw Ep128Emu::Exception("internal error: "
                                "video capture object does not exist");
    }
    videoCapture->openFile(fileName_.c_str());
  }

  void Ep128VM::closeVideoCapture()
  {
    if (videoCapture) {
      setCallback(&videoCaptureCallback, this, false);
      delete videoCapture;
      videoCapture = (Ep128Emu::VideoCapture *) 0;
    }
  }

#ifdef ENABLE_MIDI_PORT
  void Ep128VM::midiInReceiveEvent(int32_t evt)
  {
    midiBufferMutex.lock();
    uint8_t bytesBuffered = (midiBufferWritePos - midiBufferReadPos) & 0xFF;
    if (midiAllowSystemMessages) {
      // The input FIFO has 255 usable bytes. Do not enqueue a partial
      // short message or packet when there is insufficient free space.
      uint8_t bytes[4];
      size_t n = midiInputDecoder.decode(uint32_t(evt), bytes);
      if (n <= (255U - bytesBuffered)) {
        for (size_t i = 0; i < n; i++) {
          midiBuffer[midiBufferWritePos] = bytes[i];
          midiBufferWritePos = (midiBufferWritePos + 1) & 0xFF;
        }
      }
      else {
        midiInputDecoder.fifoOverflow();
      }
      midiBufferMutex.unlock();
      return;
    }
    // Legacy filtering/packing below is unchanged.
    if ((evt & 0xF8) < 0x80 || (evt & 0xF8) == 0xF0) {
      midiBufferMutex.unlock();
      return;
    }
    switch (evt & 0xF0) {
    case 0x80:                          // note off
    case 0x90:                          // note on
    case 0xA0:                          // poly aftertouch
    case 0xB0:                          // control change
    case 0xE0:                          // pitch bend
      if (bytesBuffered <= 252) {
        midiBuffer[midiBufferWritePos] = uint8_t(evt & 0xFF);
        midiBufferWritePos = (midiBufferWritePos + 1) & 0xFF;
        midiBuffer[midiBufferWritePos] = uint8_t((evt >> 8) & 0xFF);
        midiBufferWritePos = (midiBufferWritePos + 1) & 0xFF;
        midiBuffer[midiBufferWritePos] = uint8_t((evt >> 16) & 0xFF);
        midiBufferWritePos = (midiBufferWritePos + 1) & 0xFF;
      }
      break;
    case 0xC0:                          // program change
    case 0xD0:                          // channel aftertouch
      if (bytesBuffered <= 253) {
        midiBuffer[midiBufferWritePos] = uint8_t(evt & 0xFF);
        midiBufferWritePos = (midiBufferWritePos + 1) & 0xFF;
        midiBuffer[midiBufferWritePos] = uint8_t((evt >> 8) & 0xFF);
        midiBufferWritePos = (midiBufferWritePos + 1) & 0xFF;
      }
      break;
    default:                            // system messages (0xF8-0xFE only)
      if (evt >= 0xF8 && evt < 0xFF && bytesBuffered <= 254) {
        midiBuffer[midiBufferWritePos] = uint8_t(evt & 0xFF);
        midiBufferWritePos = (midiBufferWritePos + 1) & 0xFF;
      }
      break;
    }
    midiBufferMutex.unlock();
  }

  int32_t Ep128VM::midiOutSendEvent()
  {
    int32_t evt = -1;
    midiBufferMutex.lock();
    uint8_t bytesBuffered = (midiBufferWritePos - midiBufferReadPos) & 0xFF;
    if (bytesBuffered > 0) {
      uint8_t st = midiBuffer[midiBufferReadPos];
      uint8_t d1 = 0x00;
      uint8_t d2 = 0x00;
      bool    stFlag = false;
      if (st < 0x80 && midiSavedStatus >= 0x80) {
        d1 = st;
        st = midiSavedStatus;
        stFlag = true;
      }
      else {
        bytesBuffered--;
      }
      if (bytesBuffered >= (st < 0x80 || st >= 0xF0 ?
                            0 : (st < 0xC0 || st >= 0xE0 ? 2 : 1))) {
        midiBufferReadPos = (midiBufferReadPos + 1) & 0xFF;
        if (st >= 0x80 && (st < 0xF0 || (st >= 0xF8 && st < 0xFF))) {
          if (st < 0xF0) {
            midiSavedStatus = st;
            if (!stFlag) {
              d1 = midiBuffer[midiBufferReadPos];
              if (d1 < 0x80)
                midiBufferReadPos = (midiBufferReadPos + 1) & 0xFF;
            }
            if (st < 0xC0 || st >= 0xE0) {
              d2 = midiBuffer[midiBufferReadPos];
              if (d2 < 0x80)
                midiBufferReadPos = (midiBufferReadPos + 1) & 0xFF;
            }
          }
          else {
            midiSavedStatus = 0x00;
          }
          if ((d1 | d2) < 0x80)
            evt = int32_t(st) | (int32_t(d1) << 8) | (int32_t(d2) << 16);
        }
      }
    }
    midiBufferMutex.unlock();
    return evt;
  }

  void Ep128VM::midiSetDeviceType(int t, bool allowSystemMessages)
  {
    uint8_t f = (t == 1 ? 0x7E : (t == 2 ? 0xBD : 0xFF));
    allowSystemMessages = (t == 1 && allowSystemMessages);
    midiBufferMutex.lock();
    if (f != midiDevFlags || midiAllowSystemMessages != allowSystemMessages) {
      midiBufferReadPos = 0;
      midiBufferWritePos = 0;
      midiDevFlags = f;
      midiSavedStatus = 0x00;
      midiAllowSystemMessages = allowSystemMessages;
      midiInputDecoder.reset();
    }
    midiBufferMutex.unlock();
  }

  void Ep128VM::midiInputStreamReset()
  {
    midiBufferMutex.lock();
    if (midiAllowSystemMessages) {
      // PortMidi discards its pending events after overflow. Reset the
      // guest input stream as well; never resume with an orphaned packet.
      midiBufferReadPos = 0;
      midiBufferWritePos = 0;
      midiInputDecoder.reset();
    }
    midiBufferMutex.unlock();
  }
#endif  // ENABLE_MIDI_PORT

  void Ep128VM::setDiskImageFile(int n, const std::string& fileName_,
                                 int nTracks_, int nSides_,
                                 int nSectorsPerTrack_, int bytesPerSector_)
  {
#ifndef ENABLE_SDEXT
    if (n < 0 || n > 7)
#else
    if (n < 0 || n > 8)
#endif
      throw Ep128Emu::Exception("invalid disk drive number");
    // Mount and eject change external host I/O ownership. Old snapshots
    // must not become rewindable simply because the medium was removed.
    ++rewindHostIOEpoch;
    if (n < 4) {
      // A host media ownership change also invalidates cosmetic motor tails.
      floppyStepSound.clear();
      if (&(wd177x.getFloppyDrive()) == &(floppyDrives[n])) {
        wd177x.setFloppyDrive((Ep128Emu::FloppyDrive *) 0);
        wd177x.setFloppyDrive(&(floppyDrives[n]));
        syncFdcTimingCallback();
      }
      // Explicit .SDD/.TRD images are raw foreign media, not EXDOS FAT.
      // Inspect extension AND exact size: 640 KiB is ambiguous otherwise.
      // Always mount read-only; native CHS side-major only for SpeccyDOS.
      const Ep128Emu::C09DiskMedia media=
          Ep128Emu::inspectC09DiskMedia(fileName_);
      if (media.type==Ep128Emu::C09DiskMedia::Invalid)
        throw Ep128Emu::Exception(
            "EP raw ZX disk: invalid SDD/TRD image length or unavailable file");
      if (media.identified()) {
        floppyDrives[n].setDiskImageFile(fileName_,media.tracks,
                                         media.sides,media.sectors,
                                         media.bytesPerSector,media.sideMajor());
        floppyDrives[n].setUserWriteProtected(true);
      }
      else {
        floppyDrives[n].setDiskImageFile(fileName_,
                                         nTracks_,nSides_,nSectorsPerTrack_,
                                         bytesPerSector_);
      }
      syncFdcTimingCallback();
    }
#ifdef ENABLE_SDEXT
    else if (n >= 8) {
      stopDemo();
      sdext.openImage(fileName_.c_str());
      rewindAuxMediaMounted[4] = !fileName_.empty();
      return;
    }
#endif
    else {
      ideInterface->setImageFile(n & 3, fileName_.c_str());
      rewindAuxMediaMounted[n & 3] = !fileName_.empty();
    }
  }

  bool Ep128VM::syncFloppyDisk(int n)
  {
    return n < 0 || n >= 4 || floppyDrives[n].flushTrack();
  }

  uint32_t Ep128VM::getFloppyDriveLEDState()
  {
    uint32_t  n = 0U;
    for (int i = 3; i >= 0; i--) {
      n = n << 8;
      n |= uint32_t(floppyDrives[i].getLEDState());
    }
    if (haveTape() && getIsTapeMotorOn()) {
      //   0x00000080: tape red "LED" (input present)
      //   0x00000040: tape green "LED" (level present)
      n |= uint32_t(dave.getTapeInput());
    }
#ifdef ENABLE_SDEXT
    n = n | sdext.getLEDState();
#endif
    return (n | ideInterface->getLEDState());
  }

  void Ep128VM::setTapeFileName(const std::string& fileName)
  {
#ifndef EP128EMU_LIBRETRO_CORE
    if (cbmQuickLoadUsingTape) cancelCbmMFTQuickLoad();
#endif
    ++rewindHostIOEpoch;  // new host tape/cursor invalidates past and future
    Ep128Emu::VirtualMachine::setTapeFileName(fileName, 1, true);
    tapeQuietRelaySound.clear();
    cancelPendingTapeRelayRelease();
    setTapeMotorState(bool(remoteControlState));
    // The sound engagement counter belongs to the VM session, not to the
    // inserted tape. Clearing it mid-run makes the GUI read the next motor
    // event as a new first click; this is especially visible when the tape
    // is mounted after the guest has already switched REM ON.
    tapeRelaySoundArmed = (remoteControlState == 0U);
    if (haveTape()) {
      tapeSamplesPerNickCycle =
          (int64_t(getTapeSampleRate()) << 32) / int64_t(nickFrequency);
    }
    tapeSamplesRemaining = 0;
    tapeSpinUpSamplesRemaining = 0U;
    tapeSpinUpRewindRestored = false;
    tapeSpinUpRemoteArmed = false;
  }

  void Ep128VM::setTapeRelayReleaseDelayMs(uint32_t ms)
  {
    if (ms > 200U) ms = 200U;  // bound experimental mechanical delay
    if (tapeRelayReleaseDelayMs == ms)
      return;
    cancelPendingTapeRelayRelease();
    tapeRelayReleaseDelayMs = ms;
    // Sound-event filter only: never modify the motor or tape timing.
    tapeRelaySoundArmed = (remoteControlState == 0U);
  }

  void Ep128VM::setTapeMotorSpinUpDelayMs(uint32_t ms)
  {
    if (ms > 1500U) ms = 1500U;
    if (tapeMotorSpinUpDelayMs != ms) {
      tapeMotorSpinUpDelayMs = ms;
      // Changing the option never restarts an already running tape.
      tapeSpinUpSamplesRemaining = 0U;
      tapeSpinUpRewindRestored = false;
      tapeSpinUpRemoteArmed = false;
    }
  }

  void Ep128VM::tapePlay()
  {
#ifndef EP128EMU_LIBRETRO_CORE
    if (cbmQuickLoadUsingTape) cancelCbmMFTQuickLoad();
#endif
    ++rewindHostIOEpoch;
    const bool wasStopped = (getTapeButtonState()==0);
    Ep128Emu::VirtualMachine::tapePlay();
    if (getTapeButtonState()!=0) tapeQuietRelaySound.clear();
    if (wasStopped && getTapeButtonState()!=0 && getIsTapeMotorOn() &&
        !getIsTapeMotorForcedOn() && !rewindRestoreMode && !rewindRenderMode &&
        !snapshotLoadFlag && !isPlayingDemo && !getIsTemporaryFastLoadActive())
      ++tapeMotorClickCount;
    if (haveTape() && getIsTapeMotorOn() && getTapeButtonState() != 0)
      stopDemo();
  }

  void Ep128VM::tapeRecord()
  {
#ifndef EP128EMU_LIBRETRO_CORE
    if (cbmQuickLoadUsingTape) cancelCbmMFTQuickLoad();
#endif
    ++rewindHostIOEpoch;
    const bool wasStopped = (getTapeButtonState()==0);
    Ep128Emu::VirtualMachine::tapeRecord();
    if (getTapeButtonState()!=0) tapeQuietRelaySound.clear();
    if (wasStopped && getTapeButtonState()!=0 && getIsTapeMotorOn() &&
        !getIsTapeMotorForcedOn() && !rewindRestoreMode && !rewindRenderMode &&
        !snapshotLoadFlag && !isPlayingDemo && !getIsTemporaryFastLoadActive())
      ++tapeMotorClickCount;
    // Do not discard live samples when recording starts during motor spin-up.

    tapeSpinUpSamplesRemaining = 0U;
    if (haveTape() && getIsTapeMotorOn() && getTapeButtonState() != 0)
      stopDemo();
  }

  void Ep128VM::tapeStop()
  {
#ifndef EP128EMU_LIBRETRO_CORE
    if (cbmQuickLoadUsingTape) cancelCbmMFTQuickLoad();
#endif
    ++rewindHostIOEpoch;
    Ep128Emu::VirtualMachine::tapeStop();
  }

  void Ep128VM::tapeSeek(double t)
  {
#ifndef EP128EMU_LIBRETRO_CORE
    if (cbmQuickLoadUsingTape) cancelCbmMFTQuickLoad();
#endif
    ++rewindHostIOEpoch;
    Ep128Emu::VirtualMachine::tapeSeek(t);
  }

  void Ep128VM::setBreakPoint(const Ep128Emu::BreakPoint& bp, bool isEnabled)
  {
    if (EP128EMU_UNLIKELY(!isEnabled)) {
      if (bp.isIO()) {
        ioPorts.setBreakPoint(bp.addr(), 0, false, false);
      }
      else if (bp.haveSegment()) {
        memory.setBreakPoint(bp.segment(), bp.addr(), 0,
                             false, false, false, false);
      }
      else {
        memory.setBreakPoint(bp.addr(), 0, false, false, false, false);
      }
    }
    else {
      if (bp.isIO()) {
        ioPorts.setBreakPoint(bp.addr(), bp.priority(),
                              bp.isRead(), bp.isWrite());
      }
      else if (bp.haveSegment()) {
        memory.setBreakPoint(bp.segment(), bp.addr(), bp.priority(),
                             bp.isRead(), bp.isWrite(), bp.isExecute(),
                             bp.isIgnore());
      }
      else {
        memory.setBreakPoint(bp.addr(), bp.priority(),
                             bp.isRead(), bp.isWrite(), bp.isExecute(),
                             bp.isIgnore());
      }
    }
  }

  void Ep128VM::clearBreakPoints()
  {
    memory.clearAllBreakPoints();
    ioPorts.clearBreakPoints();
  }

  void Ep128VM::setBreakPointPriorityThreshold(int n)
  {
    breakPointPriorityThreshold = uint8_t(n > 0 ? (n < 4 ? n : 4) : 0);
    if (!(singleStepMode == 1 || singleStepMode == 2)) {
      memory.setBreakPointPriorityThreshold(n);
      ioPorts.setBreakPointPriorityThreshold(n);
    }
  }

  void Ep128VM::setSingleStepMode(int mode_)
  {
    mode_ = ((mode_ >= 0 && mode_ <= 4) ? mode_ : 0);
    if (mode_ == int(singleStepMode))
      return;
    singleStepMode = uint8_t(mode_);
    singleStepModeNextAddr = int32_t(-1);
    {
      int     tmp = 4;
      if (mode_ == 0 || mode_ == 3)
        tmp = int(breakPointPriorityThreshold);
      memory.setBreakPointPriorityThreshold(tmp);
      ioPorts.setBreakPointPriorityThreshold(tmp);
    }
    if (mode_ != 2 && mode_ != 4)
      return;
    // "step over" or "step into" mode:
    uint16_t  nxtAddr = uint16_t(z80.getReg().PC.W.l);
    int       opNum = readMemory(nxtAddr, true);
    nxtAddr = (nxtAddr + 1) & 0xFFFF;
    if (opNum == 0xED) {
      opNum = 0xED00 | int(readMemory(nxtAddr, true));
      nxtAddr = (nxtAddr + 1) & 0xFFFF;
    }
    int     opType = 0;
    if (opNum == 0x10)
      opType = 0x11;                    // DJNZ
    else if ((opNum | 0x18) == 0x38)
      opType = 0x21;                    // conditional JR
    else if ((opNum | 0x38) == 0xFA || (opNum | 0x38) == 0xFC)
      opType = 0x32;                    // conditional JP or CALL
    else if (opNum == 0xCD)
      opType = 0x42;                    // CALL
    else if (opNum == 0xF7)
      opType = 0x51;                    // EXOS
    else if ((opNum | 0x38) == 0xFF)
      opType = 0x60;                    // RST
    else if (opNum == 0x76)
      opType = 0x70;                    // HLT
    else if ((opNum | 0x0B) == 0xEDBB)
      opType = 0x80;                    // LDIR etc.
    if (mode_ == 2) {                   // step over
      if (opType != 0) {
        singleStepModeNextAddr =
            int32_t((nxtAddr + uint16_t(opType & 0x0F)) & 0xFFFF);
      }
    }
    else {                              // step into, find target address
      if (opType == 0x21) {
        // relative jump
        uint16_t  tmp = readMemory(nxtAddr, true);
        if (tmp & 0x80)
          tmp = tmp | 0xFF00;
        singleStepModeNextAddr = int32_t((nxtAddr + 1 + tmp) & 0xFFFF);
      }
      else if (opType == 0x32) {
        // absolute jump
        uint16_t  tmp = readMemory(nxtAddr, true);
        nxtAddr = (nxtAddr + 1) & 0xFFFF;
        tmp = tmp | (uint16_t(readMemory(nxtAddr, true)) << 8);
        singleStepModeNextAddr = int32_t(tmp);
      }
    }
  }

  void Ep128VM::setSingleStepModeNextAddress(int32_t addr)
  {
    if ((singleStepMode != 2 && singleStepMode != 4) || addr < 0)
      addr = int32_t(-1);
    else
      addr &= int32_t(0xFFFF);
    singleStepModeNextAddr = addr;
  }

  uint8_t Ep128VM::getMemoryPage(int n) const
  {
    return memory.getPage(uint8_t(n & 3));
  }

  void * Ep128VM::getSegmentPtr(int n) const
  {
    if (memory.isSegmentRAM(uint8_t(n & 0xFF)))
      return memory.getSegmentPtr(uint8_t(n & 0xFF));
    return nullptr;
  }

  uint8_t Ep128VM::readMemory(uint32_t addr, bool isCPUAddress) const
  {
    if (isCPUAddress)
      addr = ((uint32_t(memory.getPage(uint8_t(addr >> 14) & uint8_t(3))) << 14)
              | (addr & uint32_t(0x3FFF)));
    else
      addr &= uint32_t(0x003FFFFF);
    return memory.readRaw(addr);
  }

  void Ep128VM::writeMemory(uint32_t addr, uint8_t value, bool isCPUAddress)
  {
    if (isRecordingDemo | isPlayingDemo) {
      stopDemoPlayback();
      stopDemoRecording(false);
    }
    if (isCPUAddress)
      addr = ((uint32_t(memory.getPage(uint8_t(addr >> 14) & uint8_t(3))) << 14)
              | (addr & uint32_t(0x3FFF)));
    else
      addr &= uint32_t(0x003FFFFF);
    memory.writeRaw(addr, value);
  }

  void Ep128VM::writeROM(uint32_t addr, uint8_t value)
  {
    cancelBasicHostSpeed();
    if (isRecordingDemo | isPlayingDemo) {
      stopDemoPlayback();
      stopDemoRecording(false);
    }
    memory.writeROM(addr & uint32_t(0x003FFFFF), value);
  }

  uint8_t Ep128VM::readIOPort(uint16_t addr) const
  {
    return ioPorts.readDebug(addr);
  }

  void Ep128VM::writeIOPort(uint16_t addr, uint8_t value)
  {
    if (isRecordingDemo | isPlayingDemo) {
      stopDemoPlayback();
      stopDemoRecording(false);
    }
    if ((addr & 0xF0) == 0x80)
      nick.writePort(addr, value);
    else
      ioPorts.writeDebug(addr, value);
  }

  uint16_t Ep128VM::getProgramCounter() const
  {
    return z80.getProgramCounter();
  }

  void Ep128VM::setProgramCounter(uint16_t addr)
  {
    if (addr != z80.getProgramCounter()) {
      if (isRecordingDemo | isPlayingDemo) {
        stopDemoPlayback();
        stopDemoRecording(false);
      }
      z80.setProgramCounter(addr);
    }
  }

  uint16_t Ep128VM::getStackPointer() const
  {
    return uint16_t(z80.getReg().SP.W);
  }

  void Ep128VM::listCPURegisters(std::string& buf) const
  {
    listZ80Registers(buf, z80);
  }

  void Ep128VM::listIORegisters(std::string& buf) const
  {
    static const uint8_t  ioPortTable_[] = {
      0x10, 0x11, 0x12, 0x13, 0x18, 0x40, 0x41, 0x42,
      0x43, 0x44, 0x80, 0x81, 0x82, 0x83, 0xA0, 0xA1,
      0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9,
      0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF, 0xB4, 0xB5,
      0xB6, 0xBF
    };
    unsigned int  tmpBuf[40];
    for (size_t i = 0; i < (sizeof(ioPortTable_) / sizeof(uint8_t)); i++)
      tmpBuf[i] = ioPorts.readDebug(ioPortTable_[i]);
    char    tmpBuf2[320];
    char    *bufp = &(tmpBuf2[0]);
    int     n;
    n = std::sprintf(bufp,
                     "Disk  WD: %02X(%02X) %02X %02X %02X  EXDOS: %02X(%02X)\n",
                     tmpBuf[0],
                     (unsigned int) ioPorts.getLastValueWritten(0x10),
                     tmpBuf[1], tmpBuf[2], tmpBuf[3], tmpBuf[4],
                     (unsigned int) ioPorts.getLastValueWritten(0x18));
    bufp = bufp + n;
    n = std::sprintf(bufp,
                     "ZX    40: %02X %02X %02X %02X  44: %02X\n",
                     tmpBuf[5], tmpBuf[6], tmpBuf[7], tmpBuf[8], tmpBuf[9]);
    bufp = bufp + n;
    n = std::sprintf(bufp,
                     "Nick  80: %02X %02X %02X %02X  Slot: %02X\n",
                     tmpBuf[10], tmpBuf[11], tmpBuf[12], tmpBuf[13],
                     (unsigned int) nick.getCurrentSlot());
    bufp = bufp + n;
    n = std::sprintf(bufp,
                     "Nick  LPB: %04X,%02X  LD1: %04X  LD2: %04X\n",
                     (unsigned int) nick.getLPBAddress(),
                     (unsigned int) nick.getLPBLine(),
                     (unsigned int) nick.getLD1Address(),
                     (unsigned int) nick.getLD2Address());
    bufp = bufp + n;
    n = std::sprintf(bufp,
                     "Dave  A0: %02X %02X %02X %02X  %02X %02X %02X %02X\n"
                     "Dave  A8: %02X %02X %02X %02X  %02X %02X %02X %02X\n",
                     tmpBuf[14], tmpBuf[15], tmpBuf[16], tmpBuf[17],
                     tmpBuf[18], tmpBuf[19], tmpBuf[20], tmpBuf[21],
                     tmpBuf[22], tmpBuf[23], tmpBuf[24], tmpBuf[25],
                     tmpBuf[26], tmpBuf[27], tmpBuf[28], tmpBuf[29]);
    bufp = bufp + n;
    n = std::sprintf(bufp,
                     "Dave  B4: %02X(%02X) %02X(%02X) %02X(%02X)  BF: %02X",
                     tmpBuf[30],
                     (unsigned int) ioPorts.getLastValueWritten(0xB4),
                     tmpBuf[31],
                     (unsigned int) ioPorts.getLastValueWritten(0xB5),
                     tmpBuf[32],
                     (unsigned int) ioPorts.getLastValueWritten(0xB6),
                     tmpBuf[33]);
    buf = &(tmpBuf2[0]);
  }

  uint32_t Ep128VM::disassembleInstruction(std::string& buf,
                                           uint32_t addr, bool isCPUAddress,
                                           int32_t offs) const
  {
    return Z80Disassembler::disassembleInstruction(buf, (*this),
                                                   addr, isCPUAddress, offs);
  }

  Z80_REGISTERS& Ep128VM::getZ80Registers()
  {
    if (isRecordingDemo | isPlayingDemo) {
      stopDemoPlayback();
      stopDemoRecording(false);
    }
    return z80.getReg();
  }

  const Z80_REGISTERS& Ep128VM::getZ80Registers() const
  {
    return z80.getReg();
  }

  void Ep128VM::getVideoPosition(int& xPos, int& yPos) const
  {
    xPos = nick.getCurrentSlot();
    yPos = ((nick.getLPBAddress() & 0xFFF0) << 4) | nick.getLPBLine();
  }

}       // namespace Ep128

