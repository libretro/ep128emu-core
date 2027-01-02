
// ep128emu -- portable Enterprise 128 emulator
// Copyright (C) 2003-2016 Istvan Varga <istvanv@users.sourceforge.net>
// https://sourceforge.net/projects/ep128emu/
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


// TODO: mem map

#include "ep128emu.hpp"
#include "tvcmem.hpp"

namespace TVC64 {

  void Memory::allocateSegment(uint8_t n, bool isROM)
  {
    if (n >= 0xFC && isROM)
      throw Ep128Emu::Exception("video memory cannot be ROM");
    if (n > 0x04 && n < 0xF8 &&
        !(isROM && (n == 5 || (n >= 0x10 && n <= 0x13) || (n >= 0x20 && n <= 0x23))) &&
        !(!isROM && n >= 0x68 && n < 0xF8 && tvc256))
      throw Ep128Emu::Exception("invalid segment number");
    if (segmentTable[n] == (uint8_t *) 0)
      segmentTable[n] = new uint8_t[16384];
    segmentROMTable[n] = isROM;
    setPaging(currentPaging);
  }

  void Memory::checkExecuteBreakPoint(uint16_t addr, uint8_t page,
                                      uint8_t value)
  {
    const uint8_t *tbl = breakPointTable;
    if (tbl != (uint8_t *) 0 &&
        tbl[addr] >= breakPointPriorityThreshold && (tbl[addr] & 36) == 4) {
      breakPointCallback(false, addr, value);
    }
    else {
      uint16_t  offs = addr & 0x3FFF;
      tbl = segmentBreakPointTable[pageTable[page >> 1]];
      if (tbl != (uint8_t *) 0 &&
          tbl[offs] >= breakPointPriorityThreshold && (tbl[offs] & 36) == 4) {
        breakPointCallback(false, addr, value);
      }
    }
  }

  void Memory::checkReadBreakPoint(uint16_t addr, uint8_t page, uint8_t value)
  {
    const uint8_t *tbl = breakPointTable;
    if (tbl != (uint8_t *) 0 &&
        tbl[addr] >= breakPointPriorityThreshold && (tbl[addr] & 1) != 0) {
      breakPointCallback(false, addr, value);
    }
    else {
      uint16_t  offs = addr & 0x3FFF;
      tbl = segmentBreakPointTable[pageTable[page >> 1]];
      if (tbl != (uint8_t *) 0 &&
          tbl[offs] >= breakPointPriorityThreshold && (tbl[offs] & 1) != 0) {
        breakPointCallback(false, addr, value);
      }
    }
  }

  void Memory::checkWriteBreakPoint(uint16_t addr, uint8_t page, uint8_t value)
  {
    const uint8_t *tbl = breakPointTable;
    if (tbl != (uint8_t *) 0 &&
        tbl[addr] >= breakPointPriorityThreshold && (tbl[addr] & 2) != 0) {
      breakPointCallback(true, addr, value);
    }
    else {
      uint16_t  offs = addr & 0x3FFF;
      tbl = segmentBreakPointTable[pageTable[page >> 1]];
      if (tbl != (uint8_t *) 0 &&
          tbl[offs] >= breakPointPriorityThreshold && (tbl[offs] & 2) != 0) {
        breakPointCallback(true, addr, value);
      }
    }
  }

