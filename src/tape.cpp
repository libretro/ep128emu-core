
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
#include "tape.hpp"
#include "system.hpp"

#include <cmath>
#include <algorithm>
#include <cstring>
#include <memory>
#include <limits>
#ifndef EXCLUDE_SOUND_LIBS
#  include <sndfile.h>
#endif

#define EPTEHEADERLEN 512
static const char *epteFileMagic = "ENTERPRISE 128K TAPE FILE       ";
static const char *TAPirFileMagic = "\x00\x6a\xff";
static const char *tzxFileMagic = "ZXTape!\032\001";

static int cuePointCmpFunc(const void *p1, const void *p2)
{
  if (*((uint32_t *) p1) < *((uint32_t *) p2))
    return -1;
  if (*((uint32_t *) p1) > *((uint32_t *) p2))
    return 1;
  return 0;
}

namespace Ep128Emu {

  Tape::Tape(int bitsPerSample)
    : sampleRate(24000L),
      fileBitsPerSample(1),
      requestedBitsPerSample(bitsPerSample),
      isReadOnly(true),
      isPlaybackOn(false),
      isRecordOn(false),
      isMotorOn(false),
      tapeLength(0),
      tapePosition(0),
      inputState(0),
      outputState(0)
  {
    if (!(requestedBitsPerSample == 1 || requestedBitsPerSample == 2 ||
          requestedBitsPerSample == 4 || requestedBitsPerSample == 8))
      throw Exception("invalid tape sample size");
  }

  Tape::~Tape()
  {
  }

  void Tape::runOneSample_()
  {
  }

  void Tape::setIsMotorOn(bool newState)
  {
    isMotorOn = newState;
  }

  void Tape::stop()
  {
    isPlaybackOn = false;
    isRecordOn = false;
  }

  void Tape::seek(double t)
  {
    (void) t;
  }

  void Tape::seekToCuePoint(bool isForward, double t)
  {
    (void) isForward;
    (void) t;
  }

  void Tape::addCuePoint()
  {
  }

  void Tape::deleteNearestCuePoint()
  {
  }

  void Tape::deleteAllCuePoints()
  {
  }

  // --------------------------------------------------------------------------

  bool Tape_Ep128Emu::findCuePoint_(size_t& ndx_, size_t pos_)
  {
    uint32_t  *cuePointTable = &(fileHeader[4]);
    uint32_t  pos = (pos_ < 0xFFFFFFFEUL ?
                     uint32_t(pos_) : uint32_t(0xFFFFFFFEUL));
    size_t    min_ = 0;
    size_t    max_ = cuePointCnt;
    while ((min_ + 1) < max_) {
      size_t  tmp = (min_ + max_) >> 1;
      if (pos > cuePointTable[tmp])
        min_ = tmp;
      else if (pos < cuePointTable[tmp])
        max_ = tmp;
      else {
        ndx_ = tmp;
        return true;
      }
    }
    ndx_ = min_;
    return (cuePointTable[min_] == pos);
  }

  void Tape_Ep128Emu::packSamples_()
  {
    uint8_t maxValue = uint8_t((1 << requestedBitsPerSample) - 1);
    uint8_t *buf_ = buf;
    if (fileBitsPerSample == requestedBitsPerSample) {
      for (size_t i = 0; i < 4096; i++) {
        uint8_t c = buf_[i];
        buf_[i] = (c < maxValue ? c : maxValue);
      }
    }
    else if (fileBitsPerSample < requestedBitsPerSample) {
      uint8_t rShift = uint8_t(requestedBitsPerSample - fileBitsPerSample);
      for (size_t i = 0; i < 4096; i++) {
        uint8_t c = buf_[i];
        buf_[i] = (c < maxValue ? c : maxValue) >> rShift;
      }
    }
    else {
      uint8_t lShift = uint8_t(fileBitsPerSample - requestedBitsPerSample);
      for (size_t i = 0; i < 4096; i++) {
        uint8_t c = buf_[i];
        buf_[i] = (c < maxValue ? c : maxValue) << lShift;
      }
    }
    if (fileBitsPerSample != 8) {
      int     nBits = fileBitsPerSample;
      int     byteBuf = 0;
      int     bitCnt = 8;
      size_t  writePos = 0;
      for (size_t i = 0; i < 4096; i++) {
        byteBuf = (byteBuf << nBits) | int(buf_[i]);
        bitCnt = bitCnt - nBits;
        if (!bitCnt) {
          buf_[writePos++] = uint8_t(byteBuf);
          byteBuf = 0;
          bitCnt = 8;
        }
      }
    }
  }

  bool Tape_Ep128Emu::writeBuffer_()
  {
    // calculate file position
    size_t  blockSize = 512U * (unsigned int) fileBitsPerSample;
    size_t  filePos = (tapePosition >> 12) * blockSize;
    if (usingNewFormat)
      filePos = filePos + 4096;
    if (std::fseek(f, long(filePos), SEEK_SET) < 0)
      return false;
    // write data
    long    n = long(std::fwrite(buf, sizeof(uint8_t), blockSize, f));
    n = (n >= 0L ? n : 0L);
    size_t  endPos = filePos + size_t(n);
    if (usingNewFormat)
      endPos = endPos - 4096;
    endPos = endPos * (8U / (unsigned int) fileBitsPerSample);
    if (endPos > tapeLength)
      tapeLength = endPos;
    bool    err = (n != long(blockSize));
    if (std::fflush(f) != 0)
      err = true;
    return (!err);
  }

  bool Tape_Ep128Emu::readBuffer_()
  {
    bool    err = false;
    long    n = 0L;
    size_t  blockSize = 512U * (unsigned int) fileBitsPerSample;
    if ((tapePosition & 0xFFFFF000UL) < tapeLength) {
      // calculate file position
      size_t  filePos = (tapePosition >> 12) * blockSize;
      if (usingNewFormat)
        filePos = filePos + 4096;
      if (std::fseek(f, long(filePos), SEEK_SET) >= 0) {
        // read data
        n = long(std::fread(buf, sizeof(uint8_t), blockSize, f));
        n = (n >= 0L ? n : 0L);
      }
    }
    if (n < long(blockSize)) {
      err = true;
      // pad with zero bytes
      do {
        buf[n] = 0;
      } while (++n < long(blockSize));
    }
    return (!err);
  }

  void Tape_Ep128Emu::unpackSamples_()
  {
    uint8_t *buf_ = buf;
    if (fileBitsPerSample != 8) {
      int     nBits = fileBitsPerSample;
      int     byteBuf = 0;
      int     bitCnt = 0;
      int     bitMask = (1 << fileBitsPerSample) - 1;
      size_t  readPos = 512U * (unsigned int) fileBitsPerSample;
      for (size_t i = 4096; i != 0; ) {
        if (!bitCnt) {
          byteBuf = int(buf_[--readPos]);
          bitCnt = 8;
        }
        buf_[--i] = uint8_t(byteBuf & bitMask);
        byteBuf = byteBuf >> nBits;
        bitCnt = bitCnt - nBits;
      }
    }
    if (fileBitsPerSample < requestedBitsPerSample) {
      uint8_t lShift = uint8_t(requestedBitsPerSample - fileBitsPerSample);
      for (size_t i = 0; i < 4096; i++)
        buf_[i] = buf_[i] << lShift;
    }
    else if (fileBitsPerSample > requestedBitsPerSample) {
      uint8_t rShift = uint8_t(fileBitsPerSample - requestedBitsPerSample);
      for (size_t i = 0; i < 4096; i++)
        buf_[i] = buf_[i] >> rShift;
    }
  }

  void Tape_Ep128Emu::seek_(size_t pos_)
  {
    // clamp position to tape length
    size_t  pos = (pos_ < tapeLength ? pos_ : tapeLength);
    size_t  oldBlockNum = (tapePosition >> 12);
    size_t  newBlockNum = (pos >> 12);

    if (newBlockNum == oldBlockNum) {
      tapePosition = pos;
      return;
    }
    bool    err = false;
    try {
      // flush any pending file changes
      flushBuffer_();
    }
    catch (...) {
      err = true;
    }
    tapePosition = pos;
    readBuffer_();
    unpackSamples_();
    if (err)
      throw Exception("error writing tape file - is the disk full ?");
  }

  bool Tape_Ep128Emu::writeHeader_()
  {
    if (!usingNewFormat)
      return true;
    if (std::fseek(f, 0L, SEEK_SET) < 0)
      return false;
    bool      err = false;
    uint32_t  tmp = 0U;
    for (size_t i = 0; i < 4096; i++) {
      if (!(i & 3)) {
        tmp = fileHeader[i >> 2];
        tmp = ((tmp & 0xFF000000U) >> 24) | ((tmp & 0x00FF0000U) >> 8)
              | ((tmp & 0x0000FF00U) << 8) | ((tmp & 0x000000FFU) << 24);
      }
      if (std::fputc(int(tmp & 0xFFU), f) == EOF) {
        err = true;
        break;
      }
      tmp = tmp >> 8;
    }
    if (std::fflush(f) != 0)
      err = true;
    return (!err);
  }

  void Tape_Ep128Emu::flushBuffer_()
  {
    if (isBufferDirty) {
      packSamples_();
      bool    err = !(writeBuffer_());
      unpackSamples_();
      isBufferDirty = false;
      if (err)
        throw Exception("error writing tape file - is the disk full ?");
    }
  }

