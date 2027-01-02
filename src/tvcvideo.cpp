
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

#include "ep128emu.hpp"
#include "crtc6845.hpp"
#include "tvcvideo.hpp"

static const uint8_t  pixelConvTable_4[137] = {
   0,  2,  2,  0,   2,  0,  0,  0,   2,  0,  0,  0,   0,  0,  0,  0,
   1,  3,  0,  0,   0,  0,  0,  0,   0,  0,  0,  0,   0,  0,  0,  0,
   1,  0,  3,  0,   0,  0,  0,  0,   0,  0,  0,  0,   0,  0,  0,  0,
   0,  0,  0,  0,   0,  0,  0,  0,   0,  0,  0,  0,   0,  0,  0,  0,
   1,  0,  0,  0,   3,  0,  0,  0,   0,  0,  0,  0,   0,  0,  0,  0,
   0,  0,  0,  0,   0,  0,  0,  0,   0,  0,  0,  0,   0,  0,  0,  0,
   0,  0,  0,  0,   0,  0,  0,  0,   0,  0,  0,  0,   0,  0,  0,  0,
   0,  0,  0,  0,   0,  0,  0,  0,   0,  0,  0,  0,   0,  0,  0,  0,
   1,  0,  0,  0,   0,  0,  0,  0,   3
};

namespace TVC64 {

  void TVCVideo::drawLine(const uint8_t *buf, size_t nBytes)
  {
    (void) buf;
    (void) nBytes;
  }

  void TVCVideo::vsyncStateChange(bool newState, unsigned int currentSlot_)
  {
    (void) newState;
    (void) currentSlot_;
  }

  // --------------------------------------------------------------------------

  TVCVideo::TVCVideo(const CPC464::CRTC6845& crtc_,
                     const uint8_t *videoMemory_)
    : crtc(crtc_),
      lineBufPtr((uint8_t *) 0),
      hSyncCnt(-1),
      crtcHSyncCnt(0),
      crtcHSyncState(0),
      vSyncCnt(0),
      videoMemory(videoMemory_),
      lineBuf((uint8_t *) 0),
      borderColor(0x00),
      videoMode(0),
      hSyncLen(8),
      hSyncPos(10)
  {
    videoDelayBuf[0] = 0U;
    videoDelayBuf[1] = 0U;
#ifdef ENABLE_A02_2DFX
    memset(a02ExternalColourGate_, 0, sizeof(a02ExternalColourGate_));
#endif
    for (size_t i = 0; i < 4; i++)
      palette[i] = 0x00;
    lineBuf = reinterpret_cast<uint8_t *>(new uint32_t[112]);
    for (size_t i = 0; i < 448; i++)
      lineBuf[i] = uint8_t((~i) & 0x01);
    lineBufPtr = lineBuf;
  }

  TVCVideo::~TVCVideo()
  {
    delete[] reinterpret_cast<uint32_t *>(lineBuf);
  }

  void TVCVideo::convertPixelToRGB(uint8_t pixelValue,
                                   float& r, float& g, float& b)
  {
    r = float(int(bool(pixelValue & 0x0C)));
    g = float(int(bool(pixelValue & 0x30)));
    b = float(int(bool(pixelValue & 0x03)));
    if (!(pixelValue & 0xC0)) {
      r = r * (4.0f / 7.0f);
      g = g * (4.0f / 7.0f);
      b = b * (4.0f / 7.0f);
    }
  }

  void TVCVideo::setColor(uint8_t penNum, uint8_t c)
  {
    if (penNum & 0x04)
      borderColor = c & 0xAA;
    else
      palette[penNum & 0x03] = c & 0x55;
  }

  uint8_t TVCVideo::getColor(uint8_t penNum) const
  {
    if (penNum & 0x04)
      return borderColor;
    return palette[penNum & 0x03];
  }

