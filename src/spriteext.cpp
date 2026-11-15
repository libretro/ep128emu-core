
// ep128emu -- portable Enterprise 128 emulator
// Copyright (C) 2026 zoltanvb
// https://github.com/libretro/ep128emu-core/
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

/*
   Backlog (sort of)
   General:
   - Align SDExt segment / memory map handling with the common scheme
   - Test devtool with 64-bit exe
   - Fix standalone version joystick handling in Linux
   - State save/load support
   - Improve performance (also sid!)
   - tvcfileio to act as full vt-dos replacement (why?) - DISK id, extra 3 CAS functions
   - decent change of spriteext model, do not init the unnecessary version (including tvcmem for tvc256++)

   TVC256++ gfx:
   - Ext graphics calculation delay from prev line
   - Sprite collision under the left/right border, both standard and extra (not under top/bottom)
   - Sprite interrupt - to be tested?
   - Screen height setting
   - Border color change?
   - lim.cas copy line is not in the correct place (should depend on raster interrupt)
   
   TVC256++ drives:
   - Write, create, delete functions
   - Multi file, multi dir handling
   - autostart
   - Distinguish USB drive (no functions disabled), flash mem drive (readonly), PSRAM drive (no directories)
   
   TVC256++ others:
   - Delay for slow RAM paging
   - Extend slow RAM to the real 8 MB instead of 2 - move psram to something like sd_ext ram, keep fast ram pageable
   - tvcfileio2 - file access via rst 30h - probably not needed

   2DFX TVC:
   - save state
   
   2DFX EP:
   - quirk 1: single pixels will not appear
   - quirk 2: after extc, one pixel will be black
*/

#include "ep128emu.hpp"
#include "system.hpp"

#include <cstring>
#include <limits.h>
#include <unistd.h>
#include <cerrno>
#include <stdlib.h>

#include "spriteext.hpp"
#include "tvcmem.hpp"
#include "ide.hpp"
#include "tvc-routines.h"

#define BIT_IS_SET(p,n) (p) |  (1 << (n))
#define SET_BIT(p,n) (p) |=  (1 << (n))
#define CLR_BIT(p,n) (p) &= ~(1 << (n))
#define UPD_BIT(p,n,v) if ((v)) (p) |=  (1 << (n)); else (p) &= ~(1 << (n))
namespace Ep128 {

  // Port masks to prevent unreasonable values on write
  // 0: no mask, 0xFF: readonly register, 254/0xFE: unused (read returns 0xFF)
  static const uint8_t namedPortMasks[256] = {
      0,    1,    0,    1,   0,    1,    0,    1,   0,  1,  0,  1,   0,  1,  0,  1,
      0,    1,    0,    1,   0,    1,    0,    1,   0,  1,  0,  1,   0,  1,  0,  1,
      0,    1,    0,    1,   0,    1,    0,    1,   0,  1,  0,  1,   0,  1,  0,  1,
      0,    1,    0,    1,   0,    1,    0,    1,   0,  1,  0,  1,   0,  1,  0,  1,
    0xF,  0xF,  0xF,  0xF, 0xF,  0xF,  0xF,  0xF, 0xF,0xF,0xF,0xF, 0xF,0xF,0xF,0xF,
      0,    0,    0,    0,   0,    0,    0,    0,   0,  0,  0,  0,   0,  0,  0,  0,
      1,    1,    1,    1,   1,    1,    1,    1,   1,  1,  1,  1,   1,  1,  1,  1,
      1,    1,    1,    1,   1,    1,    1,    1,   1,  1,  1,  1,   1,  1,  1,  1,
      1,    1,    1,    1,   1,    1,    1,    1,   1,  1,  1,  1,   1,  1,  1,  1,
      0,    0,    0,    0,   0,    0,    0,    0,   0,  0,  0,  0,   0,  0,  3,254,
   0x03, 0x7f, 0x7f, 0x3f,   3, 0x87, 0x87,  0xF, 0xFF, 0,254,254, 254,254,254,254,
      0,    0,    0,    1,   0,    1,    0,    1, 254,254,254,254, 254,254,254,254,
      0,    0, 0xff, 0xff,0xff,    0,    0,    0, 255,255,255,254, 254,254,254,254,
   0xff, 0xff, 0xff, 0xff,0xff, 0xdf,    0,  254, 254,254,254,254, 254,254,254,254,
      0,    0,    0,    0,   0,    0,    0,    0,   0,  0,  0,  0,   0,  0,  0,  0,
      0,    0,    0,    0,   0,    0,    0,    0,   0,  0,254,254, 254,254,254,254
};

  SpriteExt::SpriteExt(bool isTVC, int model)
    : hostMem(nullptr),
      hostVm(nullptr),
      hostVmIsTVC(isTVC),
      spriteExt_enabled(false),
      anyGfxEnabled(false),
      spriteExtSegment(0xFFFFFFFFU),
      spriteExtAddress(0xFFFFFFFFU),
      curLine(0),
      curLineOrig(0),
      scrollX(0),
      scrollY(0),
      scrollBorderX(false),
      scrollBorderY(false),
      model(model),
      twodfx_emu_instance(nullptr)
  {
    if (model == SPRITEEXT_TWODFX)
    {
      twodfx_emu_instance = twodfx_emu_create(hostVmIsTVC ? TWODFX_EMU_TVC : TWODFX_EMU_ENTERPRISE);
    }
    else if (model == SPRITEEXT_TVC256)
    {
      for (int i = 0; i < 16; i++)
        io_port_values[i] = 0xFF;

      io_port_values[SPRITEEXT_REG_INCREMENT]      = SPRITEEXT_REG_INCREMENT_DEFAULT;
      io_port_values[SPRITEEXT_SEC_REG_INCREMENT]  = SPRITEEXT_REG_INCREMENT_DEFAULT;

      for (int i = 0; i < 256; i++)
        namedPortValues[i] = 0x00;
      namedPortValues[REG_SCREEN_BITMAP_BASE_ADDR] = REG_SCREEN_BITMAP_BASE_ADDR_DEFAULT;
      namedPortValues[REG_SCREEN_SCREEN_BASE_ADDR] = REG_SCREEN_SCREEN_BASE_ADDR_DEFAULT;
      namedPortValues[REG_SCREEN_SCREEN_COLOR_BASE_ADDR] = REG_SCREEN_SCREEN_COLOR_BASE_ADDR_DEFAULT;
      namedPortValues[REG_SCREEN_FONT_BASE_ADDR]   = REG_SCREEN_FONT_BASE_ADDR_DEFAULT;
      namedPortValues[REG_SCREEN_MAXY]             = REG_SCREEN_MAXY_DEFAULT;
      namedPortValues[REG_MEMORY_P2]               = REG_MEMORY_P2_DEFAULT;
      namedPortValues[REG_MEMORY_P3]               = REG_MEMORY_P3_DEFAULT;
      namedPortValues[REG_MEMORY_MAP_8M_P2_LOW]    = REG_MEMORY_MAP_8M_P2_LOW_DEFAULT;
      namedPortValues[REG_MEMORY_MAP_8M_P3_LOW]    = REG_MEMORY_MAP_8M_P3_LOW_DEFAULT;
      namedPortValues[REG_FUNCTION_BITMAP_BASE]    = REG_FUNCTION_BITMAP_BASE_DEFAULT;
      namedPortValues[REG_USB_MOUSE_SPEED]         = REG_USB_MOUSE_SPEED_DEFAULT;
      namedPortValues[REG_FW_VERSION_MAJOR]        = REG_FW_VERSION_MAJOR_DEFAULT;
      namedPortValues[REG_FW_VERSION_MINOR]        = REG_FW_VERSION_MINOR_DEFAULT;
      namedPortValues[REG_MEMORY_PSRAM_SIZE_IN_MB] = REG_MEMORY_PSRAM_SIZE_IN_MB_DEFAULT;
      namedPortValues[REG_DRIVE_PSRAM_VALID]       = REG_DRIVE_PSRAM_VALID_DEFAULT;
      namedPortValues[REG_DRIVE_FLASH_VALID]       = REG_DRIVE_FLASH_VALID_DEFAULT;
      namedPortValues[REG_DRIVE_DSK_VALID]         = REG_DRIVE_DSK_VALID_DEFAULT;
      namedPortValues[REG_USB_INIT]                = REG_USB_INIT_DEFAULT;

      updateMouseSpeed(REG_USB_MOUSE_SPEED_DEFAULT);
      TVC256::init_routines();
      psram_ext.resize(8*1024*1024, 0xFF);
    }

    this->reset(1);
  }

  SpriteExt::~SpriteExt()
  {
    if (twodfx_emu_instance)
    {
      twodfx_emu_destroy(twodfx_emu_instance);
      twodfx_emu_instance = nullptr;
    }
  }

  static const uint8_t i4ConvTable[16] = {
    // I0,R0 + B0,G0 - B1,G0 - B0,G1 - B1,G1
    0x00, 0x03, 0x30, 0x33,
    // I0,R1 + B0,G0 - B1,G0 - B0,G1 - B1,G1
    0x0C, 0x0F, 0x3C, 0x3F,
    // I1,R0 + B0,G0 - B1,G0 - B0,G1 - B1,G1
    0xC0, 0xC3, 0xF0, 0xF3,
    // I1,R1 + B0,G0 - B1,G0 - B0,G1 - B1,G1
    0xCC, 0xCF, 0xFC, 0xFF };