  Tape_Ep128Emu::Tape_Ep128Emu(const char *fileName, int mode,
                               long sampleRate_, int bitsPerSample)
    : Tape(bitsPerSample),
      f((std::FILE *) 0),
      buf((uint8_t *) 0),
      fileHeader((uint32_t *) 0),
      cuePointCnt(0),
      isBufferDirty(false),
      usingNewFormat(false)
  {
    isReadOnly = false;
    try {
      if (fileName == (char *) 0 || fileName[0] == '\0')
        throw Exception("invalid tape file name");
      if (sampleRate_ < 10000L || sampleRate_ > 120000L)
        throw Exception("invalid tape sample rate");
      if (!(mode >= 0 && mode <= 3))
        throw Exception("invalid tape open mode parameter");
      buf = new uint8_t[4096];
      for (size_t i = 0; i < 4096; i++)
        buf[i] = 0;
      fileHeader = new uint32_t[1024];
      if (mode == 0 || mode == 1)
        f = fileOpen(fileName, "r+b");
      if (f == (std::FILE *) 0 && mode != 3) {
        f = fileOpen(fileName, "rb");
        if (f)
          isReadOnly = true;
      }
      if (f == (std::FILE *) 0 && (mode == 0 || mode == 3)) {
        // create new tape file
        f = fileOpen(fileName, "w+b");
        if (f) {
          usingNewFormat = true;
          sampleRate = sampleRate_;
          fileBitsPerSample = requestedBitsPerSample;
          fileHeader[0] = 0x0275CD72U;
          fileHeader[1] = 0x1C445126U;
          fileHeader[2] = uint32_t(fileBitsPerSample);
          fileHeader[3] = uint32_t(sampleRate);
          for (size_t i = 4; i < 1024; i++)
            fileHeader[i] = 0xFFFFFFFFU;
          if (!writeHeader_()) {
            std::fclose(f);
            fileRemove(fileName);
            f = (std::FILE *) 0;
          }
        }
      }
      if (!f)
        throw Exception("error opening tape file");
      if (!usingNewFormat) {            // if opening an already existing file:
        if (std::fseek(f, 0L, SEEK_END) < 0)
          throw Exception("error setting tape file position");
        long  fSize = std::ftell(f);
        if (fSize < 0L)
          throw Exception("cannot find out length of tape file");
        std::fseek(f, 0L, SEEK_SET);
        // check file header
        if (fSize >= 4096L) {
          if (!std::fread(buf, 1, 4096, f))
            throw Exception("error reading header");
          for (size_t i = 0; i < 4096; i += 4) {
            uint32_t  tmp;
            tmp =   (uint32_t(buf[i + 0]) << 24) | (uint32_t(buf[i + 1]) << 16)
                  | (uint32_t(buf[i + 2]) << 8)  |  uint32_t(buf[i + 3]);
            fileHeader[i >> 2] = tmp;
          }
          if (fileHeader[0] == 0x0275CD72U && fileHeader[1] == 0x1C445126U &&
              (fileHeader[2] == 1U || fileHeader[2] == 2U ||
               fileHeader[2] == 4U || fileHeader[2] == 8U) &&
              (fileHeader[3] >= 10000U && fileHeader[3] <= 120000U) &&
              fileHeader[1023] == 0xFFFFFFFFU) {
            usingNewFormat = true;
            sampleRate = long(fileHeader[3]);
            fileBitsPerSample = int(fileHeader[2]);
            std::qsort(&(fileHeader[4]), 1020, sizeof(uint32_t),
                       &cuePointCmpFunc);
            while (fileHeader[cuePointCnt + 4] != uint32_t(0xFFFFFFFFUL))
              cuePointCnt++;
          }
        }
        tapeLength = size_t(fSize);
        if (usingNewFormat)
          tapeLength = tapeLength - 4096;
        tapeLength = (tapeLength << 3) / (unsigned int) fileBitsPerSample;
        if (!usingNewFormat) {
          fileHeader[0] = 0x0275CD72U;
          fileHeader[1] = 0x1C445126U;
          fileHeader[2] = uint32_t(fileBitsPerSample);
          fileHeader[3] = uint32_t(sampleRate);
          for (size_t i = 4; i < 1024; i++)
            fileHeader[i] = 0xFFFFFFFFU;
        }
        // fill buffer
        readBuffer_();
        unpackSamples_();
      }
    }
    catch (...) {
      if (f)
        std::fclose(f);
      if (fileHeader)
        delete[] fileHeader;
      if (buf)
        delete[] buf;
      throw;
    }
  }

  Tape_Ep128Emu::~Tape_Ep128Emu()
  {
    // flush any pending file changes, and close file
    // FIXME: errors are not handled here
    try {
      flushBuffer_();
    }
    catch (...) {
    }
    std::fclose(f);
    delete[] fileHeader;
    delete[] buf;
  }

  void Tape_Ep128Emu::runOneSample_()
  {
    outputState = buf[tapePosition & 0x0FFF];
    if (isRecordOn) {
      buf[tapePosition & 0x0FFF] =
          uint8_t(inputState > 0 ? (inputState < 255 ? inputState : 255) : 0);
      isBufferDirty = true;
    }
    size_t  pos = tapePosition + 1;
    // unless recording, clamp position to tape length
    pos = ((pos < tapeLength || isRecordOn) ? pos : tapeLength);
    size_t  oldBlockNum = (tapePosition >> 12);
    size_t  newBlockNum = (pos >> 12);

    if (isRecordOn && cuePointCnt > 0) {
      size_t  ndx = 0;
      if (findCuePoint_(ndx, pos)) {
        // if recording over a cue point, delete it
        size_t  savedPos = tapePosition;
        tapePosition = pos;
        deleteNearestCuePoint();
        tapePosition = savedPos;
      }
    }
    if (newBlockNum == oldBlockNum) {
      tapePosition = pos;
      return;
    }
    bool    err = false;
    try {
      // flush any pending file changes
      flushBuffer_();
    }
    catch (...) {
      err = true;
    }
    tapePosition = pos;
    readBuffer_();
    unpackSamples_();
    if (err)
      throw Exception("error writing tape file - is the disk full ?");
  }

  void Tape_Ep128Emu::setIsMotorOn(bool newState)
  {
    isMotorOn = newState;
    if (!isMotorOn)
      flushBuffer_();
  }

  void Tape_Ep128Emu::stop()
  {
    isPlaybackOn = false;
    isRecordOn = false;
    flushBuffer_();
  }

  void Tape_Ep128Emu::seek(double t)
  {
    this->seek_(size_t(long(t > 0.0 ? (t * double(sampleRate) + 0.5) : 0.0)));
  }

  void Tape_Ep128Emu::seekToCuePoint(bool isForward, double t)
  {
    if (cuePointCnt > 0) {
      size_t    ndx = 0;
      findCuePoint_(ndx, tapePosition);
      uint32_t  *cuePointTable = &(fileHeader[4]);
      if ((cuePointTable[ndx] < tapePosition && !isForward) ||
          (cuePointTable[ndx] > tapePosition && isForward)) {
        this->seek_(cuePointTable[ndx]);
        return;
      }
      else if (ndx > 0 && !isForward) {
        this->seek_(cuePointTable[ndx - 1]);
        return;
      }
      else if ((ndx + 1) < cuePointCnt && isForward) {
        this->seek_(cuePointTable[ndx + 1]);
        return;
      }
    }
    if (isForward)
      this->seek(getPosition() + (t > 0.0 ? t : 0.0));
    else
      this->seek(getPosition() - (t > 0.0 ? t : 0.0));
  }

  void Tape_Ep128Emu::addCuePoint()
  {
    if (isReadOnly || cuePointCnt >= 1019 || !usingNewFormat)
      return;
    uint32_t  *cuePointTable = &(fileHeader[4]);
    uint32_t  pos = (tapePosition < 0xFFFFFFFEUL ?
                     uint32_t(tapePosition) : uint32_t(0xFFFFFFFEUL));
    size_t    ndx = 0;
    if (findCuePoint_(ndx, pos))
      return;           // there is already a cue point at this position
    cuePointTable[cuePointCnt++] = pos;
    // sort table
    for (size_t i = cuePointCnt - 1; i != 0; ) {
      uint32_t  tmp = cuePointTable[--i];
      if (tmp < cuePointTable[i + 1])
        break;
      cuePointTable[i] = cuePointTable[i + 1];
      cuePointTable[i + 1] = tmp;
    }
    if (!writeHeader_())
      throw Exception("error updating cue point table");
  }

  void Tape_Ep128Emu::deleteNearestCuePoint()
  {
    if (isReadOnly || cuePointCnt < 1)
      return;
    uint32_t  *cuePointTable = &(fileHeader[4]);
    uint32_t  pos = (tapePosition < 0xFFFFFFFEUL ?
                     uint32_t(tapePosition) : uint32_t(0xFFFFFFFEUL));
    size_t    ndx = 0;
    uint32_t  nearestDiff = uint32_t(0xFFFFFFFFUL);
    for (size_t i = 0; i < cuePointCnt; i++) {
      uint32_t  tmp = (cuePointTable[i] >= pos ?
                       (cuePointTable[i] - pos) : (pos - cuePointTable[i]));
      if (tmp >= nearestDiff)
        break;
      nearestDiff = tmp;
      ndx = i;
    }
    for (size_t i = (ndx + 1); i < cuePointCnt; i++)
      cuePointTable[i - 1] = cuePointTable[i];
    cuePointTable[cuePointCnt--] = uint32_t(0xFFFFFFFFUL);
    if (!writeHeader_())
      throw Exception("error updating cue point table");
  }

  void Tape_Ep128Emu::deleteAllCuePoints()
  {
    if (isReadOnly || cuePointCnt < 1)
      return;
    for (size_t i = 4; i < 1024; i++)
      fileHeader[i] = uint32_t(0xFFFFFFFFUL);
    cuePointCnt = 0;
    if (!writeHeader_())
      throw Exception("error updating cue point table");
  }

  // --------------------------------------------------------------------------

  bool Tape_WAV::readBuffer_()
  {
    bool    err = false;
    long    n = 0L;
    size_t  blockSize = 512U * (unsigned int) fileBitsPerSample;
    if ((tapePosition & 0xFFFFF000UL) < tapeLength) {
      // calculate file position
      size_t  filePos = (tapePosition >> 12) * blockSize;
      if (usingNewFormat)
        filePos = filePos + 44;
      if (std::fseek(f, long(filePos), SEEK_SET) >= 0) {
        // read data
        n = long(std::fread(buf, sizeof(uint8_t), blockSize, f));
        n = (n >= 0L ? n : 0L);
      }
    }
    if (n < long(blockSize)) {
      err = true;
      // pad with zero bytes
      do {
        buf[n] = 0;
      } while (++n < long(blockSize));
    }
    return (!err);
  }

  void Tape_WAV::unpackSamples_()
  {
    uint8_t *buf_ = buf;
    if (fileBitsPerSample != 8) {
      int     nBits = fileBitsPerSample;
      int     byteBuf = 0;
      int     bitCnt = 0;
      int     bitMask = (1 << fileBitsPerSample) - 1;
      size_t  readPos = 512U * (unsigned int) fileBitsPerSample;
      for (size_t i = 4096; i != 0; ) {
        if (!bitCnt) {
          byteBuf = int(buf_[--readPos]);
          bitCnt = 8;
        }
        buf_[--i] = uint8_t(byteBuf & bitMask);
        byteBuf = byteBuf >> nBits;
        bitCnt = bitCnt - nBits;
      }
    }
    if (fileBitsPerSample < requestedBitsPerSample) {
      uint8_t lShift = uint8_t(requestedBitsPerSample - fileBitsPerSample);
      for (size_t i = 0; i < 4096; i++)
        buf_[i] = buf_[i] << lShift;
    }
    else if (fileBitsPerSample > requestedBitsPerSample) {
      uint8_t rShift = uint8_t(fileBitsPerSample - requestedBitsPerSample);
      for (size_t i = 0; i < 4096; i++)
        buf_[i] = buf_[i] >> rShift;
    }
  }