  EP128EMU_REGPARM1 void TVCVideo::runOneCycle()
  {
    hSyncCnt++;
    if (EP128EMU_UNLIKELY(crtcHSyncCnt)) {      // horizontal sync
      if (crtcHSyncCnt == hSyncPos) {
        if (hSyncCnt >= 96) {
          drawLine(lineBuf, size_t(lineBufPtr - lineBuf));
          lineBufPtr = lineBuf;
#ifdef ENABLE_A02_2DFX
          memset(a02ExternalColourGate_, 0, sizeof(a02ExternalColourGate_));
#endif
          hSyncCnt = -2;
        }
      }
      else if (crtcHSyncCnt == 17) {
        hSyncLen = 8;
        hSyncPos = (hSyncLen >> 1) + 6;
        if (vSyncCnt) {
          if (--vSyncCnt == 19)         // VSync start (delayed by 5 lines)
            vsyncStateChange(true, (crtc.getVSyncInterlace() ? 34U : 6U));
          else if (vSyncCnt == 16)      // VSync end
            vsyncStateChange(false, 6U);
        }
        crtcHSyncCnt = uint8_t(-1);     // will overflow to 0
      }
      crtcHSyncCnt++;
    }
    if (EP128EMU_EXPECT((unsigned int) hSyncCnt < 96U)) {
      const unsigned char *delayPtr =
          reinterpret_cast< unsigned char * >(&(videoDelayBuf[0]));
#ifdef ENABLE_A02_2DFX
      // Sample the exact delayed CRTC enable used by the existing TVC
      // renderer, in its own 8-pixel half-slot. Do not guess a fixed
      // border rectangle from CRTC geometry.
      const unsigned slot = (static_cast<unsigned>(hSyncCnt) >> 1);
      const uint8_t bit = uint8_t(1u << (static_cast<unsigned>(hSyncCnt) & 1u));
      if (delayPtr[1] > delayPtr[0])
        a02ExternalColourGate_[slot] |= bit;
      else
        a02ExternalColourGate_[slot] &= uint8_t(~bit);
#endif
      if (!(hSyncCnt & 1U)) {
        if (delayPtr[1] > delayPtr[0]) {
          uint8_t videoByte = delayPtr[3];
          switch (delayPtr[2]) {
          case 0:                       // 2 color mode
            lineBufPtr[0] = 6;
            lineBufPtr[1] = palette[0];
            lineBufPtr[2] = palette[1];
            lineBufPtr[3] = videoByte;
            break;
          case 1:                       // 4 color mode
            lineBufPtr[0] = 8;
            lineBufPtr[1] = palette[pixelConvTable_4[videoByte & 0x88]];
            lineBufPtr[2] = palette[pixelConvTable_4[videoByte & 0x44]];
            lineBufPtr[3] = palette[pixelConvTable_4[videoByte & 0x22]];
            lineBufPtr[4] = palette[pixelConvTable_4[videoByte & 0x11]];
            break;
          case 2:                       // 16 color mode
          case 3:
            lineBufPtr[0] = 4;
            lineBufPtr[1] = videoByte & 0xAA;
            lineBufPtr[2] = videoByte & 0x55;
            break;
          }
        }
        else {
          lineBufPtr[0] = 1;            // border or sync
          lineBufPtr[1] = (!(delayPtr[0]) ? borderColor : 0x00);
        }
      }
      else {
        if (delayPtr[1] > delayPtr[0]) {
          uint8_t videoByte = delayPtr[3];
          switch (delayPtr[2]) {
          case 0:                       // 2 color mode
            if (EP128EMU_UNLIKELY(lineBufPtr[0] != 6)) {
              if (EP128EMU_EXPECT(lineBufPtr[0] == 1)) {
                lineBufPtr[0] = 6;
                lineBufPtr[2] = lineBufPtr[1];
                lineBufPtr[3] = 0x00;
              }
              else if (lineBufPtr[0] == 4) {
                lineBufPtr[0] = 6;
                lineBufPtr[3] = 0x0F;
              }
              else {
                // FIXME: this is a lossy conversion
                lineBufPtr[5] = palette[(videoByte >> 7) & 1];
                lineBufPtr[6] = palette[(videoByte >> 5) & 1];
                lineBufPtr[7] = palette[(videoByte >> 3) & 1];
                lineBufPtr[8] = palette[(videoByte >> 1) & 1];
                break;
              }
            }
            lineBufPtr[4] = palette[0];
            lineBufPtr[5] = palette[1];
            lineBufPtr[6] = videoByte;
            break;
          case 1:                       // 4 color mode
            if (EP128EMU_UNLIKELY(lineBufPtr[0] != 8)) {
              switch (lineBufPtr[0]) {
              case 1:
                lineBufPtr[2] = lineBufPtr[1];
                lineBufPtr[3] = lineBufPtr[1];
                lineBufPtr[4] = lineBufPtr[1];
                break;
              case 2:
                lineBufPtr[4] = lineBufPtr[2];
                lineBufPtr[3] = lineBufPtr[2];
                lineBufPtr[2] = lineBufPtr[1];
                break;
              case 3:
                // FIXME: this is a lossy conversion
                {
                  uint8_t c0 = lineBufPtr[((lineBufPtr[3] >> 7) & 1) + 1];
                  uint8_t c1 = lineBufPtr[((lineBufPtr[3] >> 5) & 1) + 1];
                  uint8_t c2 = lineBufPtr[((lineBufPtr[3] >> 3) & 1) + 1];
                  uint8_t c3 = lineBufPtr[((lineBufPtr[3] >> 1) & 1) + 1];
                  lineBufPtr[1] = c0;
                  lineBufPtr[2] = c1;
                  lineBufPtr[3] = c2;
                  lineBufPtr[4] = c3;
                }
                break;
              }
              lineBufPtr[0] = 8;
            }
            lineBufPtr[5] = palette[pixelConvTable_4[videoByte & 0x88]];
            lineBufPtr[6] = palette[pixelConvTable_4[videoByte & 0x44]];
            lineBufPtr[7] = palette[pixelConvTable_4[videoByte & 0x22]];
            lineBufPtr[8] = palette[pixelConvTable_4[videoByte & 0x11]];
            break;
          case 2:                       // 16 color mode
          case 3:
            if (EP128EMU_UNLIKELY(lineBufPtr[0] != 4)) {
              if (EP128EMU_EXPECT(lineBufPtr[0] == 1)) {
                lineBufPtr[0] = 4;
                lineBufPtr[2] = lineBufPtr[1];
              }
              else {
                if (lineBufPtr[0] == 6) {
                  lineBufPtr[4] = videoByte & 0xAA;
                  lineBufPtr[5] = videoByte & 0x55;
                  lineBufPtr[6] = 0x0F;
                }
                else {
                  lineBufPtr[5] = videoByte & 0xAA;
                  lineBufPtr[6] = videoByte & 0xAA;
                  lineBufPtr[7] = videoByte & 0x55;
                  lineBufPtr[8] = videoByte & 0x55;
                }
                break;
              }
            }
            lineBufPtr[3] = videoByte & 0xAA;
            lineBufPtr[4] = videoByte & 0x55;
            break;
          }
        }
        else {                          // border or sync
          uint8_t c = (!(delayPtr[0]) ? borderColor : 0x00);
          if (EP128EMU_EXPECT(lineBufPtr[0] == 1)) {
            if (EP128EMU_UNLIKELY(c != lineBufPtr[1])) {
              lineBufPtr[0] = 2;
              lineBufPtr[2] = c;
            }
          }
          else if (lineBufPtr[0] == 4) {
            lineBufPtr[3] = c;
            lineBufPtr[4] = c;
          }
          else if (lineBufPtr[0] == 6) {
            lineBufPtr[4] = c;
            lineBufPtr[5] = c;
            lineBufPtr[6] = 0x00;
          }
          else {
            lineBufPtr[5] = c;
            lineBufPtr[6] = c;
            lineBufPtr[7] = c;
            lineBufPtr[8] = c;
          }
        }
        lineBufPtr = lineBufPtr + (lineBufPtr[0] + 1);
      }
    }
    else if (EP128EMU_UNLIKELY(hSyncCnt >= 101)) {
      drawLine(lineBuf, size_t(lineBufPtr - lineBuf));
      lineBufPtr = lineBuf;
#ifdef ENABLE_A02_2DFX
      memset(a02ExternalColourGate_, 0, sizeof(a02ExternalColourGate_));
#endif
      hSyncCnt = -2;
    }
    videoDelayBuf[0] = videoDelayBuf[1];
    (reinterpret_cast<unsigned char *>(&(videoDelayBuf[0])))[0] =
        crtcHSyncCnt | vSyncCnt;
    bool    displayEnabled = crtc.getDisplayEnabled();
    (reinterpret_cast<unsigned char *>(&(videoDelayBuf[0])))[5] =
        uint8_t(displayEnabled);
    (reinterpret_cast<unsigned char *>(&(videoDelayBuf[0])))[2] =
        uint8_t(videoMode);
    if (displayEnabled) {
      unsigned int  videoAddr =
          ((unsigned int) (crtc.getRowAddress() & 0x03) << 6)
          | (unsigned int) (crtc.getMemoryAddress() & 0x003F)
          | ((unsigned int) (crtc.getMemoryAddress() & 0x0FC0) << 2);
      (reinterpret_cast<unsigned char *>(&(videoDelayBuf[0])))[7] =
          videoMemory[videoAddr];
    }
  }