  Memory::Memory()
    : segmentTable((uint8_t **) 0),
      segmentROMTable((bool *) 0),
      currentPaging(0x3F00),
      gameCardBank(7),
      totalRAMSegments(5),
      segment1IsExtension(false),
      breakPointTable((uint8_t *) 0),
      breakPointCnt(0),
      segmentBreakPointTable((uint8_t **) 0),
      segmentBreakPointCntTable((size_t *) 0),
      haveBreakPoints(false),
      breakPointPriorityThreshold(0),
      videoMemory((uint8_t *) 0),
      dummyMemory((uint8_t *) 0)
#ifdef ENABLE_SPRITEEXT
      ,
      spriteext_p2_reg(REG_MEMORY_P2_DEFAULT),
      spriteext_p3_reg(REG_MEMORY_P3_DEFAULT),
      psram_p2_reg(REG_MEMORY_MAP_8M_P2_LOW_DEFAULT),
      psram_p3_reg(REG_MEMORY_MAP_8M_P3_LOW_DEFAULT)
#endif // ENABLE_SPRITEEXT
  {
    for (int i = 0; i < 4; i++)
      pageTable[i] = 0x00;
    for (int i = 0; i < 8; i++) {
      pageAddressTableR[i] = (uint8_t *) 0;
      pageAddressTableW[i] = (uint8_t *) 0;
    }
    try {
      segmentTable = new uint8_t*[256];
      for (int i = 0; i < 256; i++)
        segmentTable[i] = (uint8_t *) 0;
      segmentROMTable = new bool[256];
      for (int i = 0; i < 256; i++)
        segmentROMTable[i] = true;
      segmentBreakPointTable = new uint8_t*[256];
      for (int i = 0; i < 256; i++)
        segmentBreakPointTable[i] = (uint8_t *) 0;
      segmentBreakPointCntTable = new size_t[256];
      for (int i = 0; i < 256; i++)
        segmentBreakPointCntTable[i] = 0;
      videoMemory = new uint8_t[65536];
      for (int i = 0; i < 65536; i++)
        videoMemory[i] = 0xFF;
      for (int i = 0xFC; i <= 0xFF; i++) {
        segmentTable[i] = &(videoMemory[(i & 3) << 14]);
        segmentROMTable[i] = false;
      }
      dummyMemory = new uint8_t[32768];
      for (int i = 0; i < 32768; i++)
        dummyMemory[i] = 0xFF;
      setPaging(0x3F00);
    }
    catch (...) {
      if (segmentTable) {
        delete[] segmentTable;
        segmentTable = (uint8_t **) 0;
      }
      if (segmentROMTable) {
        delete[] segmentROMTable;
        segmentROMTable = (bool *) 0;
      }
      if (segmentBreakPointTable) {
        delete[] segmentBreakPointTable;
        segmentBreakPointTable = (uint8_t **) 0;
      }
      if (segmentBreakPointCntTable) {
        delete[] segmentBreakPointCntTable;
        segmentBreakPointCntTable = (size_t *) 0;
      }
      if (videoMemory) {
        delete[] videoMemory;
        videoMemory = (uint8_t *) 0;
      }
      if (dummyMemory) {
        delete[] dummyMemory;
        dummyMemory = (uint8_t *) 0;
      }
      throw;
    }
  }

  Memory::~Memory()
  {
    for (int i = 0x00; i < 0xFC; i++) {
      if (segmentTable[i])
        delete[] segmentTable[i];
    }
    delete[] dummyMemory;
    delete[] videoMemory;
    delete[] segmentTable;
    delete[] segmentROMTable;
    if (breakPointTable)
      delete[] breakPointTable;
    for (int i = 0; i < 256; i++) {
      if (segmentBreakPointTable[i])
        delete[] segmentBreakPointTable[i];
    }
    delete[] segmentBreakPointTable;
    delete[] segmentBreakPointCntTable;
  }

  void Memory::setBreakPoint(uint8_t segment, uint16_t addr, int priority,
                             bool r, bool w, bool x, bool ignoreFlag)
  {
    uint8_t mode =
        (r ? 1 : 0) + (w ? 2 : 0) + (x ? 4 : 0) + (ignoreFlag ? 32 : 0);
    if (mode) {
      // create new breakpoint, or change existing one
      mode += uint8_t((priority > 0 ? (priority < 3 ? priority : 3) : 0) << 3);
      if (!segmentBreakPointTable[segment]) {
        segmentBreakPointTable[segment] = new uint8_t[16384];
        for (int i = 0; i < 16384; i++)
          segmentBreakPointTable[segment][i] = 0;
      }
      haveBreakPoints = true;
      uint8_t&  bp = segmentBreakPointTable[segment][addr & 0x3FFF];
      if (!bp)
        segmentBreakPointCntTable[segment]++;
      if (bp > mode)
        mode = (bp & 56) + (mode & 7);
      mode |= (bp & 7);
      bp = mode;
    }
    else if (segmentBreakPointTable[segment]) {
      if (segmentBreakPointTable[segment][addr & 0x3FFF]) {
        // remove a previously existing breakpoint
        segmentBreakPointCntTable[segment]--;
        if (!segmentBreakPointCntTable[segment]) {
          delete[] segmentBreakPointTable[segment];
          segmentBreakPointTable[segment] = (uint8_t *) 0;
        }
      }
    }
  }