  // Simple WAV file handling for readonly support of mono PCM files.
  // Needed mostly for 1-bit WAV handling (TVC archive) because it isn't recognized by sndfile.
  // TODO: merge with Tape_Ep128Emu because the data format is the same.
  Tape_WAV::Tape_WAV(const char *fileName, int bitsPerSample)
    : Tape(bitsPerSample),
      f((std::FILE *) 0),
      buf((uint8_t *) 0),
      fileHeader((uint32_t *) 0),
      usingNewFormat(false)
  {
    isReadOnly = false;
    try {
      if (fileName == (char *) 0 || fileName[0] == '\0')
        throw Exception("invalid tape file name");
      buf = new uint8_t[4096];
      for (size_t i = 0; i < 4096; i++)
        buf[i] = 0;
      fileHeader = new uint32_t[44];
      f = fileOpen(fileName, "rb");
      isReadOnly = true;
      if (!f)
        throw Exception("error opening tape file");
      if (!usingNewFormat) {            // if opening an already existing file:
        if (std::fseek(f, 0L, SEEK_END) < 0)
          throw Exception("error setting tape file position");
        long  fSize = std::ftell(f);
        if (fSize < 0L)
          throw Exception("cannot find out length of tape file");
        std::fseek(f, 0L, SEEK_SET);
        // check file header
        if (fSize >= 44L) {
          if(!std::fread(buf, 1, 44, f))
            throw Exception("error reading header");
          for (size_t i = 0; i < 44; i += 4) {
            uint32_t  tmp;
            tmp =   (uint32_t(buf[i + 0]) << 24) | (uint32_t(buf[i + 1]) << 16)
                  | (uint32_t(buf[i + 2]) << 8)  |  uint32_t(buf[i + 3]);
            fileHeader[i >> 2] = tmp;
          }
          uint32_t fileSampleRate = (uint32_t(buf[27]) << 24) | (uint32_t(buf[26]) << 16)
                  | (uint32_t(buf[25]) << 8)  |  uint32_t(buf[24]);
          uint32_t fileSampleBits = (uint32_t(buf[35]) << 8)  |  uint32_t(buf[34]);
          // WAVE RIFF fmt, PCM, linear, 1 channel
          if (fileHeader[0] == 0x52494646U && fileHeader[2] == 0x57415645U &&
              fileHeader[3] == 0x666D7420U && fileHeader[4] == 0x10000000U && fileHeader[5] == 0x01000100U &&
              (fileSampleBits == 1U || fileSampleBits == 2U ||
               fileSampleBits == 4U || fileSampleBits == 8U) &&
              (fileSampleRate >= 10000U && fileSampleRate <= 120000U)) {
            usingNewFormat = true;
            sampleRate = long(fileSampleRate);
            fileBitsPerSample = int(fileSampleBits);
          } else {
            throw Exception("not a simple WAV file");
          }
        }
        tapeLength = size_t(fSize);
        tapeLength = tapeLength - 44;
        tapeLength = (tapeLength << 3) / (unsigned int) fileBitsPerSample;
        //printf("WAV detected, sample %d bits %d length %d\n",sampleRate, fileBitsPerSample, tapeLength);

        // fill buffer
        readBuffer_();
        unpackSamples_();
      }
    }
    catch (...) {
      if (f)
        std::fclose(f);
      if (fileHeader)
        delete[] fileHeader;
      if (buf)
        delete[] buf;
      throw;
    }
  }

  Tape_WAV::~Tape_WAV()
  {
    std::fclose(f);
    delete[] fileHeader;
    delete[] buf;
  }

  void Tape_WAV::runOneSample_()
  {
    outputState = buf[tapePosition & 0x0FFF];
    size_t  pos = tapePosition + 1;
    // unless recording, clamp position to tape length
    pos = ((pos < tapeLength || isRecordOn) ? pos : tapeLength);
    size_t  oldBlockNum = (tapePosition >> 12);
    size_t  newBlockNum = (pos >> 12);

    if (newBlockNum == oldBlockNum) {
      tapePosition = pos;
      return;
    }
    tapePosition = pos;
    readBuffer_();
    unpackSamples_();
  }

  void Tape_WAV::setIsMotorOn(bool newState)
  {
    isMotorOn = newState;
  }

  void Tape_WAV::stop()
  {
    isPlaybackOn = false;
    isRecordOn = false;
  }

  void Tape_WAV::seek(double t)
  {
    if (t <= 0.0) {
      tapeLength = 0;
      tapePosition = 0;
      outputState = 0;
      if (std::fseek(f, 0L, SEEK_END) >= 0) {
        long    n = std::ftell(f);
        if (n > 44L) {
          std::fseek(f, 44L, SEEK_SET);
        }
      }
    }
  }

  void Tape_WAV::seekToCuePoint(bool isForward, double t)
  {
    (void) t;
    if (!isForward)
      this->seek(0.0);
  }

  void Tape_WAV::addCuePoint()
  {
  }

  void Tape_WAV::deleteNearestCuePoint()
  {
  }

  void Tape_WAV::deleteAllCuePoints()
  {
  }


  // --------------------------------------------------------------------------

  Tape_EPTE::Tape_EPTE(const char *fileName, int bitsPerSample,
                       bool enterpriseTiming)
    : Tape(bitsPerSample),
      f((std::FILE *) 0),
      bytesRemaining(0),
      endOfTape(false),
      shiftReg(0x00),
      bitsRemaining(0),
      halfPeriodSamples(5),
      samplesRemaining(0),
      leaderSampleCnt(0),
      chunkBytesRemaining(0),
      chunkCnt(0),
      chunkArray(),
      tapirPhase(Legacy)
  {
    if (fileName == (char *) 0 || fileName[0] == '\0')
      throw Exception("invalid tape file name");
    f = fileOpen(fileName, "rb");
    if (!f)
      throw Exception("error opening tape file");
    try {
      if (std::fseek(f, 0L, SEEK_END) < 0)
        throw Exception("invalid tape file header");
      const long n = std::ftell(f);
      if (n < 512L || uint64_t(n - 512L) > 0xFFFFFFFFULL)
        throw Exception("invalid tape file header");
      const size_t fileSize = size_t(n);
      uint8_t header[512];
      if (std::fseek(f, 0L, SEEK_SET) < 0 ||
          std::fread(header, 1U, sizeof(header), f) != sizeof(header))
        throw Exception("invalid tape file header");
      bool isEPTE = true;
      for (size_t i = 0; i < 32U; i++) {
        if (header[128U + i] != uint8_t(epteFileMagic[i])) {
          isEPTE = false;
          break;
        }
      }
      const bool isTAPir = (!isEPTE && n >= 515L &&
                            std::fseek(f, 512L, SEEK_SET) == 0 &&
                            std::fgetc(f) == 0x00 &&
                            std::fgetc(f) == 0x6A);
      if (!isEPTE && !isTAPir)
        throw Exception("invalid tape file header");
      for (size_t i = 0; i < 128U; i++) {
        const size_t b = i * 4U;
        chunkArray[i] = uint32_t(header[b]) |
                        (uint32_t(header[b + 1U]) << 8) |
                        (uint32_t(header[b + 2U]) << 16) |
                        (uint32_t(header[b + 3U]) << 24);
      }
      if (isTAPir) {
        if (enterpriseTiming)
          tapirPhase = Gap;
        indexTAPir(fileSize);
      }
      this->seek(0.0);
    }
    catch (...) {
      std::fclose(f);
      f = (std::FILE *) 0;
      throw;
    }
  }

  // Match tapeutil/tapeio.cpp at 24 kHz. A TAPir file stores the bytes
  // starting at 00 6A, but no timing information.
  namespace {
    const unsigned int pilotPeriod = 10, syncPeriod = 16;
    const unsigned int headCycles = 6000, dataCycles = 4800, tailCycles = 150;
    const unsigned int gapSamples = 6000, fileGapSamples = 24000;

    unsigned int tapirByteSamples(unsigned int b)
    {
      // A zero bit lasts 12 samples, a one bit 8.
      b -= (b >> 1) & 0x55U;
      b = (b & 0x33U) + ((b >> 2) & 0x33U);
      return 96U - 4U * ((b + (b >> 4)) & 15U);
    }
  }

  void Tape_EPTE::indexTAPir(size_t fileSize)
  {
    // The 128 offsets identify groups, not individual chunks. Scan once,
    // retaining only chunk sizes and types. Playback reads sequentially.
    if (chunkArray[0] != 0 || std::fseek(f, 512L, SEEK_SET) != 0)
      throw Exception("invalid TAPir group offsets");
    size_t pos = 512U;
    uint64_t samples = fileGapSamples;
    for (size_t i = 0; i < 128U && pos < fileSize; i++) {
      const size_t end = (i == 127U || !chunkArray[i + 1]
                          ? fileSize : size_t(chunkArray[i + 1]) + 512U);
      if (end <= pos || end > fileSize)
        throw Exception("invalid TAPir group offsets");
      while (pos < end) {
        const size_t start = pos;
        unsigned char buf[258];
        if (end - pos < 3 || std::fread(buf, 1, 3, f) != 3 ||
            buf[0] != 0 || buf[1] != 0x6A)
          throw Exception("invalid TAPir chunk header");
        const bool header = buf[2] == 0xFF;
        const unsigned int blocks = header ? 1U : buf[2];
        if (header && !tapirChunks.empty())
          samples += fileGapSamples;
        samples += 2U * gapSamples + syncPeriod +
                   ((header ? headCycles : dataCycles) + tailCycles) * pilotPeriod;
        samples += tapirByteSamples(0) + tapirByteSamples(0x6A) +
                   tapirByteSamples(buf[2]);
        pos += 3;
        for (unsigned int k = 0; k < blocks; k++) {
          const int len = std::fgetc(f);
          if (len == EOF)
            throw Exception("truncated TAPir data block");
          const size_t n = size_t(len ? len : 256) + 2U;
          if (end - pos < n + 1 || std::fread(buf, 1, n, f) != n)
            throw Exception("truncated TAPir data block");
          samples += tapirByteSamples(unsigned(len));
          for (size_t j = 0; j < n; j++)
            samples += tapirByteSamples(buf[j]);
          pos += n + 1;
        }
        // Tape positions are exposed as 32-bit sample counts.
        if (samples > 0xFFFFFFFFULL)
          throw Exception("TAPir tape too long");
        TAPirChunk chunk = { uint32_t(pos - start), header };
        tapirChunks.push_back(chunk);
      }
    }
    tapeLength = size_t(samples);
  }

  void Tape_EPTE::nextTAPirPulse()
  {
    if (outputState) {
      outputState = 0;
      samplesRemaining = halfPeriodSamples;
      return;
    }
    switch (tapirPhase) {
    case Legacy:
      return;   // handled by the original EPTE player
    case Gap:
      samplesRemaining = (chunkCnt ? 2U : 1U) * gapSamples;
      if (chunkCnt == tapirChunks.size()) {
        samplesRemaining = gapSamples + fileGapSamples;
        return;
      }
      if (chunkCnt && tapirChunks[chunkCnt].header)
        samplesRemaining += fileGapSamples;
      leaderSampleCnt = tapirChunks[chunkCnt].header ? headCycles : dataCycles;
      chunkBytesRemaining = tapirChunks[chunkCnt++].size;
      tapirPhase = Leader;
      return;
    case Leader:
    case Trailer:
      halfPeriodSamples = pilotPeriod / 2;
      if (!--leaderSampleCnt)
        tapirPhase = (tapirPhase == Leader ? Sync : Gap);
      break;
    case Sync:
      halfPeriodSamples = syncPeriod / 2;
      tapirPhase = Data;
      break;
    case Data:
      if (!bitsRemaining) {
        int b = std::fgetc(f);
        if (b == EOF)
          throw Exception("truncated TAPir data block");
        shiftReg = uint8_t(b);
        bitsRemaining = 8;
        --chunkBytesRemaining;
      }
      halfPeriodSamples = (shiftReg & 1) ? 4 : 6;
      shiftReg >>= 1;
      if (!--bitsRemaining && !chunkBytesRemaining) {
        leaderSampleCnt = tailCycles;
        tapirPhase = Trailer;
      }
      break;
    }
    outputState = 1 << (requestedBitsPerSample - 1);
    samplesRemaining = halfPeriodSamples;
  }