  void TVCVideo::getRewindState(std::vector<unsigned char>& state) const
  {
    state.clear();
    state.reserve(480);
#ifdef ENABLE_A02_2DFX
    state.push_back(2);                 // includes delayed external-color gate
#else
    state.push_back(1);
#endif
    uint32_t hs = uint32_t(int32_t(hSyncCnt));
    for (int i = 0; i < 4; i++)
      state.push_back(uint8_t((hs >> (i * 8)) & 0xFFU));
    state.push_back(crtcHSyncCnt);
    state.push_back(crtcHSyncState);
    state.push_back(vSyncCnt);
    const unsigned char *delay =
        reinterpret_cast<const unsigned char *>(&(videoDelayBuf[0]));
    state.insert(state.end(), delay, delay + 8);
    state.push_back(hSyncLen);
    state.push_back(hSyncPos);
    size_t offs = size_t(lineBufPtr - lineBuf);
    if (offs > 448)
      offs = 448;
    state.push_back(uint8_t(offs & 0xFFU));
    state.push_back(uint8_t((offs >> 8) & 0xFFU));
    state.insert(state.end(), lineBuf, lineBuf + 448);
    for (int i = 0; i < 4; i++)
      state.push_back(palette[i]);
    state.push_back(borderColor);
    state.push_back(videoMode);
#ifdef ENABLE_A02_2DFX
    state.insert(state.end(), a02ExternalColourGate_, a02ExternalColourGate_ + 48);
#endif
  }