  static const uint8_t extcConvTable2DFX[16] = {
    // Apply fixed table from 2dfx documentation
    0x00, 0xC0, 0x0C, 0xCC,
    0x30, 0xF0, 0x3C, 0xFC,
    0x03, 0xC3, 0x0F, 0xCF,
    0x33, 0xF3, 0x3F, 0xFF };

  // Convert one 4-bit 16-color value to a 8-bit TVCemu specific format
  // except when color is transparent - then fall back to provided value
  uint8_t SpriteExt::i4ToTVCRGB(uint8_t val, uint8_t transparent_val)
  {
    // igrb with double bits - see TVCVideo::convertPixelToRGB
    if (val == SPRITEEXT_TRANSPARENT_COLOR)
      return transparent_val;
    return i4ConvTable[val & 0x0F];
  }

  // Same as i4ToTVCRGB, but set collision bit if there is no transparency
  uint8_t SpriteExt::i4ToTVCRGB_coll(uint8_t val, uint8_t transparent_val, uint16_t *collision_mask, size_t collision_bit)
  {
    // igrb with double bits - see TVCVideo::convertPixelToRGB
    if (val == SPRITEEXT_TRANSPARENT_COLOR)
      return transparent_val;
    SET_BIT(*collision_mask,collision_bit);
    return i4ConvTable[val & 0x0F];
  }
  
  void SpriteExt::setEnabled(bool isEnabled)
  {
    spriteExt_enabled = isEnabled;
    spriteExtSegment = 0x07U | (uint32_t(isEnabled) - 1U);
    spriteExtAddress = (0x07U << 14) | (uint32_t(isEnabled) - 1U);
  }

  void SpriteExt::temporaryDisable(bool isDisabled)
  {
    if (isDisabled) {
      spriteExtSegment = 0xFFFFFFFFU;
      spriteExtAddress = 0xFFFFFFFFU;
    }
    else {
      setEnabled(spriteExt_enabled);
    }
  }

  void SpriteExt::reset(int reset_level)
  {

    if (model == SPRITEEXT_TVC256)
    {
      // Reset actions from developer guide
      namedPortValues[REG_SCREEN_MAXY] = REG_SCREEN_MAXY_DEFAULT;
      namedPortValues[REG_SCREEN_VIDEOMODE] = 0;
      namedPortValues[REG_SCREEN_SCROLL_X]  = 0;
      namedPortValues[REG_SCREEN_SCROLL_Y]  = 0;
      namedPortValues[REG_SID_BASE + 24]    = 0;
      for (int i = REG_SPRITE_ENABLE; i <= REG_SPRITE_ENABLE + SPRITEEXT_SPRITE_MAX; i++)
        namedPortValues[i] = 0x00;

      if (reset_level >= 2)
        std::memset(&(psram_ext.front()), 0xFF, psram_ext.size());

      TVC256::init_routines();
      TVC256::emuMem = hostMem;
      TVC256::emuVm = hostVm;
      TVC256::psram_array = psram_ext.data();
      TVC256::currDir.len = 1;
      TVC256::currDir.str[0]   = '/';
      TVC256::currDir.str[1]   = 0;
      TVC256::currDir.str[254] = 0;
    }

    if (model == SPRITEEXT_TWODFX && twodfx_emu_instance)
      twodfx_emu_power_cycle(twodfx_emu_instance);
  }

  void SpriteExt::setMemRef(TVC64::Memory *m)
  {
    if (m)
      hostMem = m;
    else
      hostMem = nullptr;
  }

  void SpriteExt::setVmRef(Ep128Emu::VirtualMachine *vm)
  {
    if (vm)
      hostVm = vm;
    else
      hostVm = nullptr;
  }

  void SpriteExt::executeFunction(uint8_t funcCode, bool useIOMEM)
  {
     TVC256::registerScreenBaseAddr = namedPortValues[REG_SCREEN_SCREEN_BASE_ADDR];
     TVC256::registerBitmapBaseAddr = namedPortValues[REG_SCREEN_BITMAP_BASE_ADDR];
     TVC256::registerScreenColorBaseAddr = namedPortValues[REG_SCREEN_SCREEN_COLOR_BASE_ADDR];
     TVC256::registerFunctionBitmapBase = namedPortValues[REG_FUNCTION_BITMAP_BASE];
     TVC256::screenMaxY = namedPortValues[REG_SCREEN_MAXY];

     functionResultDelay = true;
     if (TVC256::tvc256k_funct_struct_array[funcCode].func)
     {
        uint32_t bufferAddr = /*0x8000 + */namedPortValues[REG_FUNCTION_PARAM_START]*128;
        bufferAddr &= 0x3FFF;
        uint16_t maxBufLen = 0x4000-(uint16_t)bufferAddr;

        uint8_t bufferPage = 0;
        // Memory pointer should point to fastram that is mapped to U2/U3, even if actual paging is different
        if (namedPortValues[REG_FUNCTION_PARAM_START] < 128)
        {
          if (namedPortValues[REG_MEMORY_P2] < 0x10)
            bufferPage = TVC256_FASTRAM_START_SEGMENT + namedPortValues[REG_MEMORY_P2];
          else if (namedPortValues[REG_MEMORY_P2] == SPRITEEXT_MEM_PAGE_PSRAM_P2)
            bufferPage = TVC256_SLOWRAM_START_SEGMENT + 0 /*namedPortValues[REG_MEMORY_MAP_8M_P2_LOW]*/;
          else if (namedPortValues[REG_MEMORY_P2] == 0xFF)
            bufferPage = 0xFA; // original U2 - this results in error in real HW
          else
          {
            lastFunctionResult = 0x80 + 19; //FR_INVALID_PARAMETER
            return;
          }
        }
        else
        {
          if (namedPortValues[REG_MEMORY_P3] < 0x10)
            bufferPage = TVC256_FASTRAM_START_SEGMENT + namedPortValues[REG_MEMORY_P3];
          else if (namedPortValues[REG_MEMORY_P3] == SPRITEEXT_MEM_PAGE_PSRAM_P3)
            bufferPage = TVC256_SLOWRAM_START_SEGMENT + 1 /*namedPortValues[REG_MEMORY_MAP_8M_P3_LOW]*/;
          else if (namedPortValues[REG_MEMORY_P3] == 0xFF)
            bufferPage = 0xFB; // original U3 - this results in error in real HW
          else
          {
            lastFunctionResult = 0x80 + 19; //FR_INVALID_PARAMETER
            return;
          }
        }

        bufferAddr += bufferPage<<14;
        //uint8_t* bufferStart = hostMem->memGet(bufferAddr);
        uint8_t* bufferStart = hostMem->memGetRaw(bufferAddr);
        uint8_t* bufferNextSegment = hostMem->memGetRaw((bufferAddr&0x3fc000) + 0x4000);
        uint8_t* realParams = bufferStart;
        TVC256::maxBufLen = maxBufLen;

        // When IOMEM is used (REG_USB_MSC_CMD calls), buffer is still there
        // but actual input/output uses different, fixed addresses.
        // File functions will act differently if tvcRomBuffer is filled or not
        if (useIOMEM)
        {
          TVC256::tvcRomBufferIn  = hostMem->memGet(0xD900);
          TVC256::tvcRomBufferOut = hostMem->memGet(0xDA00);
          TVC256::bufferNextSegment = nullptr;
          realParams = TVC256::tvcRomBufferIn;
          bufferAddr = 0x1900;
        }
        else
        {
          TVC256::tvcRomBufferIn  = NULL;
          TVC256::tvcRomBufferOut = NULL;
          TVC256::bufferNextSegment = bufferNextSegment;
        }

        /*printf("Func call: %02X params at %06x, val %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
               funcCode,bufferAddr,
               realParams[0],realParams[1],realParams[2],realParams[3],realParams[4],realParams[5],
               realParams[6],realParams[7],realParams[8],realParams[9],
               realParams[10],realParams[11],realParams[12],realParams[13]);*/


        lastFunctionResult = TVC256::tvc256k_funct_struct_array[funcCode].func(bufferStart);
        if (useIOMEM)
          realParams = TVC256::tvcRomBufferOut;
        /*printf("Func res:  %02X            return val %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
               lastFunctionResult,
               realParams[0],realParams[1],realParams[2],realParams[3],realParams[4],realParams[5],
               realParams[6],realParams[7],realParams[8],realParams[9],
               realParams[10],realParams[11],realParams[12],realParams[13]);*/
     }
     else
     {
       lastFunctionResult = 0x80 + 19; //FR_INVALID_PARAMETER
     }
  }
  void SpriteExt::executeMultiFunction(uint8_t funcCount)
  {
    TVC256::registerScreenBaseAddr = namedPortValues[REG_SCREEN_SCREEN_BASE_ADDR];
    TVC256::registerBitmapBaseAddr = namedPortValues[REG_SCREEN_BITMAP_BASE_ADDR];
    TVC256::registerScreenColorBaseAddr = namedPortValues[REG_SCREEN_SCREEN_COLOR_BASE_ADDR];
    TVC256::registerFunctionBitmapBase = namedPortValues[REG_FUNCTION_BITMAP_BASE];
    TVC256::screenMaxY = namedPortValues[REG_SCREEN_MAXY];

    functionResultDelay = true;
    uint32_t bufferAddr = /*0x8000 + */namedPortValues[REG_FUNCTION_PARAM_START]*128;
    uint8_t bufferPage = 0;
    bufferAddr &= 0x3FFF;

    // Memory pointer should point to fastram that is mapped to U2/U3, even if actual paging is different
    if (namedPortValues[REG_FUNCTION_PARAM_START] < 128)
    {
      if (namedPortValues[REG_MEMORY_P2] < 0x10)
        bufferPage = TVC256_FASTRAM_START_SEGMENT + namedPortValues[REG_MEMORY_P2];
      else if (namedPortValues[REG_MEMORY_P2] == SPRITEEXT_MEM_PAGE_PSRAM_P2)
        bufferPage = TVC256_SLOWRAM_START_SEGMENT + 0 /*namedPortValues[REG_MEMORY_MAP_8M_P2_LOW]*/;
      else if (namedPortValues[REG_MEMORY_P2] == 0xFF)
        bufferPage = 0xFA; // original U2 - this results in error in real HW
      else
      {
        lastFunctionResult = 0x80 + 19; //FR_INVALID_PARAMETER
        return;
      }
    }
    else
    {
      if (namedPortValues[REG_MEMORY_P3] < 0x10)
        bufferPage = TVC256_FASTRAM_START_SEGMENT + namedPortValues[REG_MEMORY_P3];
      else if (namedPortValues[REG_MEMORY_P3] == SPRITEEXT_MEM_PAGE_PSRAM_P3)
        bufferPage = TVC256_SLOWRAM_START_SEGMENT + 1 /*namedPortValues[REG_MEMORY_MAP_8M_P3_LOW]*/;
      else if (namedPortValues[REG_MEMORY_P3] == 0xFF)
        bufferPage = 0xFB; // original U3 - this results in error in real HW
      else
      {
        lastFunctionResult = 0x80 + 19; //FR_INVALID_PARAMETER
        return;
      }
    }
    bufferAddr += bufferPage<<14;

    for (uint8_t currFunc = 0; currFunc<funcCount; currFunc++)
    {
      uint8_t* bufferStart = hostMem->memGetRaw(bufferAddr+1);

      uint8_t funcCode = *(bufferStart-1);
      uint8_t paramLen = TVC256::getFunctionParamSize(bufferStart, TVC256::tvc256k_funct_struct_array[funcCode].param_size);

     if (TVC256::tvc256k_funct_struct_array[funcCode].func)
     {
        /*printf("Multi Func call: %d/%d %02X params at %04x len %02x\n",
               currFunc+1,funcCount,funcCode,bufferAddr, paramLen);*/

        lastFunctionResult = TVC256::tvc256k_funct_struct_array[funcCode].func(bufferStart);
        //printf("Func res:  %02X\n", lastFunctionResult);
        if (lastFunctionResult)
        {
          lastFunctionResult = currFunc;
          break;
        }
        bufferAddr += paramLen+1;
     }
     else
     {
       lastFunctionResult = currFunc + 0x80;
       break;
     }
    }
  }