  Tape_EPTE::~Tape_EPTE()
  {
    if (f)
      std::fclose(f);
  }

  void Tape_EPTE::runOneSample_()
  {
    if (endOfTape) {
      outputState = 0;
      return;
    }
    if (tapirPhase != Legacy) {
      if (!samplesRemaining)
        nextTAPirPulse();
      --samplesRemaining;
      endOfTape = (++tapePosition == tapeLength);
      return;
    }
    if (!samplesRemaining) {
      outputState = (outputState == 0 ?
                     (1 << (requestedBitsPerSample - 1)) : 0);
      if (halfPeriodSamples == 8) {
        // sync bit
        if (outputState == 0)
          halfPeriodSamples = 6;
        samplesRemaining = 8;
      }
      else {
        if (outputState != 0 && leaderSampleCnt == 0) {
          if (!bitsRemaining) {
            if (chunkBytesRemaining) {
              chunkBytesRemaining--;
              shiftReg = uint8_t(std::fgetc(f));
              bytesRemaining--;
              bitsRemaining = 8;
            }
            else {
              // end of chunk, start leader
              halfPeriodSamples = 5;
              leaderSampleCnt = 120000; // 5 seconds
            }
          }
          if (bitsRemaining) {
            bitsRemaining--;
            if (!(shiftReg & 0x01))
              halfPeriodSamples = 6;    // bit = 0
            else
              halfPeriodSamples = 4;    // bit = 1
            shiftReg = shiftReg >> 1;
          }
        }
        samplesRemaining = halfPeriodSamples;
      }
    }
    if (leaderSampleCnt) {
      leaderSampleCnt--;
      if (!leaderSampleCnt) {
        if (!bytesRemaining) {
          endOfTape = true;             // end of tape
          outputState = 0;
          samplesRemaining = 0;
          tapePosition = tapeLength;
          return;
        }
        // sync bit
        halfPeriodSamples = 8;
        // next chunk
        size_t  startPos = 0;
        size_t  endPos = 0;
        if (chunkCnt < tapirChunks.size()) {
          // Other machines keep their existing five-second pilot.
          endPos = tapirChunks[chunkCnt++].size;
        }
        else if (chunkCnt < 128U) {
          startPos = size_t(chunkArray[chunkCnt]);
          if (++chunkCnt < 128U)
            endPos = size_t(chunkArray[chunkCnt]);
          std::fseek(f, long(startPos + 512U), SEEK_SET);
        }
        if (endPos > startPos)
          chunkBytesRemaining = endPos - startPos;
        else
          chunkBytesRemaining = bytesRemaining;
      }
    }
    if (samplesRemaining > 0)
      samplesRemaining--;
    tapePosition++;
    tapeLength = tapePosition + (bytesRemaining * 80) + leaderSampleCnt + 1;
  }

  void Tape_EPTE::setIsMotorOn(bool newState)
  {
    isMotorOn = newState;
  }

  void Tape_EPTE::stop()
  {
    isPlaybackOn = false;
    isRecordOn = false;
  }

  void Tape_EPTE::seek(double t)
  {
    if (t <= 0.0) {
      tapePosition = 0;
      outputState = 0;
      bytesRemaining = 0;
      endOfTape = false;
      shiftReg = 0x00;
      bitsRemaining = 0;
      halfPeriodSamples = 5;
      samplesRemaining = 0;
      leaderSampleCnt = 0;
      chunkBytesRemaining = 0;
      chunkCnt = 0;
      if (tapirPhase != Legacy) {
        tapirPhase = Gap;
        if (std::fseek(f, 512L, SEEK_SET) != 0)
          throw Exception("cannot rewind TAPir tape");
        return;
      }
      tapeLength = 0;
      if (std::fseek(f, 0L, SEEK_END) >= 0) {
        long    n = std::ftell(f);
        if (n > 512L) {
          bytesRemaining = size_t(n - 512L);
          tapeLength = bytesRemaining * 80;
          std::fseek(f, 512L, SEEK_SET);
        }
      }
    }
  }

  void Tape_EPTE::seekToCuePoint(bool isForward, double t)
  {
    (void) t;
    if (!isForward)
      this->seek(0.0);
  }

  void Tape_EPTE::addCuePoint()
  {
  }

  void Tape_EPTE::deleteNearestCuePoint()
  {
  }

  void Tape_EPTE::deleteAllCuePoints()
  {
  }

  // --------------------------------------------------------------------------

  Tape_TZX::Tape_TZX(const char *fileName, int bitsPerSample)
    : Tape(bitsPerSample),
      f((std::FILE *) 0)
  {
    tapeReset();
    if (fileName == (char *) 0 || fileName[0] == '\0')
      throw Exception("invalid tape file name");
    f = fileOpen(fileName, "rb");
    if (!f)
      throw Exception("error opening tape file");
    bool    isTZXFile = false;
    isTAPFile = false;
    if (std::fseek(f, 0L, SEEK_END) >= 0) {
      long    fileSize = std::ftell(f);
      if (fileSize >= 11L) {
        std::fseek(f, 0L, SEEK_SET);
        int     c = std::fgetc(f);
        if (c == int(tzxFileMagic[0])) {
          for (int i = 1; true; i++) {
            if (std::fgetc(f) != int(tzxFileMagic[i]))
              break;
            if (i == 8) {
              isTZXFile = true;
              break;
            }
          }
        }
        else if (c == 0x13 && fileSize >= 21L) {
          if (std::fgetc(f) == 0x00) {
            if (std::fgetc(f) == 0x00) {
              uint8_t tmp = 0x00;
              for (int i = 1; i < 19; i++) {
                c = std::fgetc(f);
                if (c == EOF) {
                  tmp = 0xFF;
                  break;
                }
                tmp = tmp ^ uint8_t(c & 0xFF);
              }
              isTAPFile = (tmp == 0x00);
            }
          }
        }
      }
    }
    if (!(isTZXFile | isTAPFile)) {
      std::fclose(f);
      throw Exception("invalid tape file header");
    }
    sampleRate = (isTAPFile ? 53030L : 109375L);        // 3500000 / 66 or 32
    this->seek(0.0);
  }

  Tape_TZX::~Tape_TZX()
  {
    if (f)
      std::fclose(f);
  }

  void Tape_TZX::tapeReset()
  {
    if (tapeLength < 1)
      tapeLength = 1;
    else if (tapeLength > (tapePosition + (size_t(sampleRate) << 1)))
      tapeLength = tapePosition + (size_t(sampleRate) << 1);
    currentBlockType = 0x00;
    currentMode = 0x04;
    endOfTape = true;
    shiftReg = 0x00;
    pulseTimer = 0U;
    pulseLength = 0U;
    pulseCnt = 0U;
    pilotPulseLength = 0;
    syncPulseLength1 = 0;
    syncPulseLength2 = 0;
    bit0PulseLength = 0;
    bit1PulseLength = 0;
    bit0PulseCnt = 0;
    bit1PulseCnt = 0;
    pilotPulseCnt = 0;
    lastByteBits = 8;
    pulseSequencePulsesLeft = 0;
    pauseLength = 0U;
    clockFrequency = 3500000U;
    dataBlockBytesLeft = 0U;
    directRecordingSampleRate = 0U;
    directRecordingTimer = 0U;
    cswSampleRate = 0U;
    cswRemainder = 0U;
    cswPulsesLeft = 0U;
    loopFilePos = 0U;
    loopStartTime = 0;
    loopRepeatCnt = 0;
  }

  bool Tape_TZX::readByte(uint8_t& n)
  {
    int     c = std::fgetc(f);
    if (c == EOF) {
      n = 0x00;
      tapeReset();
      return false;
    }
    n = uint8_t(c & 0xFF);
    return true;
  }

  bool Tape_TZX::readUInt16(uint16_t& n)
  {
    int     c = std::fgetc(f);
    if (c != EOF) {
      n = uint16_t(c & 0xFF);
      c = std::fgetc(f);
      if (c != EOF) {
        n = n | (uint16_t(c & 0xFF) << 8);
        return true;
      }
    }
    n = 0x0000;
    tapeReset();
    return false;
  }

  bool Tape_TZX::readUInt24(uint32_t& n)
  {
    int     c = std::fgetc(f);
    if (c != EOF) {
      n = uint32_t(c & 0xFF);
      c = std::fgetc(f);
      if (c != EOF) {
        n = n | (uint32_t(c & 0xFF) << 8);
        c = std::fgetc(f);
        if (c != EOF) {
          n = n | (uint32_t(c & 0xFF) << 16);
          return true;
        }
      }
    }
    n = 0U;
    tapeReset();
    return false;
  }

  bool Tape_TZX::readUInt32(uint32_t& n)
  {
    int     c = std::fgetc(f);
    if (c != EOF) {
      n = uint32_t(c & 0xFF);
      c = std::fgetc(f);
      if (c != EOF) {
        n = n | (uint32_t(c & 0xFF) << 8);
        c = std::fgetc(f);
        if (c != EOF) {
          n = n | (uint32_t(c & 0xFF) << 16);
          c = std::fgetc(f);
          if (c != EOF) {
            n = n | (uint32_t(c & 0xFF) << 24);
            return true;
          }
        }
      }
    }
    n = 0U;
    tapeReset();
    return false;
  }

  uint32_t Tape_TZX::convertPulseLength(uint32_t n, uint32_t clockFreq_)
  {
    if (clockFreq_ == 0U)
      clockFreq_ = clockFrequency;
    return uint32_t(((uint64_t(n) * uint32_t(sampleRate)) + (clockFreq_ >> 1))
                    / clockFreq_);
  }

  void Tape_TZX::setPauseMode(uint32_t pauseLength_)
  {
    if (pauseLength_ > 0U)
      pauseLength = pauseLength_;
    else
      pauseLength_ = pauseLength;
    currentMode = 0x04;
    pulseLength = (uint32_t(sampleRate) + 500U) / 1000U;
    pulseTimer = pulseLength;
    pulseCnt = (pauseLength * uint32_t(sampleRate) + (pulseLength * 500U))
               / (pulseLength * 1000U);
  }