  void Memory::setBreakPoint(uint16_t addr, int priority,
                             bool r, bool w, bool x, bool ignoreFlag)
  {
    uint8_t mode =
        (r ? 1 : 0) + (w ? 2 : 0) + (x ? 4 : 0) + (ignoreFlag ? 32 : 0);
    if (mode) {
      // create new breakpoint, or change existing one
      mode += uint8_t((priority > 0 ? (priority < 3 ? priority : 3) : 0) << 3);
      if (!breakPointTable) {
        breakPointTable = new uint8_t[65536];
        for (int i = 0; i < 65536; i++)
          breakPointTable[i] = 0;
      }
      haveBreakPoints = true;
      uint8_t&  bp = breakPointTable[addr];
      if (!bp)
        breakPointCnt++;
      if (bp > mode)
        mode = (bp & 56) + (mode & 7);
      mode |= (bp & 7);
      bp = mode;
    }
    else if (breakPointTable) {
      if (breakPointTable[addr]) {
        // remove a previously existing breakpoint
        breakPointCnt--;
        if (!breakPointCnt) {
          delete[] breakPointTable;
          breakPointTable = (uint8_t *) 0;
        }
      }
    }
  }

  void Memory::clearBreakPoints(uint8_t segment)
  {
    for (uint16_t addr = 0; addr < 16384; addr++)
      setBreakPoint(segment, addr, 0, false, false, false, false);
  }

  void Memory::clearBreakPoints()
  {
    for (unsigned int addr = 0; addr < 65536; addr++)
      setBreakPoint((uint16_t) addr, 0, false, false, false, false);
  }

  void Memory::clearAllBreakPoints()
  {
    clearBreakPoints();
    for (unsigned int segment = 0; segment < 256; segment++)
      clearBreakPoints((uint8_t) segment);
    haveBreakPoints = false;
  }

  void Memory::breakPointCallback(bool isWrite, uint16_t addr, uint8_t value)
  {
    (void) isWrite;
    (void) addr;
    (void) value;
  }

  EP128EMU_REGPARM2 uint8_t Memory::extensionRead(uint16_t addr)
  {
    (void) addr;
    return 0xFF;
  }

  EP128EMU_REGPARM2 uint8_t Memory::extensionReadNoDebug(uint16_t addr) const
  {
    (void) addr;
    return 0xFF;
  }

  EP128EMU_REGPARM3 void Memory::extensionWrite(uint16_t addr, uint8_t value)
  {
    (void) addr;
    (void) value;
  }

  void Memory::setBreakPointPriorityThreshold(int n)
  {
    breakPointPriorityThreshold = uint8_t((n > 0 ? (n < 4 ? n : 4) : 0) << 3);
  }

  int Memory::getBreakPointPriorityThreshold()
  {
    return int(breakPointPriorityThreshold >> 3);
  }

  void Memory::setRAMSize(size_t n)
  {
    totalRAMSegments = 5;
    if (n < 64)
      totalRAMSegments = 3;
    else if (n >= 104)
      totalRAMSegments = 8;
    for (uint8_t i = 0xF8 + (totalRAMSegments - 1); i < 0xFC; i++)
      deleteSegment(i);
    for (uint8_t i = 0xF8; i < (0xF8 + (totalRAMSegments - 1)) && i < 0xFC; i++)
      allocateSegment(i, false);

#ifdef ENABLE_SPRITEEXT
    // Fixed memory configuration for TVC256++ : 
    //    256 kB fast RAM (0xE8..0xF7)
    //    2 MB PSRAM      (0x68..0xE7) -- should be 8 MB, maybe later if it is really required
    for (uint8_t i = TVC256_SLOWRAM_START_SEGMENT; i < 0xF8; i++)
      allocateSegment(i, false);
#endif

    if (totalRAMSegments < 8)
      setPaging(currentPaging | 0x3F00);
  }