  uint8_t SpriteExt::readNamedPort(bool secondary)
  {
     uint8_t retval = 0xFF;
     uint8_t portAddr = secondary ? io_port_values[SPRITEEXT_SEC_REG_INDEX] : io_port_values[SPRITEEXT_REG_INDEX];

     switch (portAddr)
     {
       // Clear on read
       case REG_SPRITE_SP_COLLISION_LOW:
         retval = namedPortValues[portAddr];
         namedPortValues[REG_SPRITE_SP_COLLISION_LOW ] = 0;
         namedPortValues[REG_SPRITE_SP_COLLISION_HIGH] = 0;
         break;
       case REG_SPRITE_BG_COLLISION_LOW:
         retval = namedPortValues[portAddr];
         namedPortValues[REG_SPRITE_BG_COLLISION_LOW ] = 0;
         namedPortValues[REG_SPRITE_BG_COLLISION_HIGH] = 0;
         break;
       /* Ja, meg a REG_Y. Annak is mennie kell hozzá.
A HSYNC után az 21, aztán minden látható sorban növekszik egyel. Az első sorban 21. Körbefordul, majd megáll. A HSYNC után újrakezdődik. */
       // TODO: is this correct?
       case REG_SCREEN_Y:
         retval = (uint8_t) curLine - 6;
         break;
       case REG_FUNCTION_EXECUTE:
         if (functionResultDelay)
         {
           functionResultDelay = false;
           retval = namedPortValues[REG_FUNCTION_EXECUTE];
         }
         else
          retval = 0xFF;
         break;
       case REG_FUNCTION_RESULT:
         retval = lastFunctionResult;
         break;
       case REG_FUNCTION_MULTI_EXECUTE:
         retval = lastMultiFunctionResult;
         break;
       default:
         // Video related ports are read instantly (lot of TODO here)
         if (portAddr <= REG_SCREEN_MAXY)
            retval = namedPortValues[portAddr];
         else if (namedPortMasks[portAddr] != 0xfe)
            retval = namedPortValues[portAddr];
         else
            retval = 0xFF;
         break;
     }
    // Increment register index after operation and store result for debug reads
    if (secondary)
    {
      io_port_values[SPRITEEXT_SEC_REG_INDEX] += io_port_values[SPRITEEXT_SEC_REG_INCREMENT];
      io_port_values[SPRITEEXT_SEC_REG_ACCESS] = retval;
    }
    else
    {
      io_port_values[SPRITEEXT_REG_INDEX] += io_port_values[SPRITEEXT_REG_INCREMENT];
      io_port_values[SPRITEEXT_REG_ACCESS] = retval;
    }

    return retval;
  }

  void SpriteExt::writeNamedPort(bool secondary, uint8_t value)
  {
     uint8_t portAddr = secondary ? io_port_values[SPRITEEXT_SEC_REG_INDEX] : io_port_values[SPRITEEXT_REG_INDEX];
     
     // Read-only / unused register: no-op
     if (namedPortMasks[portAddr] == 0xff || namedPortMasks[portAddr] == 0xfe)
        return;
     // Apply mask to prevent illegal values
     if (namedPortMasks[portAddr])
        value = value & namedPortMasks[portAddr];

     //printf("Port %x write, val %x\n", portAddr, value);
     switch (portAddr)
     {
       // Note: rest of mouse handling is done in TVC64VM::ioPortReadCallback
       // to avoid passing emulated mouse data
       case REG_USB_MOUSE_SPEED:
         namedPortValues[REG_USB_MOUSE_SPEED] = value;
         updateMouseSpeed(value);
       break;
       case REG_MEMORY_P2:
       case REG_MEMORY_P3:
       case REG_MEMORY_MAP_8M_P2_HIGH:
       case REG_MEMORY_MAP_8M_P3_HIGH:
       case REG_MEMORY_ROM_PAGE:
         namedPortValues[portAddr] = value;
         break;
       case REG_MEMORY_MAP_8M_P2_LOW:
         namedPortValues[portAddr] = value;
         namedPortValues[REG_MEMORY_P2] = SPRITEEXT_MEM_PAGE_PSRAM_P2;
         break;
       case REG_MEMORY_MAP_8M_P3_LOW:
         namedPortValues[portAddr] = value;
         namedPortValues[REG_MEMORY_P3] = SPRITEEXT_MEM_PAGE_PSRAM_P3;
         break;
       case REG_FUNCTION_EXECUTE:
         namedPortValues[REG_FUNCTION_EXECUTE] = value;
         lastFunctionResult = 0xff;
         executeFunction(value, false);
         break;
       case REG_FUNCTION_MULTI_EXECUTE:
         namedPortValues[REG_FUNCTION_MULTI_EXECUTE] = value;
         lastMultiFunctionResult = 0xff;
         executeMultiFunction(value);
         break;
       case REG_USB_MSC_CMD:
         namedPortValues[REG_USB_MSC_CMD] = 0; // function becomes immediately ready
         lastFunctionResult = 0xff;
         executeFunction(value + 0x80, true);
         break;
       // Combined enable/disable registers.
       // Note: these are delayed on real HW
       case REG_SPRITE_FOREGROUND_LOW:
         namedPortValues[portAddr] = value;
         for (int i = 0; i< 8; i++)
         {
            namedPortValues[REG_SPRITE_FOREGROUND + i] = value & (1<<i) ? 1 : 0;
         }
       break;
       case REG_SPRITE_FOREGROUND_HIGH:
         namedPortValues[portAddr] = value;
         for (int i = 0; i< 8; i++)
         {
            namedPortValues[REG_SPRITE_FOREGROUND + 8 + i] = value & (1<<i) ? 1 : 0;
         }
         break;
       case REG_SPRITE_ENABLE_LOW:
         namedPortValues[portAddr] = value;
         for (int i = 0; i< 8; i++)
         {
            namedPortValues[REG_SPRITE_ENABLE + i] = value & (1<<i) ? 1 : 0;
         }
       break;
       case REG_SPRITE_ENABLE_HIGH:
         namedPortValues[portAddr] = value;
         for (int i = 0; i< 8; i++)
         {
            namedPortValues[REG_SPRITE_ENABLE + 8 + i] = value & (1<<i) ? 1 : 0;
         }
         break;
       case REG_SPRITE_COLORMODE_LOW:
         namedPortValues[portAddr] = value;
         for (int i = 0; i< 8; i++)
         {
            namedPortValues[REG_SPRITE_COLORMODE + i] = value & (1<<i) ? 1 : 0;
         }
       break;
       case REG_SPRITE_COLORMODE_HIGH:
         namedPortValues[portAddr] = value;
         for (int i = 0; i< 8; i++)
         {
            namedPortValues[REG_SPRITE_COLORMODE + 8 + i] = value & (1<<i) ? 1 : 0;
         }
         break;
       case REG_SCREEN_SCROLL_X:
         namedPortValues[portAddr] = value;
         scrollX = value & 0x07;
         scrollBorderX = value & 0x80;
         break;
       case REG_SCREEN_SCROLL_Y:
         namedPortValues[portAddr] = value;
         scrollY = value & 0x07;
         scrollBorderY = value & 0x80;
         break;
       case REG_FUNCTION_BITMAP_BASE:
         if (value < 0xFF)
           value &= 0x03;
         namedPortValues[portAddr] = value;
         break;
       default:
         // Video related ports are written instantly (lot of TODO here)
         if (portAddr <= REG_SCREEN_MAXY)
            namedPortValues[portAddr] = value;

         if (portAddr >= REG_SID_BASE && portAddr <= REG_SID_LAST)
            namedPortValues[portAddr] = value;

         if (portAddr == REG_FUNCTION_PARAM_START)
            namedPortValues[portAddr] = value;

         // Update bits of combined registers separately
         if (portAddr >= REG_SPRITE_FOREGROUND && portAddr <= REG_SPRITE_FOREGROUND + SPRITEEXT_SPRITE_MAX)
         {
            if (portAddr < REG_SPRITE_FOREGROUND + 0x08)
               UPD_BIT(namedPortValues[REG_SPRITE_FOREGROUND_LOW ], portAddr - REG_SPRITE_FOREGROUND,        value);
            else
               UPD_BIT(namedPortValues[REG_SPRITE_FOREGROUND_HIGH], portAddr - REG_SPRITE_FOREGROUND - 0x08, value);
         }
         else if (portAddr >= REG_SPRITE_ENABLE && portAddr <= REG_SPRITE_ENABLE + SPRITEEXT_SPRITE_MAX)
         {
            if (portAddr < REG_SPRITE_ENABLE     + 0x08)
               UPD_BIT(namedPortValues[REG_SPRITE_ENABLE_LOW     ], portAddr - REG_SPRITE_ENABLE,            value);
            else
               UPD_BIT(namedPortValues[REG_SPRITE_ENABLE_HIGH    ], portAddr - REG_SPRITE_ENABLE     - 0x08, value);
         }
         else if (portAddr >= REG_SPRITE_COLORMODE && portAddr <= REG_SPRITE_COLORMODE + SPRITEEXT_SPRITE_MAX)
         {
            if (portAddr < REG_SPRITE_COLORMODE  + 0x08)
               UPD_BIT(namedPortValues[REG_SPRITE_COLORMODE_LOW  ], portAddr - REG_SPRITE_COLORMODE,         value);
            else
               UPD_BIT(namedPortValues[REG_SPRITE_COLORMODE_HIGH ], portAddr - REG_SPRITE_COLORMODE  - 0x08, value);
         }
     }

  // Increment register index after operation
  if (secondary)
    io_port_values[SPRITEEXT_SEC_REG_INDEX] += io_port_values[SPRITEEXT_SEC_REG_INCREMENT];
  else
    io_port_values[SPRITEEXT_REG_INDEX] += io_port_values[SPRITEEXT_REG_INCREMENT];

  updateAnyGfxEnabled();

  }