  bool TVCVideo::validateRewindState(const std::vector<unsigned char>& state)
  {
    if (!((state.size() == 474 && state[0] == 1)
#ifdef ENABLE_A02_2DFX
          || (state.size() == 522 && state[0] == 2)
#endif
          ))
      return false;
    const int32_t h = int32_t(uint32_t(state[1]) | (uint32_t(state[2]) << 8)
                         | (uint32_t(state[3]) << 16) | (uint32_t(state[4]) << 24));
    const size_t offs = size_t(state[18]) | (size_t(state[19]) << 8);
    if (h < -2 || h > 100 || state[5] > 17 || state[6] > 1 || state[7] > 24 ||
        state[10] > 3 || state[14] > 3 || state[16] != 8 || state[17] != 10 ||
        offs > 432 || state[473] > 3)
      return false;
    // Only completed slots are stored before lineBufPtr. Validate the prefix,
    // including its slot count, before it can become a native renderer pointer.
    size_t pos = 0, slots = 0;
    while (pos < offs) {
      const unsigned n = state[20 + pos];
      if (!(n == 1 || n == 2 || n == 3 || n == 4 || n == 6 || n == 8) ||
          pos + n + 1 > offs)
        return false;
      pos += n + 1;
      ++slots;
    }
    const size_t expected = h < 0 ? 0 : std::min<size_t>(48, size_t(h + 1) / 2);
    if (slots != expected)
      return false;
    if (h >= 0 && h < 96 && !(h & 1)) {
      // On an even character clock the first half of the next slot is live.
      // The following half reads its header and advances by that byte count.
      const unsigned partial = state[20 + offs];
      if (!(partial == 1 || partial == 4 || partial == 6 || partial == 8) ||
          offs + partial + 1 > 448)
        return false;
    }
#ifdef ENABLE_A02_2DFX
    if (state[0] == 2)
      for (size_t i = 474; i < 522; ++i)
        if (state[i] > 3)
          return false;
#endif
    return true;
  }

  bool TVCVideo::restoreRewindState(const std::vector<unsigned char>& state)
  {
    // 1 version + 4 hSyncCnt + 3 sync + 8 delay + 2 hsync geometry
    // + 2 line offset + 448 line buffer + 6 palette/mode = 474 bytes.
    if (!validateRewindState(state))
      return false;
    size_t p = 1;
    uint32_t hs = uint32_t(state[p]) | (uint32_t(state[p + 1]) << 8)
                  | (uint32_t(state[p + 2]) << 16)
                  | (uint32_t(state[p + 3]) << 24);
    p += 4;
    hSyncCnt = int(int32_t(hs));
    crtcHSyncCnt = state[p++];
    crtcHSyncState = state[p++];
    vSyncCnt = state[p++];
    unsigned char *delay =
        reinterpret_cast<unsigned char *>(&(videoDelayBuf[0]));
    for (int i = 0; i < 8; i++)
      delay[i] = state[p++];
    hSyncLen = state[p++];
    hSyncPos = state[p++];
    size_t offs = size_t(state[p]) | (size_t(state[p + 1]) << 8);
    p += 2;
    if (offs > 448)
      return false;
    for (size_t i = 0; i < 448; i++)
      lineBuf[i] = state[p++];
    lineBufPtr = lineBuf + offs;
    for (int i = 0; i < 4; i++)
      palette[i] = state[p++];
    borderColor = state[p++];
    videoMode = state[p++] & 0x03;
#ifdef ENABLE_A02_2DFX
    if (state[0] == 2) {
      std::memcpy(a02ExternalColourGate_, state.data() + p, 48);
      p += 48;
    }
    else
      memset(a02ExternalColourGate_, 0, 48);
#endif
    return (p == state.size());
  }

  void TVCVideo::reset()
  {
    videoDelayBuf[0] = 0U;
    videoDelayBuf[1] = 0U;
#ifdef ENABLE_A02_2DFX
    memset(a02ExternalColourGate_, 0, sizeof(a02ExternalColourGate_));
#endif
    for (size_t i = 0; i < 4; i++)
      palette[i] = 0x00;
    borderColor = 0x00;
    videoMode = 0;
  }

}       // namespace TVC64