  void Memory::loadROMSegment(uint8_t segment,
                              const uint8_t *data, size_t dataSize)
  {
    if (segment > 0x04 && !(segment == 5 || (segment >= 0x10 && segment <= 0x13) || (segment >= 0x20 && segment <= 0x23)))
      throw Ep128Emu::Exception("internal error: invalid ROM segment number");
    if (segment >= 0x20 && data && dataSize && dataSize != 16384)
      throw Ep128Emu::Exception("GameCard ROM segment must contain 16 KiB");
    if (!data)
      dataSize = 0;
    if (!dataSize) {
      // ROM segment with no data == delete segment
      deleteSegment(segment);
      return;
    }
    std::vector<uint8_t> expandedROM;
    if(segment==5 && dataSize==12288){ // official author binary: two contiguous 6 KiB banks
      expandedROM.resize(16384,0xFF);std::memcpy(expandedROM.data(),data,6144);std::memcpy(expandedROM.data()+8192,data+6144,6144);data=expandedROM.data();dataSize=16384;
    }
    if (segment == 5 && dataSize != 16384)
      throw Ep128Emu::Exception("TVC256 ROM must be 12 KiB packed or 16 KiB paged");
    if (segment >= 0x10 && segment <= 0x13 && (!tvc256 || dataSize > 16384))
      throw Ep128Emu::Exception("TVC256 RAM init requires the slot 2 ROM");
    // A changed GameCard image always starts from the hardware reset bank.
    if (segment >= 0x20)
      gameCardBank = 7;
    // allocate memory for segment if necessary
    allocateSegment(segment, true);
    size_t  i = 0;
    if (dataSize) {
      while (true) {
        segmentTable[segment][i & 0x3FFF] = data[i];
        if (++i >= dataSize)
          break;
        if ((i & 0x3FFF) == 0) {
          segment = (segment + 1) & 0xFF;
          // allocate memory for segment if necessary
          allocateSegment(segment, true);
        }
      }
    }
    for ( ; i < 0x4000 || (i & 0x3FFF) != 0; i++)
      segmentTable[segment][i & 0x3FFF] = 0xFF;
    /* Segments 02 and 04 are extension roms, 8k only, and will reside in the upper half */
    if (segment == 5) configureTVC256(true);
    if (segment >= 0x10 && segment <= 0x13 && tvc256)
      std::memcpy(segmentTable[0xE8+segment-0x10],segmentTable[segment],16384);
    if ((segment == 0x02 || segment == 0x04) &&
        dataSize > 0 && dataSize <= 8192) {
      std::memcpy(&(segmentTable[segment][0x2000]),
                  &(segmentTable[segment][0]), dataSize);
    }

#ifdef ENABLE_SPRITEEXT
    // Initialize fastRAM extension contents (first 64 kB starting from 0xE8)
    // with "ROM" segments 0x10-0x13
    if ((segment >= 0x10 || segment <= 0x13) &&
        dataSize > 0 && dataSize <= 16384) {
      std::memcpy(&(segmentTable[TVC256_FASTRAM_START_SEGMENT+segment-0x10][0]),
                  &(segmentTable[segment][0]), dataSize);
    }
#endif // ENABLE_SPRITEEXT
  }

  void Memory::deleteSegment(uint8_t segment)
  {
    if (segment == 5 && tvc256) configureTVC256(false);
    if (segment >= 0xFC)
      throw Ep128Emu::Exception("cannot delete video memory segments");
    if (segmentTable[segment])
      delete[] segmentTable[segment];
    segmentTable[segment] = (uint8_t*) 0;
    if (segment >= 0x20 && segment <= 0x23)
      gameCardBank = 7;
    segmentROMTable[segment] = true;
    setPaging(currentPaging);
  }

  void Memory::deleteAllSegments()
  {
    for (unsigned int segment = 0x00U; segment < 0xFCU; segment++)
      deleteSegment(uint8_t(segment));
  }