  bool Tape_TZX::setStandardPilotCount()
  {
    int flag = (dataBlockBytesLeft ? std::fgetc(f) : EOF);
    if (flag == EOF || std::ungetc(flag, f) == EOF) {
      tapeReset();
      return false;
    }
    pilotPulseCnt = (flag < 128 ? 8063 : 3223);
    return true;
  }

  bool Tape_TZX::cswNextPulse(bool advanceLevel)
  {
    // CSW RLE stores one duration per pulse; a zero byte introduces a
    // little-endian 32-bit duration. Keep the stream within the block.
    while (cswPulsesLeft) {
      if (advanceLevel)
        outputState = (outputState == 0 ? (1 << (requestedBitsPerSample - 1)) : 0);
      advanceLevel = true;
      uint8_t shortDuration = 0;
      uint32_t duration = 0;
      if (!dataBlockBytesLeft || !readByte(shortDuration))
        break;
      --dataBlockBytesLeft;
      duration = shortDuration;
      if (shortDuration == 0) {
        if (dataBlockBytesLeft < 4U || !readUInt32(duration))
          break;
        dataBlockBytesLeft -= 4U;
      }
      --cswPulsesLeft;
      if (!duration || (!cswPulsesLeft && dataBlockBytesLeft)) {
        tapeReset();
        outputState = 0;
        return false;
      }
      // Carry fractional samples across the block instead of rounding
      // each pulse independently. Very short pulses can be unobservable.
      uint64_t ticks = uint64_t(duration) * uint32_t(sampleRate) + cswRemainder;
      uint64_t samples = ticks / cswSampleRate;
      cswRemainder = uint32_t(ticks % cswSampleRate);
      if (samples > 0xFFFFFFFFULL) {
        tapeReset();
        outputState = 0;
        return false;
      }
      if (samples) {
        pulseTimer = pulseLength = uint32_t(samples);
        pulseCnt = 1U;
        return true;
      }
      if (!cswPulsesLeft)
        return false;
    }
    if (!cswPulsesLeft && !dataBlockBytesLeft && !endOfTape)
      return false;
    tapeReset();
    outputState = 0;
    return false;
  }

  void Tape_TZX::readNextTZXBlock()
  {
    if (isTAPFile) {
      pilotPulseLength = uint16_t(convertPulseLength(2168));
      syncPulseLength1 = uint16_t(convertPulseLength(667));
      syncPulseLength2 = uint16_t(convertPulseLength(735));
      bit0PulseLength = uint16_t(convertPulseLength(855));
      bit1PulseLength = uint16_t(convertPulseLength(1710));
      bit0PulseCnt = 2;
      bit1PulseCnt = 2;
      lastByteBits = 8;
      pauseLength = 1500U;
      {
        uint16_t  tmp = 0;
        if (!readUInt16(tmp))
          return;
        dataBlockBytesLeft = tmp;
      }
      if (!setStandardPilotCount())
        return;
      currentMode = 0x00;
      pulseTimer = pilotPulseLength;
      pulseLength = pilotPulseLength;
      pulseCnt = pilotPulseCnt;
      return;
    }
    while (true) {
      {
        int     tmp = std::fgetc(f);
        if (tmp == EOF) {
          tapeReset();
          return;
        }
        currentBlockType = uint8_t(tmp & 0xFF);
      }
      switch (currentBlockType) {
      case 0x10:                        // standard speed data block
      case 0x11:                        // turbo speed data block
        if (currentBlockType == 0x10) {
          pilotPulseLength = 2168;
          syncPulseLength1 = 667;
          syncPulseLength2 = 735;
          bit0PulseLength = 855;
          bit1PulseLength = 1710;
          lastByteBits = 8;
        }
        else {
          if (!readUInt16(pilotPulseLength))
            return;
          if (!readUInt16(syncPulseLength1))
            return;
          if (!readUInt16(syncPulseLength2))
            return;
          if (!readUInt16(bit0PulseLength))
            return;
          if (!readUInt16(bit1PulseLength))
            return;
          if (!readUInt16(pilotPulseCnt))
            return;
          if (!readByte(lastByteBits))
            return;
        }
        pilotPulseLength = uint16_t(convertPulseLength(pilotPulseLength));
        syncPulseLength1 = uint16_t(convertPulseLength(syncPulseLength1));
        syncPulseLength2 = uint16_t(convertPulseLength(syncPulseLength2));
        bit0PulseLength = uint16_t(convertPulseLength(bit0PulseLength));
        bit1PulseLength = uint16_t(convertPulseLength(bit1PulseLength));
        bit0PulseCnt = 2;
        bit1PulseCnt = 2;
        lastByteBits = ((lastByteBits + 7) & 7) + 1;
        {
          uint16_t  tmp = 0;
          if (!readUInt16(tmp))
            return;
          pauseLength = tmp;
        }
        if (currentBlockType == 0x10) {
          uint16_t  tmp = 0;
          if (!readUInt16(tmp))
            return;
          dataBlockBytesLeft = tmp;
          if (!setStandardPilotCount())
            return;
        }
        else {
          if (!readUInt24(dataBlockBytesLeft))
            return;
        }
        currentMode = 0x00;
        pulseTimer = pilotPulseLength;
        pulseLength = pilotPulseLength;
        pulseCnt = pilotPulseCnt;
        break;
      case 0x12:                        // pure tone
        {
          uint16_t  tmp = 0;
          if (!readUInt16(tmp))
            return;
          currentMode = 0x04;
          pulseLength = convertPulseLength(tmp);
          pulseTimer = pulseLength;
          if (!readUInt16(tmp))
            return;
          pulseCnt = tmp;
        }
        break;
      case 0x13:                        // pulse sequence
        if (!readByte(pulseSequencePulsesLeft))
          return;
        if (pulseSequencePulsesLeft > 0) {
          pulseSequencePulsesLeft--;
          uint16_t  tmp = 0;
          if (!readUInt16(tmp))
            return;
          currentMode = 0x05;
          pulseLength = convertPulseLength(tmp);
          pulseTimer = pulseLength;
          pulseCnt = 1U;
        }
        else {
          continue;
        }
        break;
      case 0x14:                        // pure data block
        if (!readUInt16(bit0PulseLength))
          return;
        if (!readUInt16(bit1PulseLength))
          return;
        if (!readByte(lastByteBits))
          return;
        bit0PulseLength = uint16_t(convertPulseLength(bit0PulseLength));
        bit1PulseLength = uint16_t(convertPulseLength(bit1PulseLength));
        bit0PulseCnt = 2;
        bit1PulseCnt = 2;
        lastByteBits = ((lastByteBits + 7) & 7) + 1;
        {
          uint16_t  tmp = 0;
          if (!readUInt16(tmp))
            return;
          pauseLength = tmp;
        }
        if (!readUInt24(dataBlockBytesLeft))
          return;
        if (dataBlockBytesLeft < 1U && pauseLength < 1U)
          continue;
        currentMode = 0x03;
        shiftReg = 0x80;
        dataBlockNextBit();
        break;
      case 0x15:                        // direct recording
        {
          uint16_t  tmp = 0;
          if (!readUInt16(tmp))
            return;
          if (tmp < 32) {
            tapeReset();                // invalid sample rate
            return;
          }
          directRecordingSampleRate = (clockFrequency + (uint32_t(tmp) >> 1))
                                      / uint32_t(tmp);
          directRecordingTimer = directRecordingSampleRate >> 1;
          if (!readUInt16(tmp))
            return;
          pauseLength = tmp;
        }
        if (!readByte(lastByteBits))
          return;
        lastByteBits = ((lastByteBits + 7) & 7) + 1;
        if (!readUInt24(dataBlockBytesLeft))
          return;
        if (dataBlockBytesLeft < 1U && pauseLength < 1U)
          continue;
        currentMode = 0x06;
        shiftReg = 0x80;
        directRecordingNextBit();
        break;
      case 0x18:                        // CSW recording (RLE)
        {
          uint32_t blockLength = 0;
          uint16_t pause = 0;
          uint8_t compression = 0;
          if (!readUInt32(blockLength) || blockLength < 10U ||
              !readUInt16(pause) || !readUInt24(cswSampleRate) ||
              !readByte(compression) || !readUInt32(cswPulsesLeft) ||
              compression != 1 || !cswSampleRate) {
            tapeReset();
            outputState = 0;
            return;
          }
          dataBlockBytesLeft = blockLength - 10U;
          if (cswPulsesLeft > dataBlockBytesLeft ||
              uint64_t(dataBlockBytesLeft) > uint64_t(cswPulsesLeft) * 5U) {
            tapeReset();
            outputState = 0;
            return;
          }
          pauseLength = pause;
          cswRemainder = cswSampleRate >> 1;
          currentMode = 0x07;
          if (cswPulsesLeft && cswNextPulse(false))
            return;
          if (endOfTape)
            return;
          if (pauseLength) {
            setPauseMode();
            return;
          }
        }
        continue;
      case 0x20:                        // pause or stop tape
        {
          uint16_t  tmp = 0;
          if (!readUInt16(tmp))
            return;
          if (tmp == 0) {
            this->stop();
            continue;
          }
          setPauseMode(tmp);
          return;
        }
        break;
      case 0x21:                        // group start (ignored)
        {
          uint8_t tmp = 0;
          if (!readByte(tmp))
            return;
          while (tmp > 0) {
            uint8_t tmp2 = 0x00;
            if (!readByte(tmp2))
              return;
            tmp--;
          }
        }
        continue;
      case 0x22:                        // group end (ignored)
        continue;
      case 0x24:                        // loop start
        {
          if (!readUInt16(loopRepeatCnt))
            return;
          long    tmp = std::ftell(f);
          if (tmp > 0L) {
            loopFilePos = uint32_t(tmp);
            loopStartTime = tapePosition;
          }
          else {
            tapeReset();
            return;
          }
        }
        continue;
      case 0x25:                        // loop end
        if (loopRepeatCnt > 0) {
          loopRepeatCnt--;
          if (loopRepeatCnt > 0) {
            if (tapePosition <= loopStartTime) {
              tapeReset();
              return;
            }
            if (std::fseek(f, long(loopFilePos), SEEK_SET) < 0) {
              tapeReset();
              return;
            }
          }
        }
        continue;
      case 0x2A:                        // stop the tape in 48K mode (ignored)
        {
          uint32_t  tmp = 0U;
          if (!readUInt32(tmp))
            return;
          if (tmp != 0U) {
            tapeReset();
            return;
          }
        }
        continue;
      case 0x2B:                        // set signal level
        {
          uint32_t  tmp = 0U;
          if (!readUInt32(tmp))
            return;
          if (tmp != 1U) {
            tapeReset();
            return;
          }
          uint8_t   tmp2 = 0x00;
          if (!readByte(tmp2))
            return;
          outputState = (tmp2 ? (1 << (requestedBitsPerSample - 1)) : 0);
        }
        continue;
      case 0x30:                        // text description (ignored)
        {
          uint8_t tmp = 0;
          if (!readByte(tmp))
            return;
          while (tmp > 0) {
            uint8_t tmp2 = 0x00;
            if (!readByte(tmp2))
              return;
            tmp--;
          }
        }
        continue;
      case 0x31:                        // message block (ignored)
        {
          uint8_t tmp = 0;
          if (!readByte(tmp))
            return;
          if (!readByte(tmp))
            return;
          while (tmp > 0) {
            uint8_t tmp2 = 0x00;
            if (!readByte(tmp2))
              return;
            tmp--;
          }
        }
        continue;
      case 0x32:                        // archive info (ignored)
        {
          uint16_t  tmp = 0;
          if (!readUInt16(tmp))
            return;
          while (tmp > 0) {
            uint8_t tmp2 = 0x00;
            if (!readByte(tmp2))
              return;
            tmp--;
          }
        }
        continue;
      case 0x33:                        // hardware type (ignored)
        {
          uint8_t tmp = 0;
          if (!readByte(tmp))
            return;
          for (int i = int(tmp) * 3; i > 0; i--) {
            uint8_t tmp2 = 0x00;
            if (!readByte(tmp2))
              return;
          }
        }
        continue;
      case 0x35:                        // custom info block (ignored)
        {
          uint32_t  tmp = 0U;
          uint8_t   tmp2 = 0x00;
          for (int i = 0; i < 16; i++) {
            if (!readByte(tmp2))
              return;
          }
          if (!readUInt32(tmp))
            return;
          while (tmp > 0U) {
            if (!readByte(tmp2))
              return;
            tmp--;
          }
        }
        continue;
      case 0x5A:                        // glue block
        for (int i = 1; i <= 9; i++) {
          uint8_t tmp = 0x00;
          if (!readByte(tmp))
            return;
          if (i < 9 && tmp != uint8_t(tzxFileMagic[i])) {
            tapeReset();
            return;
          }
        }
        continue;
      default:                          // anything else is invalid/unsupported
        tapeReset();
        return;
      }
      break;
    }
  }

