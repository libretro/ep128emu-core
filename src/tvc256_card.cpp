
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


// TVC-only adaptation of Zoltan Balogh standalone f01a4c9a; no second 2DFX core.
#include "tvc256_card.hpp"
#include "tvcmem.hpp"
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <vector>
#define BIT_IS_SET(p,n) (p) |  (1 << (n))
#define SET_BIT(p,n) (p) |=  (1 << (n))
#define CLR_BIT(p,n) (p) &= ~(1 << (n))
#define UPD_BIT(p,n,v) if ((v)) (p) |=  (1 << (n)); else (p) &= ~(1 << (n))

namespace TVC64 {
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

  static const uint8_t i4ConvTable[16] = {
    // I0,R0 + B0,G0 - B1,G0 - B0,G1 - B1,G1
    0x00, 0x03, 0x30, 0x33,
    // I0,R1 + B0,G0 - B1,G0 - B0,G1 - B1,G1
    0x0C, 0x0F, 0x3C, 0x3F,
    // I1,R0 + B0,G0 - B1,G0 - B0,G1 - B1,G1
    0xC0, 0xC3, 0xF0, 0xF3,
    // I1,R1 + B0,G0 - B1,G0 - B0,G1 - B1,G1
    0xCC, 0xCF, 0xFC, 0xFF };

  // Convert one 4-bit 16-color value to a 8-bit TVCemu specific format
  // except when color is transparent - then fall back to provided value
  uint8_t TVC256Card::i4ToTVCRGB(uint8_t val, uint8_t transparent_val)
  {
    // igrb with double bits - see TVCVideo::convertPixelToRGB
    if (val == SPRITEEXT_TRANSPARENT_COLOR)
      return transparent_val;
    return i4ConvTable[val & 0x0F];
  }

  // Same as i4ToTVCRGB, but set collision bit if there is no transparency
  uint8_t TVC256Card::i4ToTVCRGB_coll(uint8_t val, uint8_t transparent_val, uint16_t *collision_mask, size_t collision_bit)
  {
    // igrb with double bits - see TVCVideo::convertPixelToRGB
    if (val == SPRITEEXT_TRANSPARENT_COLOR)
      return transparent_val;
    SET_BIT(*collision_mask,collision_bit);
    return i4ConvTable[val & 0x0F];
  }