  uint8_t SpriteExt::readNamedPortDebug(uint8_t portIndex)
  {
     if (namedPortMasks[portIndex] == 0xfe)
       return 0xFF;
     return namedPortValues[portIndex];
  }

  void SpriteExt::writeNamedPortDebug(uint8_t portIndex, uint8_t value)
  {
     if (namedPortMasks[portIndex] == 0xff || namedPortMasks[portIndex] == 0xfe)
      return;
     if (namedPortMasks[portIndex])
        value = value & namedPortMasks[portIndex];
     namedPortValues[portIndex] = value;
  }

  void SpriteExt::updateMouseSpeed(uint8_t binValue)
  {
     // Special format: top 2 bits whole + bottom 5(!) bits fraction
     mouse_speed = ((binValue & 0xC0) >> 6) + (float)(binValue & 0x1F) * 1/32;
  }

  // Speed shortcut: if there isn't any gfx enhancement enabled, whole updateLine can be skipped
  void SpriteExt::updateAnyGfxEnabled()
  {
     for (int i=0; i<16; i++)
     {
      if (namedPortValues[REG_SPRITE_ENABLE + i])
      {
        anyGfxEnabled = true;
        return;
      }      
     }
     anyGfxEnabled = (bool) namedPortValues[REG_SCREEN_VIDEOMODE];
     // Scroll in itself is not changing anything if there is no sprite / overlay
  }
  
  // Sprite handling. Note that "slot" consists of 16 pixels, but in the full PAL resolution
  // to process transparency correctly also in case of graphics 2,
  // while sprites only support vertical 256 pixels, so each result pixel is doubled
  void SpriteExt::updateSlotWithSprite(uint8_t *buf, uint8_t currSlot, size_t spriteNum)
  {
     for (size_t j=0; j<8; j++)
     {
        int spritePosX = (currSlot * 16 + j*2 -
               (namedPortValues[REG_SPRITE_X+spriteNum*2+1]*256 + namedPortValues[REG_SPRITE_X+spriteNum*2] - 24)*2)/2;
        if (spritePosX < 0 || spritePosX > 23)
         continue;
        int spritePosY = curLine - scrollY - SPRITEEXT_FIRST_LINE - 
                (namedPortValues[REG_SPRITE_Y+spriteNum*2+1]*256 + namedPortValues[REG_SPRITE_Y+spriteNum*2] - 21);
        if (spritePosY < 0 || spritePosY > 20)
         continue;
        // 2-color sprite: one line of 24 pixels is 3 bytes, bitmapped, color from register
        if (namedPortValues[REG_SPRITE_COLORMODE + spriteNum] == 0)
        {
           uint32_t spriteBaseAddr  = 
                      ((TVC256_FASTRAM_START_SEGMENT+namedPortValues[REG_SPRITE_BASE_ADDR])<<14) + 
                      namedPortValues[REG_SPRITE_PHASE+spriteNum] * 0x40 +
                      spritePosY * 3;
           uint32_t spriteBits = hostMem->readRaw(spriteBaseAddr) << 16 | hostMem->readRaw(spriteBaseAddr+1) << 8 | hostMem->readRaw(spriteBaseAddr+2);
           if (spriteBits & (uint32_t)(1 << (23-spritePosX)))
           {
              // Treat transparent sprite color as black
              buf[j*2] = buf[j*2+1] = i4ToTVCRGB(
                 namedPortValues[REG_SPRITE_COLOR+spriteNum] == SPRITEEXT_TRANSPARENT_COLOR ? 0x0 : namedPortValues[REG_SPRITE_COLOR+spriteNum],
                 buf[j*2]);
              SET_BIT(sprite_active_pixels[spriteNum],j*2  );
              SET_BIT(sprite_active_pixels[spriteNum],j*2+1);
           }
        // 16-color sprite: one line of 24 pixels is 12 bytes, one per nibble incl. color w/transparency
        } else {
           uint32_t spriteBaseAddr  = 
                      ((TVC256_FASTRAM_START_SEGMENT+namedPortValues[REG_SPRITE_BASE_ADDR])<<14) + 
                      namedPortValues[REG_SPRITE_PHASE+spriteNum] * 0x100 +
                      spritePosY * 12 + (spritePosX >> 1);
           uint8_t spriteBits = (spritePosX) % 2 ? (hostMem->readRaw(spriteBaseAddr)) & 0x0F : (hostMem->readRaw(spriteBaseAddr)>>4) & 0x0F;
           buf[j*2    ] = i4ToTVCRGB(spriteBits, buf[j*2    ]);
           buf[j*2 + 1] = i4ToTVCRGB(spriteBits, buf[j*2 + 1]);
           if (spriteBits != SPRITEEXT_TRANSPARENT_COLOR)
           {
              SET_BIT(sprite_active_pixels[spriteNum],j*2  );
              SET_BIT(sprite_active_pixels[spriteNum],j*2+1);
           }
        }
     }
  }