  void Tape_TZX::directRecordingNextBit()
  {
    uint8_t bitVal = shiftReg & 0x80;
    shiftReg = (shiftReg & 0x7F) << 1;
    if (shiftReg == 0x00) {
      if (dataBlockBytesLeft > 0U) {
        dataBlockBytesLeft--;
        if (!readByte(shiftReg))
          return;
        bitVal = shiftReg & 0x80;
        shiftReg = ((shiftReg & 0x7F) << 1) | 0x01;
        if (dataBlockBytesLeft == 0U) {
          shiftReg = (shiftReg & uint8_t(256 - (1 << (8 - lastByteBits))))
                     | uint8_t(1 << (8 - lastByteBits));
        }
      }
      else if (pauseLength > 0U) {
        setPauseMode();
        return;
      }
      else {
        readNextTZXBlock();
        return;
      }
    }
    outputState = (bitVal == 0 ? 0 : (1 << (requestedBitsPerSample - 1)));
    directRecordingTimer = directRecordingTimer + uint32_t(sampleRate);
    pulseLength = directRecordingTimer / directRecordingSampleRate;
    directRecordingTimer = directRecordingTimer % directRecordingSampleRate;
    pulseTimer = pulseLength;
    pulseCnt = 1U;
  }

  void Tape_TZX::dataBlockNextBit()
  {
    uint8_t bitVal = shiftReg & 0x80;
    shiftReg = (shiftReg & 0x7F) << 1;
    if (shiftReg == 0x00) {
      if (dataBlockBytesLeft > 0U) {
        dataBlockBytesLeft--;
        if (!readByte(shiftReg))
          return;
        bitVal = shiftReg & 0x80;
        shiftReg = ((shiftReg & 0x7F) << 1) | 0x01;
        if (dataBlockBytesLeft == 0U) {
          shiftReg = (shiftReg & uint8_t(256 - (1 << (8 - lastByteBits))))
                     | uint8_t(1 << (8 - lastByteBits));
        }
      }
      else if (pauseLength > 0U) {
        setPauseMode();
        return;
      }
      else {
        readNextTZXBlock();
        return;
      }
    }
    if (bitVal == 0) {
      pulseLength = bit0PulseLength;
      pulseCnt = bit0PulseCnt;
    }
    else {
      pulseLength = bit1PulseLength;
      pulseCnt = bit1PulseCnt;
    }
    pulseTimer = pulseLength;
  }

  void Tape_TZX::runOneSample_()
  {
    if (endOfTape) {
      if (tapePosition < tapeLength)
        tapePosition++;
      else
        outputState = 0;
      return;
    }
    tapePosition++;
    tapeLength = (tapeLength >= (tapePosition + (size_t(sampleRate) << 1)) ?
                  tapeLength : (tapePosition + (size_t(sampleRate) << 1)));
    if (pulseTimer > 1U) {
      pulseTimer--;
      return;
    }
    // Direct and CSW recordings retain the last played level when the
    // block finishes; only pulse-based blocks toggle at every boundary.
    if (currentMode == 0x07) {
      if (cswNextPulse(true) || endOfTape)
        return;
      if (pauseLength)
        setPauseMode();
      else
        readNextTZXBlock();
      return;
    }
    if (currentMode != 0x06)
      outputState = (outputState == 0 ? (1 << (requestedBitsPerSample - 1)) : 0);
    pulseTimer = pulseLength;
    if (currentMode == 0x04) {
      if (currentBlockType != 0x12)
        outputState = 0;                // pause: force output to 0 after 1 ms
    }
    if (pulseCnt > 1U) {
      pulseCnt--;
      return;
    }
    switch (currentMode) {
    case 0x00:                          // data block pilot tone
      pulseLength = syncPulseLength1;
      pulseCnt = 1U;
      currentMode++;
      break;
    case 0x01:                          // data block sync pulse 1
      pulseLength = syncPulseLength2;
      pulseCnt = 1U;
      currentMode++;
      break;
    case 0x02:                          // data block sync pulse 2
      shiftReg = 0x80;
      currentMode++;
    case 0x03:                          // data block bytes
      dataBlockNextBit();
      break;
    case 0x04:                          // pause after data block
      readNextTZXBlock();
      break;
    case 0x05:                          // pulse sequence
      if (pulseSequencePulsesLeft > 0) {
        pulseSequencePulsesLeft--;
        uint16_t  tmp = 0;
        if (!readUInt16(tmp))
          return;
        pulseLength = convertPulseLength(tmp);
        pulseCnt = 1U;
      }
      else {
        readNextTZXBlock();
      }
      break;
    case 0x06:                          // direct recording
      directRecordingNextBit();
      break;
    }
    pulseTimer = pulseLength;
  }

  void Tape_TZX::setIsMotorOn(bool newState)
  {
    isMotorOn = newState;
  }

  void Tape_TZX::stop()
  {
    isPlaybackOn = false;
    isRecordOn = false;
  }

  void Tape_TZX::seek(double t)
  {
    if (t <= 0.0) {
      tapeReset();
      tapePosition = 0;
      if (std::fseek(f, (isTAPFile ? 0L : 10L), SEEK_SET) >= 0) {
        endOfTape = false;
        outputState = 0;
        setPauseMode(150U);
      }
    }
  }

  void Tape_TZX::seekToCuePoint(bool isForward, double t)
  {
    (void) t;
    if (!isForward)
      this->seek(0.0);
  }

  void Tape_TZX::addCuePoint()
  {
  }

  void Tape_TZX::deleteNearestCuePoint()
  {
  }

  void Tape_TZX::deleteAllCuePoints()
  {
  }

  // --------------------------------------------------------------------------
#ifndef EXCLUDE_SOUND_LIBS

#ifndef EXCLUDE_SOUND_LIBS
  Tape_SoundFile::TapeFilter::TapeFilter(size_t irSamples)
  {
    if (irSamples < 16 || irSamples > 32768 ||
        (irSamples & (irSamples - 1)) != 0)
      throw std::exception();
    irFFT.resize(irSamples << 2);
    fftBuf.resize(irSamples << 2);
    outBuf.resize(irSamples);
    sampleCnt = 0;
    for (size_t i = 0; i < (irSamples << 2); i++)
      irFFT[i] = 0.0f;
    irFFT[irSamples >> 1] = 1.0f;
    this->fft(&(irFFT.front()), (irSamples << 1), false);
    for (size_t i = 0; i < (irSamples << 2); i++)
      fftBuf[i] = 0.0f;
    for (size_t i = 0; i < irSamples; i++)
      outBuf[i] = 0.0f;
  }

  Tape_SoundFile::TapeFilter::~TapeFilter()
  {
  }

  void Tape_SoundFile::TapeFilter::setFilterParameters(float sampleRate,
                                                       float minFreq,
                                                       float maxFreq)
  {
    size_t  n = outBuf.size();
    // calculate linear phase filter
    size_t  fhpp, fhps, flpp, flps;
    fhpp = size_t(long(float(long(n)) * (minFreq / sampleRate) + 0.5f));
    fhps = size_t(long(float(long(n)) * (0.25f * minFreq / sampleRate) + 0.5f));
    flpp = size_t(long(float(long(n)) * (maxFreq / sampleRate) + 0.5f));
    flps = size_t(long(float(long(n)) * (4.0f * maxFreq / sampleRate) + 0.5f));
    for (size_t i = 0; i <= (n >> 1); i++) {
      double  a = 1.0 / double(long(n));
      if (i <= fhps || i >= flps)
        a = 0.0;
      else {
        if (i > fhps && i < fhpp) {
          double  w = std::sin(2.0 * std::atan(1.0)
                               * double(long(i - fhps))
                               / double(long(fhpp - fhps)));
          a *= (w * w);
        }
        if (i > flpp && i < flps) {
          double  w = std::cos(2.0 * std::atan(1.0)
                               * double(long(i - flpp))
                               / double(long(flps - flpp)));
          a *= (w * w);
        }
      }
      irFFT[(i << 1) + 0] = float((i & 1) == 0 ? a : -a);
      irFFT[(i << 1) + 1] = 0.0f;
    }
    // apply von Hann window to impulse response
    this->fft(&(irFFT.front()), n, true);
    for (size_t i = 0; i < n; i++) {
      double  w = std::sin(4.0 * std::atan(1.0) * double(long(i))
                                                / double(long(n)));
      irFFT[i] *= float(w * w);
    }
    // pad to double length
    for (size_t i = n; i < (n << 1); i++)
      irFFT[i] = 0.0f;
    this->fft(&(irFFT.front()), (n << 1), false);
  }