  uint8_t TVC256Card::readNamedPort(bool secondary)
  {
     uint8_t retval = 0xFF;
     uint8_t portAddr = secondary ? io_port_values[SPRITEEXT_SEC_REG_INDEX] : io_port_values[SPRITEEXT_REG_INDEX];

     switch (portAddr)
     {
       case REG_DRIVE_SELECT: retval=iomemRAM[0x10];break;
       case REG_DRIVE_PSRAM_VALID: retval=iomemRAM[0x24];break;
       case REG_DRIVE_DSK_VALID: retval=iomemRAM[0x25];break;
       case REG_USB_MOUSE_DX: retval=uint8_t(std::max(-128,std::min(127,int(-mouseX*mouse_speed)))); mouseX=0; break;
       case REG_USB_MOUSE_DY: retval=uint8_t(std::max(-128,std::min(127,int(-mouseY*mouse_speed)))); mouseY=0; break;
       case REG_USB_MOUSE_BUTTONS: retval=mouseButtons; break;
       case REG_USB_MOUSE_DW: retval=mouseWheel; mouseWheel=0; break;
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
         // Multi-function commands complete synchronously; status and result
         // are separate registers, just as on the card.
         retval = 0xff;
         break;
       default:
#ifdef ENABLE_RESID
         if(sid&&sidModel&&portAddr>=REG_SID_BASE&&portAddr<=REG_SID_LAST){retval=sid->read(uint8_t(portAddr-REG_SID_BASE));break;}
#endif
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

  void TVC256Card::writeNamedPort(bool secondary, uint8_t value)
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
       case REG_DRIVE_SELECT: iomemRAM[0x10]=value&3;break;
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
         namedPortValues[REG_MEMORY_P2] = 0x10;
         break;
       case REG_MEMORY_MAP_8M_P3_LOW:
         namedPortValues[portAddr] = value;
         namedPortValues[REG_MEMORY_P3] = 0x11;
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

         if (portAddr >= REG_SID_BASE && portAddr <= REG_SID_LAST) {
            namedPortValues[portAddr] = value;
#ifdef ENABLE_RESID
            if(sid && sidModel){sidActive=true;sid->write(uint8_t(portAddr-REG_SID_BASE),value);}
#endif
         }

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

  void TVC256Card::updateMouseSpeed(uint8_t binValue)
  {
     // Special format: top 2 bits whole + bottom 5(!) bits fraction
     mouse_speed = ((binValue & 0xC0) >> 6) + (float)(binValue & 0x1F) * 1/32;
  }

  // Speed shortcut: if there isn't any gfx enhancement enabled, whole updateLine can be skipped
  void TVC256Card::updateAnyGfxEnabled()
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
  void TVC256Card::updateSlotWithSprite(uint8_t *buf, uint8_t currSlot, size_t spriteNum)
  {
     for (size_t j=0; j<8; j++)
     {
        int spritePosX = (int(currSlot) * 16 + int(j)*2 -
               (namedPortValues[REG_SPRITE_X+spriteNum*2+1]*256 + namedPortValues[REG_SPRITE_X+spriteNum*2] - 24)*2)/2;
        if (spritePosX < 0 || spritePosX > 23)
         continue;
        int spritePosY = int(curLine) - int(scrollY) - SPRITEEXT_FIRST_LINE -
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
           uint32_t spriteBits = hostMem->readTVC256Fast(spriteBaseAddr) << 16 | hostMem->readTVC256Fast(spriteBaseAddr+1) << 8 | hostMem->readTVC256Fast(spriteBaseAddr+2);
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
           uint8_t spriteBits = (spritePosX) % 2 ? (hostMem->readTVC256Fast(spriteBaseAddr)) & 0x0F : (hostMem->readTVC256Fast(spriteBaseAddr)>>4) & 0x0F;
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
  void TVC256Card::updateSlotWithGfx(size_t outPos, uint8_t currSlot)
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
     if (scrollBorderY && (curLine - SPRITEEXT_FIRST_LINE < 8 || std::min<unsigned>(240, namedPortValues[REG_SCREEN_MAXY]) + SPRITEEXT_FIRST_LINE - curLine <= 8))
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

     if (curLine < scrollY + SPRITEEXT_FIRST_LINE)
     {
        // do not draw background on the top if there is scroll down
     }
     // Bitmap mode: one nibble (half byte) -- one pixel
     else if (namedPortValues[REG_SCREEN_VIDEOMODE] == REG_SCREEN_VIDEOMODE_BITMAP)
     {
        uint32_t baseAddr =
              ((TVC256_FASTRAM_START_SEGMENT + namedPortValues[REG_SCREEN_BITMAP_BASE_ADDR]*2)<<14) +
              (curLine - scrollY - SPRITEEXT_FIRST_LINE) * 128 + currSlot*4;
        buf[ 0] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr)     & 0xF0) >> 4), buf[ 0], &backgr_active_pixels,  0);
        buf[ 1] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr)     & 0xF0) >> 4), buf[ 1], &backgr_active_pixels,  1);
        buf[ 2] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr)     & 0x0F)     ), buf[ 2], &backgr_active_pixels,  2);
        buf[ 3] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr)     & 0x0F)     ), buf[ 3], &backgr_active_pixels,  3);
        buf[ 4] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr + 1) & 0xF0) >> 4), buf[ 4], &backgr_active_pixels,  4);
        buf[ 5] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr + 1) & 0xF0) >> 4), buf[ 5], &backgr_active_pixels,  5);
        buf[ 6] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr + 1) & 0x0F)     ), buf[ 6], &backgr_active_pixels,  6);
        buf[ 7] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr + 1) & 0x0F)     ), buf[ 7], &backgr_active_pixels,  7);
        buf[ 8] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr + 2) & 0xF0) >> 4), buf[ 8], &backgr_active_pixels,  8);
        buf[ 9] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr + 2) & 0xF0) >> 4), buf[ 9], &backgr_active_pixels,  9);
        buf[10] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr + 2) & 0x0F)     ), buf[10], &backgr_active_pixels, 10);
        buf[11] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr + 2) & 0x0F)     ), buf[11], &backgr_active_pixels, 11);
        buf[12] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr + 3) & 0xF0) >> 4), buf[12], &backgr_active_pixels, 12);
        buf[13] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr + 3) & 0xF0) >> 4), buf[13], &backgr_active_pixels, 13);
        buf[14] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr + 3) & 0x0F)     ), buf[14], &backgr_active_pixels, 14);
        buf[15] = i4ToTVCRGB_coll(((hostMem->readTVC256Fast(baseAddr + 3) & 0x0F)     ), buf[15], &backgr_active_pixels, 15);
     }
     // 2-color char mode: char value points to font definition, if bit is set then use color map
     else if (namedPortValues[REG_SCREEN_VIDEOMODE] == REG_SCREEN_VIDEOMODE_CHAR2)
     {
      div_t charLine = div(curLine - scrollY - SPRITEEXT_FIRST_LINE, 8);
      uint32_t charAddr  = (TVC256_FASTRAM_START_SEGMENT<<14) +
                            namedPortValues[REG_SCREEN_SCREEN_BASE_ADDR]*0x400 +
                            charLine.quot * 32 + currSlot;
      uint8_t charVal    = hostMem->readTVC256Fast(charAddr);
      uint32_t colorAddr = (TVC256_FASTRAM_START_SEGMENT<<14) +
                            namedPortValues[REG_SCREEN_SCREEN_COLOR_BASE_ADDR]*0x400 +
                            charLine.quot * 32 + currSlot;
      uint8_t colorVal   = hostMem->readTVC256Fast(colorAddr);
      uint32_t fontAddr  = (TVC256_FASTRAM_START_SEGMENT<<14) +
                            namedPortValues[REG_SCREEN_FONT_BASE_ADDR]*0x800 +
                            charVal * 8 + charLine.rem;
      uint8_t fontVal = hostMem->readTVC256Fast(fontAddr);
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
      uint8_t charVal    = hostMem->readTVC256Fast(charAddr);
      uint32_t fontAddr  = (TVC256_FASTRAM_START_SEGMENT<<14) +
                            namedPortValues[REG_SCREEN_FONT_BASE_ADDR]*0x800 +
                            charVal * 8 * 4 + charLine.rem * 4;
      uint8_t fontVal;
      fontVal = ((hostMem->readTVC256Fast(fontAddr  ) & 0xF0)>>4);
      buf[ 0] = i4ToTVCRGB_coll(fontVal, buf[ 0], &backgr_active_pixels,  0);
      buf[ 1] = i4ToTVCRGB_coll(fontVal, buf[ 1], &backgr_active_pixels,  1);

      fontVal = ((hostMem->readTVC256Fast(fontAddr  ) & 0x0F));
      buf[ 2] = i4ToTVCRGB_coll(fontVal, buf[ 2], &backgr_active_pixels,  2);
      buf[ 3] = i4ToTVCRGB_coll(fontVal, buf[ 3], &backgr_active_pixels,  3);

      fontVal = ((hostMem->readTVC256Fast(fontAddr+1) & 0xF0)>>4);
      buf[ 4] = i4ToTVCRGB_coll(fontVal, buf[ 4], &backgr_active_pixels,  4);
      buf[ 5] = i4ToTVCRGB_coll(fontVal, buf[ 5], &backgr_active_pixels,  5);

      fontVal = ((hostMem->readTVC256Fast(fontAddr+1) & 0x0F));
      buf[ 6] = i4ToTVCRGB_coll(fontVal, buf[ 6], &backgr_active_pixels,  6);
      buf[ 7] = i4ToTVCRGB_coll(fontVal, buf[ 7], &backgr_active_pixels,  7);

      fontVal = ((hostMem->readTVC256Fast(fontAddr+2) & 0xF0)>>4);
      buf[ 8] = i4ToTVCRGB_coll(fontVal, buf[ 8], &backgr_active_pixels,  8);
      buf[ 9] = i4ToTVCRGB_coll(fontVal, buf[ 9], &backgr_active_pixels,  9);

      fontVal = ((hostMem->readTVC256Fast(fontAddr+2) & 0x0F));
      buf[10] = i4ToTVCRGB_coll(fontVal, buf[10], &backgr_active_pixels, 10);
      buf[11] = i4ToTVCRGB_coll(fontVal, buf[11], &backgr_active_pixels, 11);

      fontVal = ((hostMem->readTVC256Fast(fontAddr+3) & 0xF0)>>4);
      buf[12] = i4ToTVCRGB_coll(fontVal, buf[12], &backgr_active_pixels, 12);
      buf[13] = i4ToTVCRGB_coll(fontVal, buf[13], &backgr_active_pixels, 13);

      fontVal = ((hostMem->readTVC256Fast(fontAddr+3) & 0x0F));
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


TVC256Card::TVC256Card(Memory& m):hostMem(&m) { reset(true); }
void TVC256Card::reset(bool cold) {
  hostIO.close();
#ifdef ENABLE_RESID
  if(sid)sid->reset();sidActive=false;sidPhase=0;sidOut=0;
#endif
  if(cold) {
    std::memset(io_port_values,0xff,sizeof(io_port_values));
    std::memset(namedPortValues,0,sizeof(namedPortValues));
    std::memset(iomemRAM,0,sizeof(iomemRAM));
    io_port_values[SPRITEEXT_REG_INCREMENT]=io_port_values[SPRITEEXT_SEC_REG_INCREMENT]=1;
    namedPortValues[REG_SCREEN_BITMAP_BASE_ADDR]=REG_SCREEN_BITMAP_BASE_ADDR_DEFAULT;
    namedPortValues[REG_SCREEN_SCREEN_BASE_ADDR]=REG_SCREEN_SCREEN_BASE_ADDR_DEFAULT;
    namedPortValues[REG_SCREEN_SCREEN_COLOR_BASE_ADDR]=REG_SCREEN_SCREEN_COLOR_BASE_ADDR_DEFAULT;
    namedPortValues[REG_SCREEN_FONT_BASE_ADDR]=REG_SCREEN_FONT_BASE_ADDR_DEFAULT;
    namedPortValues[REG_MEMORY_P2]=REG_MEMORY_P2_DEFAULT; namedPortValues[REG_MEMORY_P3]=REG_MEMORY_P3_DEFAULT;
    namedPortValues[REG_FUNCTION_BITMAP_BASE]=REG_FUNCTION_BITMAP_BASE_DEFAULT;
    namedPortValues[REG_USB_MOUSE_SPEED]=REG_USB_MOUSE_SPEED_DEFAULT;
    namedPortValues[REG_FW_VERSION_MINOR]=REG_FW_VERSION_MINOR_DEFAULT;
    namedPortValues[REG_MEMORY_PSRAM_SIZE_IN_MB]=REG_MEMORY_PSRAM_SIZE_IN_MB_DEFAULT;
    namedPortValues[REG_DRIVE_FLASH_VALID]=REG_DRIVE_FLASH_VALID_DEFAULT;
    namedPortValues[REG_USB_INIT]=REG_USB_INIT_DEFAULT;
  }
  namedPortValues[REG_SCREEN_MAXY]=REG_SCREEN_MAXY_DEFAULT;
  namedPortValues[REG_SCREEN_VIDEOMODE]=0;
  namedPortValues[REG_SCREEN_SCROLL_X]=namedPortValues[REG_SCREEN_SCROLL_Y]=0;
  namedPortValues[REG_SID_BASE+24]=0;
  for(int n=0;n<16;n++) namedPortValues[REG_SPRITE_ENABLE+n]=0;
  for(int n=REG_SPRITE_ENABLE_LOW;n<=REG_SPRITE_ENABLE_HIGH;n++)namedPortValues[n]=0;
  for(int n=REG_SPRITE_SP_COLLISION_LOW;n<=REG_SPRITE_BG_COLLISION_HIGH;n++)namedPortValues[n]=0;
  fnState=TVC256FunctionState();
  curLine=curLineOrig=scrollX=scrollY=0;scrollBorderX=scrollBorderY=false;
  mouseX=mouseY=0;mouseButtons=mouseWheel=0;functionResultDelay=false;lastFunctionResult=lastMultiFunctionResult=0xff;
  std::memset(overlayBuffer,8,16);std::memset(overlayBufferPrev,8,16);std::memset(sprite_active_pixels,0,sizeof(sprite_active_pixels));backgr_active_pixels=0;
  updateMouseSpeed(namedPortValues[REG_USB_MOUSE_SPEED]);updateAnyGfxEnabled();
}
uint8_t TVC256Card::readPort(uint8_t p) {
  p&=15;
  if(p==1||p==5)return readNamedPort(p==5);
  return debugPort(p);
}
uint8_t TVC256Card::debugPort(uint8_t p) const {
  p&=15;switch(p){case 0:case 1:case 2:case 4:case 5:case 6:return io_port_values[p];default:return 255;}
}
void TVC256Card::writePort(uint8_t p,uint8_t v) {
  p&=15;switch(p){case 0:case 2:case 4:case 6:io_port_values[p]=v;break;
  case 1:case 5:writeNamedPort(p==5,v);hostMem->setPaging(hostMem->getPaging());break;default:break;}
}
void TVC256Card::mouse(int8_t dx,int8_t dy,uint8_t buttons,uint8_t wheel) {
  mouseX=std::max(-128,std::min(127,mouseX+int(dx)));mouseY=std::max(-128,std::min(127,mouseY+int(dy)));mouseButtons=buttons;int w=int(int8_t(mouseWheel))+((wheel&1)?1:0)-((wheel&2)?1:0);mouseWheel=uint8_t(std::max(-8,std::min(7,w)));
}
uint8_t TVC256Card::readIOMEM(uint16_t a) const {
  a&=0x1fff;if(a>=0x1800)return iomemRAM[a-0x1800];
  return hostMem->readRaw((0x05u<<14) | ((namedPortValues[REG_MEMORY_ROM_PAGE]&1u)<<13) | a);
}
void TVC256Card::writeIOMEM(uint16_t a,uint8_t v){a&=0x1fff;if(a>=0x1800)iomemRAM[a-0x1800]=v;}
bool TVC256Card::parameterRange(uint32_t& a,size_t& len) const {
  unsigned param=namedPortValues[REG_FUNCTION_PARAM_START],page=param<128?2:3;
  unsigned regv=namedPortValues[page==2?REG_MEMORY_P2:REG_MEMORY_P3],seg;
  if(regv<=15)seg=0xe8+regv;else if(regv==(page==2?0x10:0x11))seg=0x68+(namedPortValues[page==2?REG_MEMORY_MAP_8M_P2_LOW:REG_MEMORY_MAP_8M_P3_LOW]&127);else if(regv==255)seg=page==2?0xfa:0xfb;else return false;
  if(!hostMem->isSegmentRAM(uint8_t(seg)))return false;
  unsigned off=(param*128)&0x3fff;a=(seg<<14)+off;len=16384-off;return true;
}
uint8_t TVC256Card::runFunction(uint8_t code,uint32_t a,size_t avail,size_t& consumed){
  std::vector<uint8_t> buf(avail+4,0);for(size_t i=0;i<avail;i++)buf[i]=hostMem->readRaw(a+uint32_t(i));
  consumed=tvc256ParameterSize(code,buf.data(),avail);if(consumed==size_t(-1))return 0x93;
  std::vector<uint8_t> before(buf.begin(),buf.begin()+consumed);
  uint8_t result=tvc256Function(*hostMem,namedPortValues,fnState,code,buf.data(),consumed);
  for(size_t i=0;i<consumed;i++)if(buf[i]!=before[i])hostMem->writeRaw(a+uint32_t(i),buf[i]);return result;
}
void TVC256Card::executeFunction(uint8_t code,bool iomem){
  functionResultDelay=true;lastFunctionResult=0x93;uint32_t a;size_t len,used;
  if(code>=0x81 && code<=0x93){
    if(iomemRAM[0x10]==1||iomemRAM[0x10]==3){lastFunctionResult=0x85;return;}
    std::vector<uint8_t> in,out;
    if(iomem){in.assign(iomemRAM+0x100,iomemRAM+0x200);lastFunctionResult=hostIO.call(*hostMem,code-0x80,in.data(),in.size(),out,true,0x600);if(!lastFunctionResult)std::copy(out.begin(),out.end(),iomemRAM+0x200);}
    else if(parameterRange(a,len)){in.resize(len);for(size_t i=0;i<len;i++)in[i]=hostMem->readRaw(a+uint32_t(i));lastFunctionResult=hostIO.call(*hostMem,code-0x80,in.data(),in.size(),out,false,len);if(!lastFunctionResult)for(size_t i=0;i<out.size();i++)hostMem->writeRaw(a+uint32_t(i),out[i]);}
  }else if(!iomem&&parameterRange(a,len))lastFunctionResult=runFunction(code,a,len,used);
}
void TVC256Card::executeMultiFunction(uint8_t count){
  uint32_t a;
  size_t len;
  lastFunctionResult = lastMultiFunctionResult = 0xff;
  if (!parameterRange(a, len))
    return;
  const uint32_t start = a;
  lastFunctionResult = 0;
  for (unsigned n = 0; n < count; ++n) {
    if (!len) {
      hostMem->writeRaw(start, 0x93);
      lastFunctionResult = uint8_t(n + 1);
      break;
    }
    const uint8_t code = hostMem->readRaw(a++);
    --len;
    if (!tvc256FunctionSupported(code)) {
      lastFunctionResult = uint8_t(0x80 + n + 1);
      break;
    }
    size_t used;
    const uint8_t result = runFunction(code, a, len, used);
    if (result) {
      hostMem->writeRaw(start, result);
      lastFunctionResult = uint8_t(n + 1);
      break;
    }
    a += uint32_t(used);
    len -= used;
  }
  // Retain the serialized result field for snapshot layout compatibility.
  lastMultiFunctionResult = lastFunctionResult;
}
// Decode exactly the native TVC line formats and emit the existing local 0x10 wire format.
// A malformed input is never expanded; all 48 output slots are bounded.
const uint8_t* TVC256Card::combineLine(const uint8_t* in,size_t* nBytes,uint8_t vsync,uint8_t* irq){
  const size_t height=std::min<unsigned>(240,namedPortValues[REG_SCREEN_MAXY]);
  size_t offset=(240-height)/2;
  if(vsync){curLine=curLineOrig=0;}else {curLineOrig++;if(curLineOrig>=offset)curLine=curLineOrig-offset;}
  if(curLineOrig==size_t(namedPortValues[REG_SCREEN_MAXY])+SPRITEEXT_FIRST_LINE&&irq){
    for(int n=0;n<4;n++)if(namedPortValues[REG_SPRITE_SP_COLLISION_LOW+n]&namedPortValues[REG_SPRITE_SP_IRQMASK_LOW+n]) *irq|=8;
  }
  if(!anyGfxEnabled||curLine<SPRITEEXT_FIRST_LINE||curLine>=height+SPRITEEXT_FIRST_LINE||!*nBytes)return in;
  size_t pos=0, out=0, slots=0, content=0;
  while(pos<*nBytes){uint8_t mode=in[pos];size_t len=size_t(mode)+1;
    if(mode!=0&&mode!=1&&mode!=2&&mode!=3&&mode!=4&&mode!=6&&mode!=8)return in;
    if(len>*nBytes-pos||++slots>48)return in;
    bool active=(mode==4||mode==6||mode==8);
    if(out+(active?17:len)>sizeof(buf_))return in;
    if(!active){std::memcpy(buf_+out,in+pos,len);out+=len;}
    else{buf_[out]=0x10;const uint8_t* p=in+pos+1;uint8_t* q=buf_+out+1;
      if(mode==4||mode==8){unsigned k=16/mode;for(unsigned i=0;i<16;i++)q[i]=p[i/k];}
      else{for(unsigned i=0;i<16;i++){const uint8_t* h=p+(i/8)*3;q[i]=h[(h[2]&(0x80>>(i&7)))?1:0];}}
      updateSlotWithGfx(out+1,uint8_t(content++));out+=17;
    }pos+=len;
  }
  *nBytes=out;return buf_;
}
#ifdef ENABLE_RESID
void TVC256Card::configureSID(int model,double l,double r){
  model=(model>=1&&model<=2)?model:0;
  sidVolL=int32_t(std::max(0.0,std::min(2.0,l))*1039.75);sidVolR=int32_t(std::max(0.0,std::min(2.0,r))*1039.75);
  if(model==sidModel)return;sidModel=uint8_t(model);sidActive=false;sidPhase=0;sidOut=0;
  if(!model){sid.reset();return;}if(!sid)sid.reset(new Ep128::SID(sidOut));sid->reset();sid->set_chip_model(model==1?Ep128::MOS6581:Ep128::MOS8580);
}
void TVC256Card::clockSID(size_t freq){if(!sidActive||!sid||!freq)return;sidPhase+=985337;while(sidPhase>=freq){sidPhase-=uint32_t(freq);sidOut=0;Ep128::SID::clockCallback(sid.get());}}
uint32_t TVC256Card::mixSID(uint32_t mono)const{if(!sidActive||!sid)return mono|(mono<<16);auto sample=[&](int32_t volume){const int64_t head=65535-std::min<uint32_t>(65535,mono);int64_t x=(int64_t(sidOut)*volume)/32768+head/2;return uint32_t(std::max<int64_t>(0,std::min<int64_t>(head,x))+mono);};return sample(sidVolL)|(sample(sidVolR)<<16);}
#endif
void TVC256Card::save(Ep128Emu::File::Buffer& b) const {
  if(hasHostIO())throw Ep128Emu::Exception("TVC256 host file/directory open: snapshot unavailable");
  b.writeUInt32(3);b.writeData(namedPortValues,256);b.writeData(io_port_values,16);b.writeData(iomemRAM,2048);
  b.writeUInt32(uint32_t(curLine));b.writeUInt32(uint32_t(curLineOrig));b.writeBoolean(functionResultDelay);b.writeByte(lastFunctionResult);b.writeByte(lastMultiFunctionResult);
  b.writeByte(uint8_t(mouseX));b.writeByte(uint8_t(mouseY));b.writeByte(mouseButtons);b.writeByte(mouseWheel);
  b.writeByte(fnState.textX);b.writeByte(fnState.textY);b.writeByte(fnState.textColor);b.writeByte(fnState.pen);
  b.writeString(hostIO.directory());
#ifdef ENABLE_RESID
  b.writeByte(sidModel);b.writeBoolean(sidActive);b.writeInt32(sidVolL);b.writeInt32(sidVolR);b.writeInt32(sidOut);b.writeUInt32(sidPhase);if(sidModel&&sid){Ep128Emu::File::Buffer sb;sid->saveState(sb);b.writeUInt32(uint32_t(sb.getDataSize()));b.writeData(sb.getData(),sb.getDataSize());}
#else
  b.writeByte(0);b.writeBoolean(false);b.writeInt32(0);b.writeInt32(0);b.writeInt32(0);b.writeUInt32(0);
#endif
}
void TVC256Card::load(Ep128Emu::File::Buffer& b){
  unsigned version=b.readUInt32();if(version<1||version>3)throw Ep128Emu::Exception("incompatible TVC256 state");
  for(unsigned n=0;n<256;n++)namedPortValues[n]=b.readByte();for(unsigned n=0;n<16;n++)io_port_values[n]=b.readByte();for(unsigned n=0;n<2048;n++)iomemRAM[n]=b.readByte();
  curLine=b.readUInt32();curLineOrig=b.readUInt32();if(curLine>1000000||curLineOrig>1000000)throw Ep128Emu::Exception("invalid TVC256 raster phase");
  functionResultDelay=b.readBoolean();lastFunctionResult=b.readByte();lastMultiFunctionResult=b.readByte();mouseX=int8_t(b.readByte());mouseY=int8_t(b.readByte());mouseButtons=b.readByte();mouseWheel=b.readByte();
  fnState=TVC256FunctionState();if(version>=2){fnState.textX=b.readByte();fnState.textY=b.readByte();fnState.textColor=b.readByte();fnState.pen=b.readByte();}
  if(version>=3){hostIO.restoreDirectory(b.readString());unsigned model=b.readByte();bool active=b.readBoolean();int32_t l=b.readInt32(),r=b.readInt32(),acc=b.readInt32();uint32_t phase=b.readUInt32();if(model>2||l<0||l>2080||r<0||r>2080||phase>2000000||(active&&!model))throw Ep128Emu::Exception("invalid TVC256 SID state");
#ifdef ENABLE_RESID
    configureSID(model,double(l)/1039.75,double(r)/1039.75);sidVolL=l;sidVolR=r;sidOut=acc;sidPhase=phase;sidActive=active;if(model){uint32_t n=b.readUInt32();if(n>65536||n>b.getDataSize()-b.getPosition())throw Ep128Emu::Exception("invalid TVC256 SID chunk length");std::vector<uint8_t> v(n);for(uint32_t i=0;i<n;i++)v[i]=b.readByte();Ep128Emu::File::Buffer sb(v.data(),v.size());sid->loadState(sb);}
#else
    if(model)throw Ep128Emu::Exception("TVC256 snapshot requires SID support");
#endif
  }
  scrollX=namedPortValues[REG_SCREEN_SCROLL_X]&7;scrollY=namedPortValues[REG_SCREEN_SCROLL_Y]&7;scrollBorderX=bool(namedPortValues[REG_SCREEN_SCROLL_X]&128);scrollBorderY=bool(namedPortValues[REG_SCREEN_SCROLL_Y]&128);updateMouseSpeed(namedPortValues[REG_USB_MOUSE_SPEED]);updateAnyGfxEnabled();
}
}