  void Memory::configureTVC256(bool enabled)
  {
    if (enabled == bool(tvc256)) return;
    if (enabled) {
      tvc256.reset(new TVC256Card(*this));
      try {
        for (unsigned n=0x68;n<0xF8;n++) {
          allocateSegment(uint8_t(n),false);
          std::memset(segmentTable[n],0xFF,16384);
        }
      } catch (...) {
        configureTVC256(false);throw;
      }
    } else {
      tvc256.reset();
      for (unsigned n=0x68;n<0xF8;n++) deleteSegment(uint8_t(n));
      for (unsigned n=0x10;n<=0x13;n++) deleteSegment(uint8_t(n));
    }
    setPaging(currentPaging);
  }
  uint8_t Memory::readTVC256Fast(uint32_t addr) const
  {
    return addr >= (0xE8u<<14) && addr < (0xF8u<<14) ? readRaw(addr) : 0xFF;
  }

  bool Memory::hasGameCard() const
  {
    return isSegmentROM(0x20) && isSegmentROM(0x21) &&
           isSegmentROM(0x22) && isSegmentROM(0x23);
  }

  void Memory::setGameCardBank(uint8_t bank)
  {
    gameCardBank = bank & 7;
  }

  uint8_t Memory::readGameCard(uint16_t addr) const
  {
    return readRaw((uint32_t(0x20 + (gameCardBank >> 1)) << 14) |
                   (uint32_t(gameCardBank & 1) << 13) | (addr & 0x1FFF));
  }