  // Handle one slot (16 PAL "pixels"), in-place overwrite pixels with overlay content where needed.
  void SpriteExt::updateSlotWithGfx(size_t outPos, uint8_t currSlot)
  {
     // can be maybe simplified later as transparency can be handled once
     uint8_t * buf = &overlayBuffer[0];
     for (size_t i=0; i<16; i++)
     {
        sprite_active_pixels[i] = 0;
        overlayBuffer[i] = SPRITEEXT_TRANSPARENT_COLOR;
        if (currSlot == 0)
         overlayBufferPrev[i] = SPRITEEXT_TRANSPARENT_COLOR;
     }
     backgr_active_pixels = 0;

     // Scroll border top/bottom
     if (scrollBorderY && (curLine - SPRITEEXT_FIRST_LINE < 8 || namedPortValues[REG_SCREEN_MAXY] + SPRITEEXT_FIRST_LINE - curLine < 8))
     {
        for (size_t i=0; i<16; i++)
        {
          buf = &buf_[outPos];
          buf[i] = i4ToTVCRGB(namedPortValues[REG_SCREEN_BORDER_COLOR],0x00);
        }
        // No collision detection either under top/down scroll border - same as emulated HW
        return;
     }

     for (size_t i=0; i<16; i++)
     {
        if (namedPortValues[REG_SPRITE_ENABLE+i] && !namedPortValues[REG_SPRITE_FOREGROUND+i])
        {
           updateSlotWithSprite(buf, currSlot, i);
        }
        else
        {
           sprite_active_pixels[i] = 0;
        }
     }

     if (curLine - scrollY < SPRITEEXT_FIRST_LINE)
     {
        // do not draw background on the top if there is scroll down
     }
     // Bitmap mode: one nibble (half byte) -- one pixel
     else if (namedPortValues[REG_SCREEN_VIDEOMODE] == REG_SCREEN_VIDEOMODE_BITMAP)
     {
        uint32_t baseAddr = 
              ((TVC256_FASTRAM_START_SEGMENT + namedPortValues[REG_SCREEN_BITMAP_BASE_ADDR]*2)<<14) + 
              (curLine - scrollY - SPRITEEXT_FIRST_LINE) * 128 + currSlot*4;
        buf[ 0] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr)     & 0xF0) >> 4), buf[ 0], &backgr_active_pixels,  0);
        buf[ 1] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr)     & 0xF0) >> 4), buf[ 1], &backgr_active_pixels,  1);
        buf[ 2] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr)     & 0x0F)     ), buf[ 2], &backgr_active_pixels,  2);
        buf[ 3] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr)     & 0x0F)     ), buf[ 3], &backgr_active_pixels,  3);
        buf[ 4] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr + 1) & 0xF0) >> 4), buf[ 4], &backgr_active_pixels,  4);
        buf[ 5] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr + 1) & 0xF0) >> 4), buf[ 5], &backgr_active_pixels,  5);
        buf[ 6] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr + 1) & 0x0F)     ), buf[ 6], &backgr_active_pixels,  6);
        buf[ 7] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr + 1) & 0x0F)     ), buf[ 7], &backgr_active_pixels,  7);
        buf[ 8] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr + 2) & 0xF0) >> 4), buf[ 8], &backgr_active_pixels,  8);
        buf[ 9] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr + 2) & 0xF0) >> 4), buf[ 9], &backgr_active_pixels,  9);
        buf[10] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr + 2) & 0x0F)     ), buf[10], &backgr_active_pixels, 10);
        buf[11] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr + 2) & 0x0F)     ), buf[11], &backgr_active_pixels, 11);
        buf[12] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr + 3) & 0xF0) >> 4), buf[12], &backgr_active_pixels, 12);
        buf[13] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr + 3) & 0xF0) >> 4), buf[13], &backgr_active_pixels, 13);
        buf[14] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr + 3) & 0x0F)     ), buf[14], &backgr_active_pixels, 14);
        buf[15] = i4ToTVCRGB_coll(((hostMem->readRaw(baseAddr + 3) & 0x0F)     ), buf[15], &backgr_active_pixels, 15);
     }
     // 2-color char mode: char value points to font definition, if bit is set then use color map
     else if (namedPortValues[REG_SCREEN_VIDEOMODE] == REG_SCREEN_VIDEOMODE_CHAR2)
     {
      div_t charLine = div(curLine - scrollY - SPRITEEXT_FIRST_LINE, 8);
      uint32_t charAddr  = (TVC256_FASTRAM_START_SEGMENT<<14) + 
                            namedPortValues[REG_SCREEN_SCREEN_BASE_ADDR]*0x400 +
                            charLine.quot * 32 + currSlot;
      uint8_t charVal    = hostMem->readRaw(charAddr);
      uint32_t colorAddr = (TVC256_FASTRAM_START_SEGMENT<<14) +
                            namedPortValues[REG_SCREEN_SCREEN_COLOR_BASE_ADDR]*0x400 +
                            charLine.quot * 32 + currSlot;
      uint8_t colorVal   = hostMem->readRaw(colorAddr);
      uint32_t fontAddr  = (TVC256_FASTRAM_START_SEGMENT<<14) +
                            namedPortValues[REG_SCREEN_FONT_BASE_ADDR]*0x800 +
                            charVal * 8 + charLine.rem;
      uint8_t fontVal = hostMem->readRaw(fontAddr);
      buf[ 0] = fontVal & 0x80 ? i4ToTVCRGB_coll(colorVal,buf[ 0], &backgr_active_pixels,  0) : buf[ 0];
      buf[ 1] = fontVal & 0x80 ? i4ToTVCRGB_coll(colorVal,buf[ 1], &backgr_active_pixels,  1) : buf[ 1];
      buf[ 2] = fontVal & 0x40 ? i4ToTVCRGB_coll(colorVal,buf[ 2], &backgr_active_pixels,  2) : buf[ 2];
      buf[ 3] = fontVal & 0x40 ? i4ToTVCRGB_coll(colorVal,buf[ 3], &backgr_active_pixels,  3) : buf[ 3];
      buf[ 4] = fontVal & 0x20 ? i4ToTVCRGB_coll(colorVal,buf[ 4], &backgr_active_pixels,  4) : buf[ 4];
      buf[ 5] = fontVal & 0x20 ? i4ToTVCRGB_coll(colorVal,buf[ 5], &backgr_active_pixels,  5) : buf[ 5];
      buf[ 6] = fontVal & 0x10 ? i4ToTVCRGB_coll(colorVal,buf[ 6], &backgr_active_pixels,  6) : buf[ 6];
      buf[ 7] = fontVal & 0x10 ? i4ToTVCRGB_coll(colorVal,buf[ 7], &backgr_active_pixels,  7) : buf[ 7];
      buf[ 8] = fontVal & 0x08 ? i4ToTVCRGB_coll(colorVal,buf[ 8], &backgr_active_pixels,  8) : buf[ 8];
      buf[ 9] = fontVal & 0x08 ? i4ToTVCRGB_coll(colorVal,buf[ 9], &backgr_active_pixels,  9) : buf[ 9];
      buf[10] = fontVal & 0x04 ? i4ToTVCRGB_coll(colorVal,buf[10], &backgr_active_pixels, 10) : buf[10];
      buf[11] = fontVal & 0x04 ? i4ToTVCRGB_coll(colorVal,buf[11], &backgr_active_pixels, 11) : buf[11];
      buf[12] = fontVal & 0x02 ? i4ToTVCRGB_coll(colorVal,buf[12], &backgr_active_pixels, 12) : buf[12];
      buf[13] = fontVal & 0x02 ? i4ToTVCRGB_coll(colorVal,buf[13], &backgr_active_pixels, 13) : buf[13];
      buf[14] = fontVal & 0x01 ? i4ToTVCRGB_coll(colorVal,buf[14], &backgr_active_pixels, 14) : buf[14];
      buf[15] = fontVal & 0x01 ? i4ToTVCRGB_coll(colorVal,buf[15], &backgr_active_pixels, 15) : buf[15];
    }
    // 16-color char mode: char value points to font definition, one nibble (half byte) of font definition -- one pixel
    else if (namedPortValues[REG_SCREEN_VIDEOMODE] == REG_SCREEN_VIDEOMODE_CHAR16)
    {
      div_t charLine = div(curLine - scrollY - SPRITEEXT_FIRST_LINE, 8);
      uint32_t charAddr  = (TVC256_FASTRAM_START_SEGMENT<<14) + 
                            namedPortValues[REG_SCREEN_SCREEN_BASE_ADDR]*0x400 +
                            charLine.quot * 32 + currSlot;
      uint8_t charVal    = hostMem->readRaw(charAddr);
      uint32_t fontAddr  = (TVC256_FASTRAM_START_SEGMENT<<14) +
                            namedPortValues[REG_SCREEN_FONT_BASE_ADDR]*0x800 +
                            charVal * 8 * 4 + charLine.rem * 4;
      uint8_t fontVal;
      fontVal = ((hostMem->readRaw(fontAddr  ) & 0xF0)>>4);
      buf[ 0] = i4ToTVCRGB_coll(fontVal, buf[ 0], &backgr_active_pixels,  0);
      buf[ 1] = i4ToTVCRGB_coll(fontVal, buf[ 1], &backgr_active_pixels,  1);

      fontVal = ((hostMem->readRaw(fontAddr  ) & 0x0F));
      buf[ 2] = i4ToTVCRGB_coll(fontVal, buf[ 2], &backgr_active_pixels,  2);
      buf[ 3] = i4ToTVCRGB_coll(fontVal, buf[ 3], &backgr_active_pixels,  3);

      fontVal = ((hostMem->readRaw(fontAddr+1) & 0xF0)>>4);
      buf[ 4] = i4ToTVCRGB_coll(fontVal, buf[ 4], &backgr_active_pixels,  4);
      buf[ 5] = i4ToTVCRGB_coll(fontVal, buf[ 5], &backgr_active_pixels,  5);

      fontVal = ((hostMem->readRaw(fontAddr+1) & 0x0F));
      buf[ 6] = i4ToTVCRGB_coll(fontVal, buf[ 6], &backgr_active_pixels,  6);
      buf[ 7] = i4ToTVCRGB_coll(fontVal, buf[ 7], &backgr_active_pixels,  7);

      fontVal = ((hostMem->readRaw(fontAddr+2) & 0xF0)>>4);
      buf[ 8] = i4ToTVCRGB_coll(fontVal, buf[ 8], &backgr_active_pixels,  8);
      buf[ 9] = i4ToTVCRGB_coll(fontVal, buf[ 9], &backgr_active_pixels,  9);

      fontVal = ((hostMem->readRaw(fontAddr+2) & 0x0F));
      buf[10] = i4ToTVCRGB_coll(fontVal, buf[10], &backgr_active_pixels, 10);
      buf[11] = i4ToTVCRGB_coll(fontVal, buf[11], &backgr_active_pixels, 11);

      fontVal = ((hostMem->readRaw(fontAddr+3) & 0xF0)>>4);
      buf[12] = i4ToTVCRGB_coll(fontVal, buf[12], &backgr_active_pixels, 12);
      buf[13] = i4ToTVCRGB_coll(fontVal, buf[13], &backgr_active_pixels, 13);

      fontVal = ((hostMem->readRaw(fontAddr+3) & 0x0F));
      buf[14] = i4ToTVCRGB_coll(fontVal, buf[14], &backgr_active_pixels, 14);
      buf[15] = i4ToTVCRGB_coll(fontVal, buf[15], &backgr_active_pixels, 15);
    }

     // Repeat sprite calc for foreground
     for (size_t i=0; i<16; i++)
     {
        if (namedPortValues[REG_SPRITE_ENABLE+i] && namedPortValues[REG_SPRITE_FOREGROUND+i])
        {
           updateSlotWithSprite(buf, currSlot, i);
        }
     }

     // Update sprite collision registers
     for (size_t i=0; i<16; i++)
     {
        if (!sprite_active_pixels[i])
           continue;
        if (sprite_active_pixels[i] & backgr_active_pixels)
        {
           if (i<8)
           {
             SET_BIT(namedPortValues[REG_SPRITE_BG_COLLISION_LOW], i  );
           }
           else
           {
             SET_BIT(namedPortValues[REG_SPRITE_BG_COLLISION_HIGH],i-8);
           }
        }
        for (size_t j=i+1; j<16; j++)
        {
           if(sprite_active_pixels[i] & sprite_active_pixels[j])
           {
              if (i<8)
              {
                 SET_BIT(namedPortValues[REG_SPRITE_SP_COLLISION_LOW], i  );
              }
              else
              {
                 SET_BIT(namedPortValues[REG_SPRITE_SP_COLLISION_HIGH],i-8);
              }
              if (j<8)
              {
                 SET_BIT(namedPortValues[REG_SPRITE_SP_COLLISION_LOW], j  );
              }
              else
              {
                 SET_BIT(namedPortValues[REG_SPRITE_SP_COLLISION_HIGH],j-8);
              }
              //printf("Sprite collision: %d vs. %d\n",i,j);
           }
        }
     }
     // Combine the overlay buffer (which may be horizontally shifted) with the 
     buf = &buf_[outPos];
     for (size_t i=0; i<16; i++)
     {
        if (scrollBorderX && (currSlot == 0 || currSlot == 31))
        {
           buf[i] = i4ToTVCRGB(namedPortValues[REG_SCREEN_BORDER_COLOR],0x00);
        }
        else if (i<scrollX*2)
        {
           buf[i] = overlayBufferPrev[16-scrollX*2 + i] == SPRITEEXT_TRANSPARENT_COLOR ? 
              buf[i]:overlayBufferPrev[16-scrollX*2 + i];
        }
        else
        {
           buf[i] = overlayBuffer[i - scrollX*2] == SPRITEEXT_TRANSPARENT_COLOR ? 
              buf[i]:overlayBuffer[i - scrollX*2];
        }
      }
      for (size_t i=0; i<16; i++)
         overlayBufferPrev[i] = overlayBuffer[i];

  }

  const uint8_t* SpriteExt::combineLine(const uint8_t *buf, size_t *nBytes, uint8_t vsyncCnt, uint8_t *irqState)
  {

    const unsigned char *bufp = buf;
    const uint8_t *endp = buf + *nBytes;
    size_t outPos = 0;
    size_t currSlotPlus = 0;
    size_t curLineOffset = 0;
    if (namedPortValues[REG_SCREEN_MAXY] < REG_SCREEN_MAXY_DEFAULT)
    {
      curLineOffset = (REG_SCREEN_MAXY_DEFAULT - namedPortValues[REG_SCREEN_MAXY]) >> 1;
    }

    if (vsyncCnt>0)
    {
      curLine = 0;
      curLineOrig = 0;
    }
    else
    {
      curLineOrig++;
      if (curLineOrig >= curLineOffset)
        curLine = curLineOrig - curLineOffset;
    }

    if (curLineOrig == (uint8_t) (namedPortValues[REG_SCREEN_MAXY] + SPRITEEXT_FIRST_LINE))
    {
       if ((namedPortValues[REG_SPRITE_BG_COLLISION_LOW ] & namedPortValues[REG_SPRITE_BG_IRQMASK_LOW ]) ||
           (namedPortValues[REG_SPRITE_BG_COLLISION_HIGH] & namedPortValues[REG_SPRITE_BG_IRQMASK_HIGH]) ||
           (namedPortValues[REG_SPRITE_SP_COLLISION_LOW ] & namedPortValues[REG_SPRITE_SP_IRQMASK_LOW ]) ||
           (namedPortValues[REG_SPRITE_SP_COLLISION_HIGH] & namedPortValues[REG_SPRITE_SP_IRQMASK_HIGH]))
       {
          /*printf("interrupt set: bg %02x %02x %02x %02x sp %02x %02x %02x %02x\n",
           namedPortValues[REG_SPRITE_BG_COLLISION_LOW ], namedPortValues[REG_SPRITE_BG_IRQMASK_LOW ],
           namedPortValues[REG_SPRITE_BG_COLLISION_HIGH], namedPortValues[REG_SPRITE_BG_IRQMASK_HIGH],
           namedPortValues[REG_SPRITE_SP_COLLISION_LOW ], namedPortValues[REG_SPRITE_SP_IRQMASK_LOW ],
           namedPortValues[REG_SPRITE_SP_COLLISION_HIGH], namedPortValues[REG_SPRITE_SP_IRQMASK_HIGH]);*/
          // IRQ from slot 3
          *irqState |= 1<<3;
       }
    }
    if (!(*nBytes) || curLine < SPRITEEXT_FIRST_LINE || curLine > namedPortValues[REG_SCREEN_MAXY] + SPRITEEXT_FIRST_LINE || !anyGfxEnabled)
      return buf;

   // Note: line pixels are according to PAL (768).
    do {
      switch (bufp[0]) {
      // Several modes do not occur in content area (or at all in case of TVC), those can be just copied
      case 0x00:                        // 16 pixel blank coded on 1 byte
        do {
            buf_[outPos] = 0x00;
          bufp = bufp + 1;
          outPos++;
          if (bufp >= endp)
            break;
        } while (bufp[0] == 0x00);
        break;
      case 0x01:                        // 1x16 pixel, 256 colors coded on 2 bytes -- border
        do {
           std::memcpy(&(buf_[outPos]), bufp, 2);
          bufp = bufp + 2;
          outPos += 2;
          if (bufp >= endp)
            break;
        } while (bufp[0] == 0x01);
        break;
      case 0x02:                        // 2x8 pixels, 256 colors coded on 3 bytes -- not used for TVC
        do {
           std::memcpy(&(buf_[outPos]), bufp, 3);
          bufp = bufp + 3;
          outPos += 3;
          if (bufp >= endp)
            break;
        } while (bufp[0] == 0x02);
        break;
      case 0x03:                        // 8x2 pixels, 2 colors coded on 4 bytes -- not used for TVC
        do {
           std::memcpy(&(buf_[outPos]), bufp, 4);

          bufp = bufp + 4;
          outPos += 4;
          if (bufp >= endp)
            break;
        } while (bufp[0] == 0x03);
        break;
      // To simplify the overlay logic, convert all content modes to a new mode 0x09 which can cover 
      // all resolution with 256 colors (16 would be enough for TVC, but let's not complicate it)
      // This way, overlay pixel calculation logic can be done only once for all modes.
      case 0x04:                        // 4x4 pixels, 256 colors coded on 5 bytes -- TVC 16 color mode
        do {
            currSlotPlus++;
            buf_[outPos] = 0x09;
            buf_[outPos +  1] = bufp[1];
            buf_[outPos +  2] = bufp[1];
            buf_[outPos +  3] = bufp[1];
            buf_[outPos +  4] = bufp[1];
            buf_[outPos +  5] = bufp[2];
            buf_[outPos +  6] = bufp[2];
            buf_[outPos +  7] = bufp[2];
            buf_[outPos +  8] = bufp[2];
            buf_[outPos +  9] = bufp[3];
            buf_[outPos + 10] = bufp[3];
            buf_[outPos + 11] = bufp[3];
            buf_[outPos + 12] = bufp[3];
            buf_[outPos + 13] = bufp[4];
            buf_[outPos + 14] = bufp[4];
            buf_[outPos + 15] = bufp[4];
            buf_[outPos + 16] = bufp[4];
            
            updateSlotWithGfx(outPos+1, currSlotPlus - 1);
            bufp    +=  5;
            outPos  += 17;
            *nBytes += 12;

          if (bufp >= endp)
            break;
        } while (bufp[0] == 0x04);
        break;
      case 0x06:                        // 2*8*2 pixels, 2*2 colors coded on 7 bytes -- TVC 2 color mode
        do {
            currSlotPlus++;
            unsigned char c0 = bufp[1];
            unsigned char c1 = bufp[2];
            unsigned char b = bufp[3];
            buf_[outPos] = 0x09;
            buf_[outPos+1] = (b & 0x80) ? c1 : c0;
            buf_[outPos+2] = (b & 0x40) ? c1 : c0;
            buf_[outPos+3] = (b & 0x20) ? c1 : c0;
            buf_[outPos+4] = (b & 0x10) ? c1 : c0;
            buf_[outPos+5] = (b & 0x08) ? c1 : c0;
            buf_[outPos+6] = (b & 0x04) ? c1 : c0;
            buf_[outPos+7] = (b & 0x02) ? c1 : c0;
            buf_[outPos+8] = (b & 0x01) ? c1 : c0;
            c0 = bufp[4];
            c1 = bufp[5];
            b = bufp[6];
            buf_[outPos+ 9] = (b & 0x80) ? c1 : c0;
            buf_[outPos+10] = (b & 0x40) ? c1 : c0;
            buf_[outPos+11] = (b & 0x20) ? c1 : c0;
            buf_[outPos+12] = (b & 0x10) ? c1 : c0;
            buf_[outPos+13] = (b & 0x08) ? c1 : c0;
            buf_[outPos+14] = (b & 0x04) ? c1 : c0;
            buf_[outPos+15] = (b & 0x02) ? c1 : c0;
            buf_[outPos+16] = (b & 0x01) ? c1 : c0;

            updateSlotWithGfx(outPos+1, currSlotPlus - 1);
            bufp    +=  7;
            outPos  += 17;
            *nBytes += 10;

          if (bufp >= endp)
            break;
        } while (bufp[0] == 0x06);
        break;
      case 0x08:                        // 8*2 pixels, 256 colors coded on 9 bytes -- TVC 4 color mode
        do {
            currSlotPlus++;
            buf_[outPos] = 0x09;
            buf_[outPos +  1] = bufp[1];
            buf_[outPos +  2] = bufp[1];
            buf_[outPos +  3] = bufp[2];
            buf_[outPos +  4] = bufp[2];
            buf_[outPos +  5] = bufp[3];
            buf_[outPos +  6] = bufp[3];
            buf_[outPos +  7] = bufp[4];
            buf_[outPos +  8] = bufp[4];
            buf_[outPos +  9] = bufp[5];
            buf_[outPos + 10] = bufp[5];
            buf_[outPos + 11] = bufp[6];
            buf_[outPos + 12] = bufp[6];
            buf_[outPos + 13] = bufp[7];
            buf_[outPos + 14] = bufp[7];
            buf_[outPos + 15] = bufp[8];
            buf_[outPos + 16] = bufp[8];
            
            updateSlotWithGfx(outPos+1, currSlotPlus - 1);
            bufp    +=  9;
            outPos  += 17;
            *nBytes +=  8;

          if (bufp >= endp)
            break;
        } while (bufp[0] == 0x08);
        break;
      default:                          // invalid flag byte
        do {
          buf_[outPos++] = 0x00;
        } while (outPos < sizeof(buf_));
        break;
      }
    } while (bufp < endp && outPos < *nBytes);
    return &buf_[0];
  }

  void SpriteExt::write2dfxPort(uint8_t portIndex, uint8_t value)
  {
    if (portIndex == TWODFX_COMMAND_PORT)
    {
      twodfx_emu_write_f8(twodfx_emu_instance, value);
      io_port_values[0] = value;
    }
    else if (portIndex == TWODFX_PARAMETER_PORT)
    {
      twodfx_emu_write_f9(twodfx_emu_instance, value);
      io_port_values[1] = value;
    }
  }

  uint8_t SpriteExt::read2dfxPort(uint8_t portIndex)
  {
    if (portIndex == TWODFX_COMMAND_PORT)
      return twodfx_emu_read_f8(twodfx_emu_instance);
    else
      return 0xFF;
  }

  uint8_t SpriteExt::read2dfxPortDebug(uint8_t portIndex)
  {
    if (portIndex == TWODFX_COMMAND_PORT)
      return io_port_values[0];
    else
      return io_port_values[1];
  }

  void SpriteExt::write2dfxPortDebug(uint8_t portIndex, uint8_t value)
  {

  }

  // Handle one slot (16 PAL "pixels"), in-place overwrite pixels with overlay content where needed.
  void SpriteExt::updateSlotWithGfx2dfx(size_t outPos, uint8_t currSlot, uint8_t *bufOvl, uint8_t *bufExtc, bool hiRes, const uint8_t* palette)
  {
     uint8_t *buf = &buf_[outPos];
     if (hostVmIsTVC)
     {
       for (size_t i=0; i<16; i+=2)
       {
         buf[i+1] = bufExtc[i+1] != 0 ? extcConvTable2DFX[bufOvl[i+1] & 0x0F] : buf[i+1];
         if (hiRes)
           buf[i]   = bufExtc[i] != 0 ? extcConvTable2DFX[bufOvl[i] & 0x0F] : buf[i];
         else
         {
           buf[i] = buf[i+1];
         }
       }
     } else {
       for (size_t i=0; i<16; i+=2)
       {
         // TODO: Nick current LPT palette conversion
         buf[i+1] = bufExtc[i+1] != 0 ? palette[bufOvl[i+1] & 0x0F] : buf[i+1];
         buf[i]   = bufExtc[i]   != 0 ? palette[bufOvl[i]   & 0x0F] : buf[i];
       }
     }
  }

  const uint8_t* SpriteExt::combineLine2dfx(const uint8_t *buf, size_t *nBytes, uint8_t vsyncCnt, uint8_t *irqState, const uint8_t* nickPalette)
  {

    const unsigned char *bufp = buf;
    const uint8_t *endp = buf + *nBytes;
    uint8_t colorBuf[800];
    uint8_t extcBuf[800];
    size_t outPos = 0;
    size_t currSlotPlus = 0; // this is absolute slot in case of 2dfx, not only the visible area
    size_t colorBufOffs, lineOffs, lineMax;
    memset(colorBuf,0,sizeof(colorBuf));
    memset(extcBuf,0,sizeof(extcBuf));
    if (hostVmIsTVC)
    {
      colorBufOffs = 2;
      lineOffs = 19;
      lineMax = TWODFX_EMU_TVC_VIDEO_H + lineOffs;
    }
    else
    {
      colorBufOffs = 28;
      lineOffs = 18;
      lineMax =  TWODFX_EMU_VIDEO_H_MAX + lineOffs;
    }

    if (vsyncCnt>0)
    {
      if (curLine > 0)
        twodfx_emu_vsync(twodfx_emu_instance);
      curLine = 0;
    }
    else 
      curLine++;

    // TODO: twodfx_emu_is_active
    if (!(*nBytes) ||
        !(twodfx_emu_instance))
      return buf;

    // Set interrupt if needed. IRQ arrives from TVC slot 2, same as with TVC256++
    if (irqState && twodfx_emu_irq_asserted(twodfx_emu_instance))
      *irqState |= 1<<3;

    // Fixed offsets, slightly different for TVC and EP
   if (curLine >= lineOffs && curLine <= lineMax)
     twodfx_emu_overlay_line(twodfx_emu_instance,0,curLine-lineOffs,&colorBuf[colorBufOffs], &extcBuf[colorBufOffs], 768);

   // Note: line pixels are according to PAL (768).
    do {
      switch (bufp[0]) {
      // Several modes do not occur in content area, those can be just copied
      // Not calling updateSlotWithGfx2dfx also ensures those areas stay intact, just as with hardware
      case 0x00:                        // 16 pixel blank coded on 1 byte
        do {
            buf_[outPos] = 0x00;
          bufp = bufp + 1;
          outPos++;
          currSlotPlus++;
          if (bufp >= endp)
            break;
        } while (bufp[0] == 0x00);
        break;
      case 0x01:                        // 1x16 pixel, 256 colors coded on 2 bytes -- border
        do {
           std::memcpy(&(buf_[outPos]), bufp, 2);
          bufp = bufp + 2;
          outPos += 2;
          currSlotPlus++;
          if (bufp >= endp)
            break;
        } while (bufp[0] == 0x01);
        break;
      // To simplify the overlay logic, convert all content modes to a new mode 0x09 which can cover 
      // all resolution with 256 colors (16 would be enough for TVC, but let's not complicate it)
      // This way, overlay pixel calculation logic can be done only once for all modes.
      case 0x02:                        // 2x8 pixels, 256 colors coded on 3 bytes
        do {
            currSlotPlus++;
            buf_[outPos] = 0x09;
            buf_[outPos +  1] = bufp[1];
            buf_[outPos +  2] = bufp[1];
            buf_[outPos +  3] = bufp[1];
            buf_[outPos +  4] = bufp[1];
            buf_[outPos +  5] = bufp[1];
            buf_[outPos +  6] = bufp[1];
            buf_[outPos +  7] = bufp[1];
            buf_[outPos +  8] = bufp[1];
            buf_[outPos +  9] = bufp[2];
            buf_[outPos + 10] = bufp[2];
            buf_[outPos + 11] = bufp[2];
            buf_[outPos + 12] = bufp[2];
            buf_[outPos + 13] = bufp[2];
            buf_[outPos + 14] = bufp[2];
            buf_[outPos + 15] = bufp[2];
            buf_[outPos + 16] = bufp[2];
            updateSlotWithGfx2dfx(outPos+1, currSlotPlus - 1, &colorBuf[(currSlotPlus-1)*16], &extcBuf[(currSlotPlus-1)*16], false, nickPalette);

            bufp = bufp + 3;
            outPos  += 17;
            *nBytes += 14;
          if (bufp >= endp)
            break;
        } while (bufp[0] == 0x02);
        break;
      case 0x03:                        // 8x2 pixels, 2 colors coded on 4 bytes
        do {
            currSlotPlus++;
            unsigned char c0 = bufp[1];
            unsigned char c1 = bufp[2];
            unsigned char b = bufp[3];
            buf_[outPos] = 0x09;
            buf_[outPos+ 1] = buf_[outPos+ 2] = (b & 0x80) ? c1 : c0;
            buf_[outPos+ 3] = buf_[outPos+ 4] = (b & 0x40) ? c1 : c0;
            buf_[outPos+ 5] = buf_[outPos+ 6] = (b & 0x20) ? c1 : c0;
            buf_[outPos+ 7] = buf_[outPos+ 8] = (b & 0x10) ? c1 : c0;
            buf_[outPos+ 9] = buf_[outPos+10] = (b & 0x08) ? c1 : c0;
            buf_[outPos+11] = buf_[outPos+12] = (b & 0x04) ? c1 : c0;
            buf_[outPos+13] = buf_[outPos+14] = (b & 0x02) ? c1 : c0;
            buf_[outPos+15] = buf_[outPos+16] = (b & 0x01) ? c1 : c0;
            updateSlotWithGfx2dfx(outPos+1, currSlotPlus - 1, &colorBuf[(currSlotPlus-1)*16], &extcBuf[(currSlotPlus-1)*16], false, nickPalette);
            bufp    +=  4;
            outPos  += 17;
            *nBytes += 13;

          if (bufp >= endp)
            break;
        } while (bufp[0] == 0x03);
        break;
      case 0x04:                        // 4x4 pixels, 256 colors coded on 5 bytes
        do {
            currSlotPlus++;
            buf_[outPos] = 0x09;
            buf_[outPos +  1] = bufp[1];
            buf_[outPos +  2] = bufp[1];
            buf_[outPos +  3] = bufp[1];
            buf_[outPos +  4] = bufp[1];
            buf_[outPos +  5] = bufp[2];
            buf_[outPos +  6] = bufp[2];
            buf_[outPos +  7] = bufp[2];
            buf_[outPos +  8] = bufp[2];
            buf_[outPos +  9] = bufp[3];
            buf_[outPos + 10] = bufp[3];
            buf_[outPos + 11] = bufp[3];
            buf_[outPos + 12] = bufp[3];
            buf_[outPos + 13] = bufp[4];
            buf_[outPos + 14] = bufp[4];
            buf_[outPos + 15] = bufp[4];
            buf_[outPos + 16] = bufp[4];
            
            updateSlotWithGfx2dfx(outPos+1, currSlotPlus - 1, &colorBuf[(currSlotPlus-1)*16], &extcBuf[(currSlotPlus-1)*16], false, nickPalette);
            bufp    +=  5;
            outPos  += 17;
            *nBytes += 12;

          if (bufp >= endp)
            break;
        } while (bufp[0] == 0x04);
        break;
      case 0x06:                        // 2*8*2 pixels, 2*2 colors coded on 7 bytes
        do {
            currSlotPlus++;
            unsigned char c0 = bufp[1];
            unsigned char c1 = bufp[2];
            unsigned char b = bufp[3];
            buf_[outPos] = 0x09;
            buf_[outPos+1] = (b & 0x80) ? c1 : c0;
            buf_[outPos+2] = (b & 0x40) ? c1 : c0;
            buf_[outPos+3] = (b & 0x20) ? c1 : c0;
            buf_[outPos+4] = (b & 0x10) ? c1 : c0;
            buf_[outPos+5] = (b & 0x08) ? c1 : c0;
            buf_[outPos+6] = (b & 0x04) ? c1 : c0;
            buf_[outPos+7] = (b & 0x02) ? c1 : c0;
            buf_[outPos+8] = (b & 0x01) ? c1 : c0;
            c0 = bufp[4];
            c1 = bufp[5];
            b = bufp[6];
            buf_[outPos+ 9] = (b & 0x80) ? c1 : c0;
            buf_[outPos+10] = (b & 0x40) ? c1 : c0;
            buf_[outPos+11] = (b & 0x20) ? c1 : c0;
            buf_[outPos+12] = (b & 0x10) ? c1 : c0;
            buf_[outPos+13] = (b & 0x08) ? c1 : c0;
            buf_[outPos+14] = (b & 0x04) ? c1 : c0;
            buf_[outPos+15] = (b & 0x02) ? c1 : c0;
            buf_[outPos+16] = (b & 0x01) ? c1 : c0;

            updateSlotWithGfx2dfx(outPos+1, currSlotPlus - 1, &colorBuf[(currSlotPlus-1)*16], &extcBuf[(currSlotPlus-1)*16], true, nickPalette);
            bufp    +=  7;
            outPos  += 17;
            *nBytes += 10;

          if (bufp >= endp)
            break;
        } while (bufp[0] == 0x06);
        break;
      case 0x08:                        // 8*2 pixels, 256 colors coded on 9 bytes
        do {
            currSlotPlus++;
            buf_[outPos] = 0x09;
            buf_[outPos +  1] = bufp[1];
            buf_[outPos +  2] = bufp[1];
            buf_[outPos +  3] = bufp[2];
            buf_[outPos +  4] = bufp[2];
            buf_[outPos +  5] = bufp[3];
            buf_[outPos +  6] = bufp[3];
            buf_[outPos +  7] = bufp[4];
            buf_[outPos +  8] = bufp[4];
            buf_[outPos +  9] = bufp[5];
            buf_[outPos + 10] = bufp[5];
            buf_[outPos + 11] = bufp[6];
            buf_[outPos + 12] = bufp[6];
            buf_[outPos + 13] = bufp[7];
            buf_[outPos + 14] = bufp[7];
            buf_[outPos + 15] = bufp[8];
            buf_[outPos + 16] = bufp[8];
            
            updateSlotWithGfx2dfx(outPos+1, currSlotPlus - 1, &colorBuf[(currSlotPlus-1)*16], &extcBuf[(currSlotPlus-1)*16], false, nickPalette);
            bufp    +=  9;
            outPos  += 17;
            *nBytes +=  8;

          if (bufp >= endp)
            break;
        } while (bufp[0] == 0x08);
        break;
      default:                          // invalid flag byte
        do {
          buf_[outPos++] = 0x00;
        } while (outPos < sizeof(buf_));
        break;
      }
    } while (bufp < endp && outPos < *nBytes);

    return &buf_[0];
  }

  void SpriteExt::hsync()
  {
    twodfx_emu_hsync(twodfx_emu_instance, curLine);
  }


  // --------------------------------------------------------------------------

  class ChunkType_SpriteExtSnapshot : public Ep128Emu::File::ChunkTypeHandler {
   private:
    SpriteExt&  ref;
   public:
    ChunkType_SpriteExtSnapshot(SpriteExt& ref_)
      : Ep128Emu::File::ChunkTypeHandler(),
        ref(ref_)
    {
    }
    virtual ~ChunkType_SpriteExtSnapshot()
    {
    }
    virtual Ep128Emu::File::ChunkType getChunkType() const
    {
      return Ep128Emu::File::EP128EMU_CHUNKTYPE_SPRITEEXT_STATE;
    }
    virtual void processChunk(Ep128Emu::File::Buffer& buf)
    {
      ref.loadState(buf);
    }
  };

  void SpriteExt::saveState(Ep128Emu::File::Buffer& buf)
  {
    buf.setPosition(0);
    buf.writeUInt32(0x01000001U);       // version number
    buf.writeBoolean(spriteExt_enabled);
  }

  void SpriteExt::saveState(Ep128Emu::File& f)
  {
    Ep128Emu::File::Buffer  buf;
    this->saveState(buf);
    f.addChunk(Ep128Emu::File::EP128EMU_CHUNKTYPE_SPRITEEXT_STATE, buf);
  }

  void SpriteExt::loadState(Ep128Emu::File::Buffer& buf)
  {
    buf.setPosition(0);
    // check version number
    unsigned int  version = buf.readUInt32();
    if (version != 0x01000001U) {
      buf.setPosition(buf.getDataSize());
      throw Ep128Emu::Exception("incompatible spriteext snapshot format");
    }
    try {
      // reset the interface as most registers are not saved in the snapshot
      this->reset(1);
      // load saved state
      setEnabled(buf.readBoolean());
    }
    catch (...) {
      // reset spriteext
      this->reset(2);
      throw;
    }
  }

  void SpriteExt::registerChunkType(Ep128Emu::File& f)
  {
    ChunkType_SpriteExtSnapshot *p;
    p = new ChunkType_SpriteExtSnapshot(*this);
    try {
      f.registerChunkType(p);
    }
    catch (...) {
      delete p;
      throw;
    }
  }

}       // namespace Ep128