  float Tape_SoundFile::TapeFilter::processSample(float inputSignal)
  {
    size_t  n = outBuf.size();
    if (sampleCnt >= n) {
      sampleCnt = 0;
      // copy remaining samples from previous buffer
      for (size_t i = 0; i < n; i++)
        outBuf[i] = fftBuf[i + n];
      // pad input to double length
      for (size_t i = n; i < (n << 1); i++)
        fftBuf[i] = 0.0f;
      // convolve
      this->fft(&(fftBuf.front()), (n << 1), false);
      for (size_t i = 0; i <= n; i++) {
        double  re1 = fftBuf[(i << 1) + 0];
        double  im1 = fftBuf[(i << 1) + 1];
        double  re2 = irFFT[(i << 1) + 0];
        double  im2 = irFFT[(i << 1) + 1];
        fftBuf[(i << 1) + 0] = re1 * re2 - im1 * im2;
        fftBuf[(i << 1) + 1] = re1 * im2 + im1 * re2;
      }
      this->fft(&(fftBuf.front()), (n << 1), true);
      // mix new buffer to output
      for (size_t i = 0; i < n; i++)
        outBuf[i] += fftBuf[i];
    }
    fftBuf[sampleCnt] = inputSignal;
    float   outputSignal = outBuf[sampleCnt] / float(long(n));
    sampleCnt++;
    return outputSignal;
  }

  void Tape_SoundFile::TapeFilter::fft(float *buf, size_t n, bool isInverse)
  {
    // check FFT size
    if (n < 16 || n > 65536 || (n & (n - 1)) != 0)
      throw std::exception();
    if (!isInverse) {
      // convert real data to interleaved real/imaginary format
      size_t  i = n;
      do {
        i--;
        buf[(i << 1) + 0] = buf[i];
        buf[(i << 1) + 1] = 0.0f;
      } while (i);
    }
    else {
      buf[1] = 0.0f;
      buf[n + 1] = 0.0f;
      for (size_t i = 1; i < (n >> 1); i++) {
        buf[((n - i) << 1) + 0] = buf[(i << 1) + 0];
        buf[((n - i) << 1) + 1] = -(buf[(i << 1) + 1]);
      }
    }
    // pack data in reverse bit order
    size_t  i, j;
    for (i = 0, j = 0; i < n; i++) {
      if (i < j) {
        float   tmp1 = buf[(i << 1) + 0];
        float   tmp2 = buf[(i << 1) + 1];
        buf[(i << 1) + 0] = buf[(j << 1) + 0];
        buf[(i << 1) + 1] = buf[(j << 1) + 1];
        buf[(j << 1) + 0] = tmp1;
        buf[(j << 1) + 1] = tmp2;
      }
      for (size_t k = (n >> 1); k > 0; k >>= 1) {
        j ^= k;
        if ((j & k) != 0)
          break;
      }
    }
    // calculate FFT
    for (size_t k = 1; k < n; k <<= 1) {
      double  ph_inc_re = std::cos(4.0 * std::atan(1.0) / double(long(k)));
      double  ph_inc_im = std::sin((isInverse ? 4.0 : -4.0)
                                   * std::atan(1.0) / double(long(k)));
      for (j = 0; j < n; j += (k << 1)) {
        double  ph_re = 1.0;
        double  ph_im = 0.0;
        for (i = j; i < (j + k); i++) {
          double  re1 = buf[(i << 1) + 0];
          double  im1 = buf[(i << 1) + 1];
          double  re2 = buf[((i + k) << 1) + 0];
          double  im2 = buf[((i + k) << 1) + 1];
          buf[(i << 1) + 0] = float(re1 + re2 * ph_re - im2 * ph_im);
          buf[(i << 1) + 1] = float(im1 + re2 * ph_im + im2 * ph_re);
          buf[((i + k) << 1) + 0] = float(re1 - re2 * ph_re + im2 * ph_im);
          buf[((i + k) << 1) + 1] = float(im1 - re2 * ph_im - im2 * ph_re);
          double  tmp = ph_re * ph_inc_re - ph_im * ph_inc_im;
          ph_im = ph_re * ph_inc_im + ph_im * ph_inc_re;
          ph_re = tmp;
        }
      }
    }
    if (!isInverse) {
      buf[1] = 0.0f;
      buf[n + 1] = 0.0f;
    }
    else {
      // convert from interleaved real/imaginary format to pure real data
      for (i = 0; i < n; i++)
        buf[i] = buf[(i << 1) + 0];
      for (i = n; i < (n << 1); i++)
        buf[i] = 0.0f;
    }
  }

  // --------------------------------------------------------------------------

  bool Tape_SoundFile::writeBuffer_()
  {
    sf_count_t  filePos = sf_count_t((tapePosition >> 10) << 10);
    if (sf_seek(sf, filePos, SEEK_SET) != filePos)
      return false;
    // write data
    long    n = long(sf_writef_short(sf, &(buf.front()), sf_count_t(1024)));
    n = (n >= 0L ? n : 0L);
    size_t  endPos = filePos + size_t(n);
    if (endPos > tapeLength)
      tapeLength = endPos;
    return (n == 1024L);
  }

  void Tape_SoundFile::seek_(size_t pos_)
  {
    // clamp position to tape length
    size_t  pos = (pos_ < tapeLength ? pos_ : tapeLength);
    size_t  oldBlockNum = (tapePosition >> 10);
    size_t  newBlockNum = (pos >> 10);

    if (newBlockNum == oldBlockNum) {
      tapePosition = pos;
      return;
    }
    bool    err = false;
    try {
      // flush any pending file changes
      flushBuffer_();
    }
    catch (...) {
      err = true;
    }
    tapePosition = pos;
    // FIXME: should check for errors ?
    (void) sf_seek(sf, sf_count_t(newBlockNum << 10), SEEK_SET);
    // fill buffer
    int   n = int(sf_readf_short(sf, &(buf.front()), sf_count_t(1024)));
    n = (n >= 0 ? n : 0) * nChannels;
    for ( ; n < int(buf.size()); n++)
      buf[n] = 0;
    if (err)
      throw Exception("error writing tape file - is the disk full ?");
  }

  void Tape_SoundFile::flushBuffer_()
  {
    if (isBufferDirty) {
      bool    err = !(writeBuffer_());
      isBufferDirty = false;
      if (err)
        throw Exception("error writing tape file - is the disk full ?");
    }
  }

  Tape_SoundFile::Tape_SoundFile(const char *fileName,
                                 int mode, int bitsPerSample)
    : Tape(bitsPerSample),
      sf((SNDFILE *) 0),
      nChannels(1),
      requestedChannel(0),
      enableFIRFilter(false),
      isBufferDirty(false),
      firFilter(2048)
  {
    if (fileName == (char *) 0 || fileName[0] == '\0')
      throw Exception("invalid tape file name");
    if (!(mode >= 0 && mode <= 2))
      throw Exception("invalid tape open mode parameter");
    isReadOnly = (mode == 2);
    if (!isReadOnly) {
      // check if file exists so that libsndfile does not create an empty file
      std::FILE *f = fileOpen(fileName, "rb");
      if (f)
        std::fclose(f);
      else
        throw Exception("error opening tape file");
    }
    SF_INFO sfinfo;
    std::memset(&sfinfo, 0, sizeof(SF_INFO));
    sf = sf_open(fileName, (isReadOnly ? SFM_READ : SFM_RDWR), &sfinfo);
    if (!sf) {
      if (!isReadOnly) {
        isReadOnly = true;
        sf = sf_open(fileName, SFM_READ, &sfinfo);
      }
      if (!sf)
        throw Exception("error opening tape file");
    }
    try {
      int32_t   nFrames = int32_t(sfinfo.frames);
      if (sf_count_t(nFrames) != sfinfo.frames)
        throw Exception("invalid tape file length");
      if (nFrames < 0 || nFrames >= 0x40000000)
        throw Exception("invalid tape file length");
      tapeLength = size_t(nFrames);
      if (sfinfo.samplerate < 10000 || sfinfo.samplerate > 120000)
        throw Exception("invalid tape file sample rate");
      sampleRate = sfinfo.samplerate;
      if (sfinfo.channels < 1 || sfinfo.channels > 16)
        throw Exception("invalid number of channels in tape file");
      nChannels = sfinfo.channels;
      if (!sfinfo.seekable)
        throw Exception("invalid tape file");
      switch (sfinfo.format & SF_FORMAT_SUBMASK) {
      case SF_FORMAT_IMA_ADPCM:
      case SF_FORMAT_MS_ADPCM:
        fileBitsPerSample = 4;
        break;
      case SF_FORMAT_PCM_S8:
      case SF_FORMAT_PCM_U8:
      case SF_FORMAT_ULAW:
      case SF_FORMAT_ALAW:
        fileBitsPerSample = 8;
        break;
      case SF_FORMAT_PCM_16:
        fileBitsPerSample = 16;
        break;
      case SF_FORMAT_PCM_24:
        fileBitsPerSample = 24;
        break;
      case SF_FORMAT_PCM_32:
      case SF_FORMAT_FLOAT:
        fileBitsPerSample = 32;
        break;
      case SF_FORMAT_DOUBLE:
        fileBitsPerSample = 64;
        break;
      default:
        throw Exception("invalid tape file format");
      }
      buf.resize(size_t(nChannels * 1024));
      // fill buffer
      int   n = int(sf_readf_short(sf, &(buf.front()), sf_count_t(1024)));
      n = (n >= 0 ? n : 0) * nChannels;
      for ( ; n < int(buf.size()); n++)
        buf[n] = 0;
    }
    catch (...) {
      (void) sf_close(sf);
      throw;
    }
  }

  Tape_SoundFile::~Tape_SoundFile()
  {
    // flush any pending file changes, and close file
    // FIXME: errors are not handled here
    try {
      flushBuffer_();
    }
    catch (...) {
    }
    (void) sf_close(sf);
  }

  void Tape_SoundFile::runOneSample_()
  {
    int   bufPos = (int(tapePosition & 0x03FF) * nChannels) + requestedChannel;
    int   tmp = buf[bufPos];
    if (isRecordOn) {
      int   tmp2 = (inputState >= 0 ? inputState : 0);
      switch (requestedBitsPerSample) {
      case 1:
        tmp2 = (tmp2 > 0 ? 16384 : -16384);
        break;
      case 2:
        tmp2 = ((tmp2 <= 3 ? tmp2 : 3) << 14) - 24576;
        break;
      case 4:
        tmp2 = ((tmp2 <= 15 ? tmp2 : 15) << 12) - 30720;
        break;
      case 8:
        tmp2 = ((tmp2 <= 255 ? tmp2 : 255) << 8) - 32640;
        break;
      }
      buf[bufPos] = short(tmp2);
      isBufferDirty = true;
    }
    if (enableFIRFilter) {
      float tmp2 = firFilter.processSample(float(tmp));
      tmp = int(tmp2 + (tmp2 >= 0.0f ? 0.5f : -0.5f));
    }
    tmp = tmp + 32768;
    tmp = (tmp >= 0 ? (tmp <= 65535 ? tmp : 65535) : 0);
    outputState = tmp >> (16 - requestedBitsPerSample);

    size_t  pos = tapePosition + 1;
    // unless recording, clamp position to tape length
    pos = ((pos < tapeLength || isRecordOn) ? pos : tapeLength);
    size_t  oldBlockNum = (tapePosition >> 10);
    size_t  newBlockNum = (pos >> 10);

    if (newBlockNum == oldBlockNum) {
      tapePosition = pos;
      return;
    }
    bool    err = false;
    try {
      // flush any pending file changes
      flushBuffer_();
    }
    catch (...) {
      err = true;
    }
    tapePosition = pos;
    // FIXME: should check for errors ?
    (void) sf_seek(sf, sf_count_t(newBlockNum << 10), SEEK_SET);
    // fill buffer
    int   n = int(sf_readf_short(sf, &(buf.front()), sf_count_t(1024)));
    n = (n >= 0 ? n : 0) * nChannels;
    for ( ; n < int(buf.size()); n++)
      buf[n] = short(-1);
    if (err)
      throw Exception("error writing tape file - is the disk full ?");
  }