  void Memory::setPaging(uint16_t n)
  {
    if (totalRAMSegments < 8)
      n = (n & 0xC0F8) | 0x3F00;
    currentPaging = n;
    switch (n & 0x0018) {
    case 0x00:
      pageTable[0] = 0x00;              // SYS
      break;
    case 0x08:
      pageTable[0] = (segment1IsExtension ? 0x07 : 0x01);       // CART / SDEXT
      break;
    case 0x10:
      pageTable[0] = 0xF8;              // U0
      break;
    case 0x18:
      pageTable[0] = 0xFB;              // U3
#ifdef ENABLE_SPRITEEXT
      if (spriteext_p3_reg <= SPRITEEXT_MEM_PAGE_MAX)
         pageTable[0] = TVC256_FASTRAM_START_SEGMENT + spriteext_p3_reg;
      else if (spriteext_p3_reg == SPRITEEXT_MEM_PAGE_PSRAM_P3)
         pageTable[0] = TVC256_SLOWRAM_START_SEGMENT + psram_p3_reg;
      // Any other setting such as 0xFF - fall back, keep builtin U3
#endif
      break;
    }
    if (!(n & 0x0004))
      pageTable[1] = 0xF9;              // U1
    else
      pageTable[1] = uint8_t(0xFC | ((n & 0x0300) >> 8));
    if (!(n & 0x0020))
      pageTable[2] = uint8_t(0xFC | ((n & 0x0C00) >> 10));
    else
    {
      pageTable[2] = 0xFA;              // U2
#ifdef ENABLE_SPRITEEXT
      if (spriteext_p2_reg <= SPRITEEXT_MEM_PAGE_MAX)
         pageTable[2] = TVC256_FASTRAM_START_SEGMENT + spriteext_p2_reg;
      else if (spriteext_p2_reg == SPRITEEXT_MEM_PAGE_PSRAM_P2)
         pageTable[2] = TVC256_SLOWRAM_START_SEGMENT + psram_p2_reg;
      // Any other setting such as 0xFF - fall back, keep builtin U2
#endif
    }
    switch (n & 0x00C0) {
    case 0x00:
      pageTable[3] = (segment1IsExtension ? 0x07 : 0x01);       // CART / SDEXT
      break;
    case 0x40:
      pageTable[3] = 0x00;              // SYS
      break;
    case 0x80:
      pageTable[3] = 0xFB;              // U3
#ifdef ENABLE_SPRITEEXT
      if (spriteext_p3_reg <= SPRITEEXT_MEM_PAGE_MAX)
         pageTable[3] = TVC256_FASTRAM_START_SEGMENT + spriteext_p3_reg;
      else if (spriteext_p3_reg == SPRITEEXT_MEM_PAGE_PSRAM_P3)
         pageTable[3] = TVC256_SLOWRAM_START_SEGMENT + psram_p3_reg;
      // Any other setting such as 0xFF - fall back, keep builtin U3
#endif
      break;
    case 0xC0:
      pageTable[3] = 0x02;              // EXT
      break;
    }
    if (tvc256) {
      uint8_t p2=tvc256->reg(REG_MEMORY_P2), p3=tvc256->reg(REG_MEMORY_P3);
      if (pageTable[2]==0xFA) {
        if(p2<=15)pageTable[2]=0xE8+p2;
        else if(p2==0x10)pageTable[2]=0x68+(tvc256->reg(REG_MEMORY_MAP_8M_P2_LOW)&127);
      }
      for(unsigned p:{0U,3U})if(pageTable[p]==0xFB){
        if(p3<=15)pageTable[p]=0xE8+p3;
        else if(p3==0x11)pageTable[p]=0x68+(tvc256->reg(REG_MEMORY_MAP_8M_P3_LOW)&127);
      }
    }
    for (int i = 0; i < 8; i = i + 2) {
      long    offs = -(long(i) << 13);
      uint8_t segment = pageTable[i >> 1];
      if (EP128EMU_UNLIKELY(segmentTable[segment] == (uint8_t *) 0)) {
        if (segment == 0x07) {
          pageAddressTableR[i] = (uint8_t *) 0;
          pageAddressTableW[i] = (uint8_t *) 0;
        }
        else {
          pageAddressTableR[i] = dummyMemory + offs;
          pageAddressTableW[i] = dummyMemory + (0x4000L + offs);
        }
      }
      else {
        pageAddressTableR[i] = segmentTable[segment] + offs;
        if (segmentROMTable[segment])
          pageAddressTableW[i] = dummyMemory + (0x4000L + offs);
        else
          pageAddressTableW[i] = segmentTable[segment] + offs;
      }
      pageAddressTableR[i + 1] = pageAddressTableR[i];
      pageAddressTableW[i + 1] = pageAddressTableW[i];
    }
    if (pageTable[3] == 0x02) {
      // Map IOMEM of slots 1,2,3 to ROM segments 0x04..0x06, if present + take care of pointer offset
      // Note: IOMEM of slot 0 is not handled here
      uint8_t cardSlot = uint16_t((n & 0xC000) >> 14);
      if (cardSlot == 0 || segmentTable[0x03 + cardSlot] == (uint8_t *) 0)
      {
         // This allows fallback to readExtension which is where vtdos rom sub-paging is handled
         pageAddressTableR[6] = (uint8_t *) 0;
         pageAddressTableW[6] = (uint8_t *) 0;
      }
      else
      {
         pageAddressTableR[6] = segmentTable[0x03 + cardSlot] -(long(6) << 13);
         pageAddressTableW[6] = segmentTable[0x03 + cardSlot] -(long(6) << 13);
      }
    }
  }

  bool Memory::checkIgnoreBreakPoint(uint16_t addr) const
  {
    const uint8_t *tbl = breakPointTable;
    if (tbl != (uint8_t *) 0 && (tbl[addr] & 32) != 0) {
      return true;
    }
    else {
      uint16_t  offs = addr & 0x3FFF;
      tbl = segmentBreakPointTable[pageTable[addr >> 14]];
      if (tbl != (uint8_t *) 0 && (tbl[offs] & 32) != 0) {
        return true;
      }
    }
    return false;
  }

  void Memory::clearRAM()
  {
    for (int i = 0xF8; i <= 0xFF; i++) {
      if (i == (0xF7 + totalRAMSegments))
        i = 0xFF;
      if (!segmentTable[i])
        continue;
      std::memset(segmentTable[i], 0xFF, 0x4000);
    }
    if (extensionRAM.size() > 0)
      std::memset(&(extensionRAM.front()), 0xFF, extensionRAM.size());
  }

  Ep128Emu::BreakPointList Memory::getBreakPointList()
  {
    Ep128Emu::BreakPointList  bplst;
    if (breakPointTable) {
      for (size_t i = 0; i < 65536; i++) {
        uint8_t bp = breakPointTable[i];
        if (bp)
          bplst.addMemoryBreakPoint(uint16_t(i),
                                    bool(bp & 1), bool(bp & 2), bool(bp & 4),
                                    bool(bp & 32), bp >> 3);
      }
    }
    for (size_t j = 0; j < 256; j++) {
      if (segmentBreakPointTable[j]) {
        for (size_t i = 0; i < 16384; i++) {
          uint8_t bp = segmentBreakPointTable[j][i];
          if (bp)
            bplst.addMemoryBreakPoint(uint8_t(j), uint16_t(i),
                                      bool(bp & 1), bool(bp & 2), bool(bp & 4),
                                      bool(bp & 32), bp >> 3);
        }
      }
    }
    return bplst;
  }

  // --------------------------------------------------------------------------

  class ChunkType_TVCMemSnapshot : public Ep128Emu::File::ChunkTypeHandler {
   private:
    Memory& ref;
   public:
    ChunkType_TVCMemSnapshot(Memory& ref_)
      : Ep128Emu::File::ChunkTypeHandler(),
        ref(ref_)
    {
    }
    virtual ~ChunkType_TVCMemSnapshot()
    {
    }
    virtual Ep128Emu::File::ChunkType getChunkType() const
    {
      return Ep128Emu::File::EP128EMU_CHUNKTYPE_TVCMEM_STATE;
    }
    virtual void processChunk(Ep128Emu::File::Buffer& buf)
    {
      ref.loadState(buf);
    }
  };

  void Memory::saveState(Ep128Emu::File::Buffer& buf)
  {
    buf.clear();
    bool extendedROM = false;
    for (unsigned i = 0x20; i <= 0x23; ++i)
      extendedROM |= isSegmentROM(uint8_t(i));
    buf.writeUInt32(tvc256 ? 0x01000003 : (extendedROM ? 0x01000002 : 0x01000001));
    if (extendedROM || tvc256)
      buf.writeByte(gameCardBank);
    buf.writeUInt16(currentPaging);
    buf.writeBoolean(segment1IsExtension);
    buf.writeByte(totalRAMSegments);
    for (int i = 0xF8; i <= 0xFF; i++) {
      if (i == 0xFA && totalRAMSegments < 5)
        i = 0xFC;
      if (i == 0xFC && totalRAMSegments < 8)
        i = 0xFF;
      if (segmentTable[i] != (uint8_t *) 0) {
        for (size_t j = 0; j < 16384; j++)
          buf.writeByte(segmentTable[i][j]);
      }
      else {
        for (size_t j = 0; j < 16384; j++)
          buf.writeByte(0xFF);
      }
    }
    buf.writeUInt32(uint32_t(extensionRAM.size()));
    for (size_t i = 0; i < extensionRAM.size(); i++)
      buf.writeByte(extensionRAM[i]);
    if(tvc256){
      for(unsigned n=0x68;n<0xF8;n++) {
        if(!isSegmentRAM(uint8_t(n)))throw Ep128Emu::Exception("missing TVC256 RAM owner");
        buf.writeData(segmentTable[n],16384);
      }
      tvc256->save(buf);
    }
    for (int i = 0x00; i <= ((extendedROM || tvc256) ? 0x23 : 0x04); i++) {
      if (i > 0x04 && i < 0x20 && !(tvc256 && (i==5 || (i>=0x10 && i<=0x13))))
        continue;
      if (segmentTable[i] != (uint8_t *) 0 &&
          !(i == 0x01 && segment1IsExtension)) {
        buf.writeByte(uint8_t(i));
        for (size_t j = ((i != 2 && i != 4) ? 0 : 8192); j < 16384; j++)
          buf.writeByte(segmentTable[i][j]);
      }
    }
  }

  void Memory::saveState(Ep128Emu::File& f)
  {
    Ep128Emu::File::Buffer  buf;
    this->saveState(buf);
    f.addChunk(Ep128Emu::File::EP128EMU_CHUNKTYPE_TVCMEM_STATE, buf);
  }