  void Tape_SoundFile::setIsMotorOn(bool newState)
  {
    isMotorOn = newState;
    if (!isMotorOn)
      flushBuffer_();
  }

  void Tape_SoundFile::stop()
  {
    isPlaybackOn = false;
    isRecordOn = false;
    flushBuffer_();
  }

  void Tape_SoundFile::seek(double t)
  {
    this->seek_(size_t(long(t > 0.0 ? (t * double(sampleRate) + 0.5) : 0.0)));
  }

  void Tape_SoundFile::seekToCuePoint(bool isForward, double t)
  {
    if (isForward)
      this->seek(getPosition() + (t > 0.0 ? t : 0.0));
    else
      this->seek(getPosition() - (t > 0.0 ? t : 0.0));
  }

  void Tape_SoundFile::addCuePoint()
  {
  }

  void Tape_SoundFile::deleteNearestCuePoint()
  {
  }

  void Tape_SoundFile::deleteAllCuePoints()
  {
  }

  void Tape_SoundFile::setParameters(int requestedChannel_,
                                     bool enableFIRFilter_,
                                     float filterMinFreq_,
                                     float filterMaxFreq_)
  {
    requestedChannel =
        (requestedChannel_ >= 0 ?
         (requestedChannel_ < nChannels ? requestedChannel_ : (nChannels - 1))
         : 0);
    enableFIRFilter = enableFIRFilter_;
    if (enableFIRFilter) {
      firFilter.setFilterParameters(float(sampleRate),
                                    filterMinFreq_, filterMaxFreq_);
    }
  }
#endif // EXCLUDE_SOUND_LIBS

  // --------------------------------------------------------------------------

#endif

  // Some cassette archives store packed mono PCM with 1, 2 or 4 bits
  // per sample in a RIFF/WAVE container. Treating them as 8-bit PCM
  // shortens the signal and makes the data bytes writable as audio.
  // Normal byte-aligned WAV and other sound formats stay with libsndfile.
  class Tape_PackedWAV : public Tape {
   private:
    std::FILE *f;
    long      dataOffset;
    uint32_t  dataBytes;
    size_t    cachedBlock;
    uint8_t   buffer[2048];

    static uint16_t le16(const uint8_t *p)
    {
      return uint16_t(uint16_t(p[0]) | (uint16_t(p[1]) << 8));
    }
    static uint32_t le32(const uint8_t *p)
    {
      return uint32_t(p[0]) | (uint32_t(p[1]) << 8)
             | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
    }
    static bool readAt(std::FILE *file, uint64_t pos, uint8_t *p, size_t n)
    {
      return pos <= uint64_t((std::numeric_limits<long>::max)()) &&
             std::fseek(file, long(pos), SEEK_SET) == 0 &&
             std::fread(p, 1, n, file) == n;
    }

    Tape_PackedWAV(std::FILE *file, long offset, uint32_t bytes,
                   long rate, int bits, int requested)
      : Tape(requested), f(file), dataOffset(offset), dataBytes(bytes),
        cachedBlock(size_t(-1))
    {
      sampleRate = rate;
      fileBitsPerSample = bits;
      tapeLength = size_t((uint64_t(bytes) * 8U) / unsigned(bits));
    }

    virtual void runOneSample_()
    {
      if (tapePosition >= tapeLength) {
        outputState = 0;
        return;
      }
      const unsigned samplesPerByte = 8U / unsigned(fileBitsPerSample);
      const size_t bytePos = tapePosition / samplesPerByte;
      const size_t block = bytePos & ~(sizeof(buffer) - 1U);
      if (block != cachedBlock) {
        std::memset(buffer, 0, sizeof(buffer));
        const size_t count = std::min(sizeof(buffer), size_t(dataBytes) - block);
        // Initial parsing proved this offset is inside the declared data
        // chunk and representable by fseek. If the file is truncated
        // externally after opening, unread bytes remain silent.
        if (std::fseek(f, dataOffset + long(block), SEEK_SET) == 0)
          (void) std::fread(buffer, 1, count, f);
        cachedBlock = block;
      }
      const unsigned shift = 8U - unsigned(fileBitsPerSample) *
                                 (unsigned(tapePosition % samplesPerByte) + 1U);
      unsigned value = (buffer[bytePos - block] >> shift) &
                       ((1U << fileBitsPerSample) - 1U);
      if (requestedBitsPerSample > fileBitsPerSample)
        value <<= unsigned(requestedBitsPerSample - fileBitsPerSample);
      else
        value >>= unsigned(fileBitsPerSample - requestedBitsPerSample);
      outputState = int(value);
      ++tapePosition;
    }
   public:
    virtual ~Tape_PackedWAV()
    {
      std::fclose(f);
    }

    virtual void seek(double t)
    {
      if (!(t > 0.0))
        tapePosition = 0;
      else if (t >= getLength())
        tapePosition = tapeLength;
      else
        tapePosition = std::min(tapeLength, size_t(t * double(sampleRate) + 0.5));
      outputState = 0;
    }

    virtual void seekToCuePoint(bool isForward, double t)
    {
      const double step = (t > 0.0 ? t : 0.0);
      seek(getPosition() + (isForward ? step : -step));
    }

    // Return null for other formats. Once a packed PCM format is recognized,
    // a malformed container is an error, never a fallback to raw tape data.
    static Tape *openIfPacked(const char *fileName, int requested)
    {
      if (!fileName || !*fileName)
        return (Tape *) 0;
      std::unique_ptr<std::FILE, int(*)(std::FILE *)>
          file(fileOpen(fileName, "rb"), &std::fclose);
      if (!file || std::fseek(file.get(), 0L, SEEK_END) != 0)
        return (Tape *) 0;
      const long fileSize = std::ftell(file.get());
      uint8_t h[16];
      if (fileSize < 12 || !readAt(file.get(), 0, h, 12) ||
          std::memcmp(h, "RIFF", 4) || std::memcmp(h + 8, "WAVE", 4))
        return (Tape *) 0;
      const uint64_t riffEnd = uint64_t(le32(h + 4)) + 8U;
      const uint64_t actualEnd = uint64_t(fileSize);
      bool invalid = riffEnd < 12U || riffEnd > actualEnd;
      // For a truncated RIFF, still identify the real fmt chunk if present
      // before rejecting it, instead of passing it to the raw fallback.
      const uint64_t limit = invalid ? actualEnd : riffEnd;
      bool packed = false, fmtSeen = false, dataSeen = false;
      uint32_t rate = 0, bytes = 0;
      unsigned bits = 0;
      uint64_t dataPos = 0, pos = 12U;
      unsigned chunks = 0;
      while (pos < limit) {
        if (++chunks > 4096U || limit - pos < 8U ||
            !readAt(file.get(), pos, h, 8)) {
          invalid = true;
          break;
        }
        const uint32_t size = le32(h + 4);
        const uint64_t payload = pos + 8U;
        const bool isFmt = std::memcmp(h, "fmt ", 4) == 0;
        const bool isData = std::memcmp(h, "data", 4) == 0;
        if (isFmt) {
          if (fmtSeen || size < 16U || actualEnd - payload < 16U ||
              !readAt(file.get(), payload, h, 16)) {
            invalid = true;
            break;
          }
          fmtSeen = true;
          bits = le16(h + 14);
          packed = le16(h) == 1U && le16(h + 2) == 1U &&
                   (bits == 1U || bits == 2U || bits == 4U);
          if (!packed)
            return (Tape *) 0;
          rate = le32(h + 4);
          // Packed archive WAVs use a variety of byte-rate and block-align
          // metadata conventions. Length is derived from data bytes/bits,
          // not those byte-aligned PCM fields.
        }
        else if (isData) {
          if (dataSeen)
            invalid = true;
          dataSeen = true;
          bytes = size;
          dataPos = payload;
        }
        if (uint64_t(size) > limit - payload) {
          invalid = true;
          break;
        }
        pos = payload + size;
        if (size & 1U) {
          if (pos < limit)
            ++pos;
          else if (!isData)
            invalid = true;
          // Accept legacy odd data without a final pad only if it ends
          // exactly at the RIFF boundary.
        }
      }
      if (!packed)
        return (Tape *) 0;
      const uint64_t samples = (uint64_t(bytes) * 8U) / bits;
      if (invalid || pos != limit || !dataSeen || !bytes ||
          rate < 10000U || rate > 120000U ||
          samples > uint64_t((std::numeric_limits<uint32_t>::max)()) ||
          dataPos + bytes > riffEnd)
        throw Exception("invalid packed PCM WAV tape");
      Tape *t = new Tape_PackedWAV(file.get(), long(dataPos), bytes,
                                   long(rate), int(bits), requested);
      (void) file.release();
      return t;
    }
  };

  Tape *openTapeFile(const char *fileName, int mode,
                     long sampleRate_, int bitsPerSample, bool enterpriseTiming)
  {
    Tape    *t = (Tape *) 0;
    if (mode != 3) {
      try {
        t = new Tape_TZX(fileName, bitsPerSample);
      }
      catch (...) {
        try {
          t = new Tape_EPTE(fileName, bitsPerSample, enterpriseTiming);
        }
        catch (...) {
          // libsndfile may accept a packed PCM header as 8-bit audio.
          // Recognize only the packed mono format before its normal route.
          if (mode >= 0 && mode <= 2) {
            t = Tape_PackedWAV::openIfPacked(fileName, bitsPerSample);
            if (t)
              return t;
          }
#ifndef EXCLUDE_SOUND_LIBS
          try {
              t = new Tape_WAV(fileName, bitsPerSample);
          }
          catch (...) {
#ifndef EXCLUDE_SOUND_LIBS
            try {
              t = new Tape_SoundFile(fileName, mode, bitsPerSample);
            }
            catch (...) {
#endif // EXCLUDE_SOUND_LIBS
              t = new Tape_Ep128Emu(fileName, mode, sampleRate_, bitsPerSample);
#ifndef EXCLUDE_SOUND_LIBS
            }
#endif // EXCLUDE_SOUND_LIBS
          }
#else
          t = new Tape_Ep128Emu(fileName, mode, sampleRate_, bitsPerSample);
#endif
        }
      }
    }
    else {
      t = new Tape_Ep128Emu(fileName, mode, sampleRate_, bitsPerSample);
    }
    return t;
  }

}       // namespace Ep128Emu