  void Memory::loadState(Ep128Emu::File::Buffer& buf)
  {
    buf.setPosition(0);
    // check version number
    unsigned int  version = buf.readUInt32();
    if (!(version >= 0x01000000 && version <= 0x01000003)) {
      buf.setPosition(buf.getDataSize());
      throw Ep128Emu::Exception("incompatible TVC memory snapshot format");
    }
    validateSnapshotLoad(version);
    // reset memory
    deleteAllSegments();
    try {
      uint8_t savedBank = (version >= 0x01000002 ? buf.readByte() : 7);
      if (savedBank > 7)
        throw Ep128Emu::Exception("invalid GameCard bank in TVC snapshot");
      currentPaging = buf.readUInt16();
      segment1IsExtension = buf.readBoolean();
      // load RAM segments
      totalRAMSegments = buf.readByte();
      if (totalRAMSegments != 3 && totalRAMSegments != 5 &&
          totalRAMSegments != 8) {
        throw Ep128Emu::Exception("invalid RAM configuration in TVC snapshot");
      }
      // load RAM segments
      setRAMSize(size_t(totalRAMSegments) << 4);
      for (int i = 0xF8; i <= 0xFF; i++) {
        if (i == 0xFA && totalRAMSegments < 5)
          i = 0xFC;
        if (i == 0xFC && totalRAMSegments < 8)
          i = 0xFF;
        for (size_t j = 0; j < 16384; j++)
          segmentTable[i][j] = buf.readByte();
      }
      if (version < 0x01000001) {
        if (extensionRAM.size() > 0)
          std::memset(&(extensionRAM.front()), 0xFF, extensionRAM.size());
      }
      else if (size_t(buf.readUInt32()) != extensionRAM.size()) {
        throw Ep128Emu::Exception("invalid extension RAM size in TVC snapshot");
      }
      else {
        for (size_t i = 0; i < extensionRAM.size(); i++)
          extensionRAM[i] = buf.readByte();
      }
      if(version>=0x01000003){
        configureTVC256(true);
        for(unsigned n=0x68;n<0xF8;n++)for(size_t j=0;j<16384;j++)segmentTable[n][j]=buf.readByte();
        tvc256->load(buf);
      }
      // load ROM segments
      while (buf.getPosition() < buf.getDataSize()) {
        uint8_t segment = buf.readByte();
        if ((segment > 0x04 && !(version >= 0x01000002 &&
                                 segment >= 0x20 && segment <= 0x23) &&
              !(version >= 0x01000003 && (segment==5 || (segment>=0x10 && segment<=0x13)))) ||
            isSegmentROM(segment))
          throw Ep128Emu::Exception("invalid or duplicate ROM segment in TVC snapshot");
        allocateSegment(segment, true);
        size_t firstByte =
            ((segment != 0x02 && segment != 0x04) ? 0 : 8192);
        for (size_t i = firstByte; i < 16384; i++)
          segmentTable[segment][i] = buf.readByte();
        if (firstByte != 0) {
          // TVC EXT/FileIO ROM segments are at most 8 KiB. Normal ROM loading
          // mirrors them into both halves of the internal 16 KiB segment, while
          // the snapshot format stores only the upper half. Rebuild the lower
          // mirror after snapshot load as well.
          std::memcpy(&(segmentTable[segment][0]),
                      &(segmentTable[segment][8192]), 8192);
        }
      }
      if(tvc256 && !isSegmentROM(5))throw Ep128Emu::Exception("missing TVC256 slot 2 ROM");
      gameCardBank = hasGameCard() ? savedBank : 7;
      setPaging(currentPaging);
    }
    catch (...) {
      deleteSegment(5);
      for (uint8_t n = 0x20; n <= 0x23; ++n)
        deleteSegment(n);
      segment1IsExtension = false;
      setRAMSize(48);
      setPaging(0x3F00);
      clearRAM();
      throw;
    }
  }

  void Memory::registerChunkType(Ep128Emu::File& f)
  {
    ChunkType_TVCMemSnapshot  *p;
    p = new ChunkType_TVCMemSnapshot(*this);
    try {
      f.registerChunkType(p);
    }
    catch (...) {
      delete p;
      throw;
    }
  }

}       // namespace TVC64

