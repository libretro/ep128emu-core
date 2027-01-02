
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
#include "fileio.hpp"
#include "system.hpp"
#include "decompm2.hpp"

#include <cmath>
#include <map>

static const unsigned char  ep128EmuFile_Magic[16] = {
  0x5D, 0x12, 0xE4, 0xF4, 0xC9, 0xDA, 0xB6, 0x42,
  0x01, 0x33, 0xDE, 0x07, 0xD2, 0x34, 0xF2, 0x22
};

static const unsigned char  cpcSNAFile_Magic[8] = {
  0x4D, 0x56, 0x20, 0x2D, 0x20, 0x53, 0x4E, 0x41        // "MV - SNA"
};

static void getFullPathFileName(const char *fileName, std::string& fullName)
{
  fullName = Ep128Emu::getEp128EmuHomeDirectory();
#ifndef WIN32
  fullName += '/';
#else
  fullName += '\\';
#endif
  fullName += fileName;
}

// ----------------------------------------------------------------------------

namespace Ep128Emu {

  EP128EMU_REGPARM2 uint32_t File::hash_32(const unsigned char *buf,
                                           size_t nBytes)
  {
    size_t        n = nBytes >> 2;
    unsigned int  h = 1U;

    for (size_t i = 0; i < n; i++) {
      h ^=  ((unsigned int) buf[0] & 0xFFU);
      h ^= (((unsigned int) buf[1] & 0xFFU) << 8);
      h ^= (((unsigned int) buf[2] & 0xFFU) << 16);
      h ^= (((unsigned int) buf[3] & 0xFFU) << 24);
      buf += 4;
      uint64_t  tmp = (uint32_t) h * (uint64_t) 0xC2B0C3CCU;
      h = ((unsigned int) tmp ^ (unsigned int) (tmp >> 32)) & 0xFFFFFFFFU;
    }
    switch (uint8_t(nBytes) & 3) {
    case 3:
      h ^= (((unsigned int) buf[2] & 0xFFU) << 16);
    case 2:
      h ^= (((unsigned int) buf[1] & 0xFFU) << 8);
    case 1:
      h ^=  ((unsigned int) buf[0] & 0xFFU);
      {
        uint64_t  tmp = (uint32_t) h * (uint64_t) 0xC2B0C3CCU;
        h = ((unsigned int) tmp ^ (unsigned int) (tmp >> 32)) & 0xFFFFFFFFU;
      }
      break;
    default:
      break;
    }
    return uint32_t(h);
  }

  File::Buffer::Buffer()
  {
    buf = (unsigned char *) 0;
    this->clear();
  }

  File::Buffer::Buffer(const unsigned char *buf_, size_t nBytes)
  {
    buf = (unsigned char *) 0;
    this->clear();
    writeData(buf_, nBytes);
  }

  File::Buffer::~Buffer()
  {
    this->clear();
  }

  unsigned char File::Buffer::readByte()
  {
    if (curPos >= dataSize)
      throw Exception("unexpected end of data chunk");
    unsigned char c = buf[curPos++] & 0xFF;
    return c;
  }

  bool File::Buffer::readBoolean()
  {
    unsigned char c = readByte();
    return (c == 0 ? false : true);
  }

  int16_t File::Buffer::readInt16()
  {
    uint16_t  n = readByte();
    n = (n << 8) | readByte();
    return int16_t(n);
  }

  uint16_t File::Buffer::readUInt16()
  {
    uint16_t  n = readByte();
    n = (n << 8) | readByte();
    return n;
  }

  int32_t File::Buffer::readInt32()
  {
    uint32_t  n = readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    return int32_t(n);
  }

  uint32_t File::Buffer::readUInt32()
  {
    uint32_t  n = readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    return n;
  }

  int64_t File::Buffer::readInt64()
  {
    uint64_t  n = readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    return int64_t(n);
  }

  uint64_t File::Buffer::readUInt64()
  {
    uint64_t  n = readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    n = (n << 8) | readByte();
    return n;
  }

  uint64_t File::Buffer::readUIntVLen()
  {
    uint64_t  n = 0UL;
    uint8_t   i = 8, c;
    do {
      c = readByte();
      n = (n << 7) | uint64_t(c & 0x7F);
      i--;
    } while ((c & 0x80) != 0 && i != 0);
    return n;
  }

  double File::Buffer::readFloat()
  {
    int32_t   i = readInt32();
    uint32_t  f = readUInt32();
    return (double(i) + (double(f) * (1.0 / 4294967296.0)));
  }

  std::string File::Buffer::readString()
  {
    size_t  i, j;

    for (i = curPos; i < dataSize; i++) {
      if (buf[i] == 0)
        break;
    }
    if (i >= dataSize)
      throw Exception("unexpected end of data chunk while reading string");
    j = curPos;
    curPos = i + 1;
    return std::string(reinterpret_cast<char *>(&buf[j]));
  }

  void File::Buffer::writeByte(unsigned char n)
  {
    if (curPos >= allocSize) {
      size_t        newSize = ((allocSize + (allocSize >> 3)) | 255) + 1;
      unsigned char *newBuf = new unsigned char[newSize];
      if (buf) {
        std::memcpy(newBuf, buf, dataSize);
        delete[] buf;
      }
      buf = newBuf;
      allocSize = newSize;
    }
    buf[curPos++] = n & 0xFF;
    if (curPos > dataSize)
      dataSize = curPos;
  }

  void File::Buffer::writeBoolean(bool n)
  {
    writeByte(n ? 1 : 0);
  }

  void File::Buffer::writeInt16(int16_t n)
  {
    writeByte(uint8_t(uint16_t(n) >> 8));
    writeByte(uint8_t(uint16_t(n)));
  }

  void File::Buffer::writeUInt16(uint16_t n)
  {
    writeByte(uint8_t(n >> 8));
    writeByte(uint8_t(n));
  }

  void File::Buffer::writeInt32(int32_t n)
  {
    writeByte(uint8_t(uint32_t(n) >> 24));
    writeByte(uint8_t(uint32_t(n) >> 16));
    writeByte(uint8_t(uint32_t(n) >> 8));
    writeByte(uint8_t(uint32_t(n)));
  }

  void File::Buffer::writeUInt32(uint32_t n)
  {
    writeByte(uint8_t(n >> 24));
    writeByte(uint8_t(n >> 16));
    writeByte(uint8_t(n >> 8));
    writeByte(uint8_t(n));
  }

  void File::Buffer::writeInt64(int64_t n)
  {
    writeByte(uint8_t(uint64_t(n) >> 56));
    writeByte(uint8_t(uint64_t(n) >> 48));
    writeByte(uint8_t(uint64_t(n) >> 40));
    writeByte(uint8_t(uint64_t(n) >> 32));
    writeByte(uint8_t(uint64_t(n) >> 24));
    writeByte(uint8_t(uint64_t(n) >> 16));
    writeByte(uint8_t(uint64_t(n) >> 8));
    writeByte(uint8_t(uint64_t(n)));
  }

  void File::Buffer::writeUInt64(uint64_t n)
  {
    writeByte(uint8_t(n >> 56));
    writeByte(uint8_t(n >> 48));
    writeByte(uint8_t(n >> 40));
    writeByte(uint8_t(n >> 32));
    writeByte(uint8_t(n >> 24));
    writeByte(uint8_t(n >> 16));
    writeByte(uint8_t(n >> 8));
    writeByte(uint8_t(n));
  }

  void File::Buffer::writeUIntVLen(uint64_t n)
  {
    uint64_t  mask = uint64_t(0x7F) << 49;
    uint8_t   rshift = 49;
    while (rshift != 0 && !(n & mask)) {
      mask >>= 7;
      rshift -= 7;
    }
    while (rshift != 0) {
      writeByte(uint8_t((n & mask) >> rshift) | 0x80);
      mask >>= 7;
      rshift -= 7;
    }
    writeByte(uint8_t(n) & 0x7F);
  }

  void File::Buffer::writeFloat(double n)
  {
    int32_t   i = 0;
    uint32_t  f = 0;
    if (n > -2147483648.0 && n < 2147483648.0) {
      double  tmp_i, tmp_f;
      tmp_f = std::modf(n, &tmp_i) * 4294967296.0;
      i = int32_t(tmp_i);
      if (n >= 0.0) {
        tmp_f += 0.5;
        if (tmp_f >= 4294967296.0) {
          f = 0;
          if (i < 2147483647)
            i++;
          else
            f--;
        }
        else
          f = uint32_t(tmp_f);
      }
      else {
        i--;
        tmp_f += 4294967296.5;
        if (tmp_f >= 4294967296.0) {
          f = 0;
          i++;
        }
        else
          f = uint32_t(tmp_f);
      }
    }
    else if (n <= -2147483648.0) {
      i = (-2147483647 - 1);
    }
    else if (n >= 2147483648.0) {
      i = 2147483647;
      f--;
    }
    writeInt32(i);
    writeUInt32(f);
  }

  void File::Buffer::writeString(const std::string& n)
  {
    writeData(reinterpret_cast<const unsigned char *>(n.c_str()),
              n.length() + 1);
  }

  void File::Buffer::writeData(const unsigned char *buf_, size_t nBytes)
  {
    if ((curPos + nBytes) > allocSize) {
      size_t  newSize = allocSize;
      do {
        newSize = ((newSize + (newSize >> 3)) | 255) + 1;
      } while (newSize < (curPos + nBytes));
      unsigned char *newBuf = new unsigned char[newSize];
      if (buf) {
        std::memcpy(newBuf, buf, dataSize);
        delete[] buf;
      }
      buf = newBuf;
      allocSize = newSize;
    }
    if (nBytes > 0) {
      std::memcpy(buf + curPos, buf_, nBytes);
      curPos += nBytes;
    }
    if (curPos > dataSize)
      dataSize = curPos;
  }

  void File::Buffer::setPosition(size_t pos)
  {
    if (pos > dataSize) {
      if (pos > allocSize) {
        size_t  newSize = allocSize;
        do {
          newSize = ((newSize + (newSize >> 3)) | 255) + 1;
        } while (newSize < pos);
        unsigned char *newBuf = new unsigned char[newSize];
        if (buf) {
          for (size_t i = 0; i < dataSize; i++)
            newBuf[i] = buf[i];
          delete[] buf;
        }
        buf = newBuf;
        allocSize = newSize;
      }
      for (size_t i = dataSize; i < pos; i++)
        buf[i] = 0;
      dataSize = pos;
    }
    curPos = pos;
  }

  void File::Buffer::resetForReuse()
  {
    // All logical data is invalidated, but the allocation remains available
    // to avoid reallocating multi-megabyte snapshots every video frame.
    curPos = 0;
    dataSize = 0;
  }

  void File::Buffer::reserve(size_t requiredCapacity)
  {
    if (requiredCapacity <= allocSize)
      return;
    // A single allocation replaces the old buffer. Preserve existing data,
    // not unused capacity; no clearing needed for bytes the caller overwrites.
    unsigned char *newBuf = new unsigned char[requiredCapacity];
    if (buf && dataSize > 0)
      std::memcpy(newBuf, buf, dataSize);
    delete[] buf;
    buf = newBuf;
    allocSize = requiredCapacity;
  }

  void File::Buffer::clear()
  {
    if (buf)
      delete[] buf;
    buf = (unsigned char *) 0;
    curPos = 0;
    dataSize = 0;
    allocSize = 0;
  }

  // --------------------------------------------------------------------------

  void File::loadZXSnapshotFile(std::FILE *f, const char *fileName)
  {
    size_t  nameLen = std::strlen(fileName);
    size_t  fileSize = 0;
    int     fileType = -1;      // 0: ZX .SNA, 1: ZX .Z80, 2: CPC .SNA
    if (std::fseek(f, 0L, SEEK_END) >= 0) {
      long    tmp = std::ftell(f);
      if (tmp >= 0L) {
        if (std::fseek(f, 0L, SEEK_SET) >= 0)
          fileSize = size_t(tmp);
      }
    }
    if (fileSize >= 0x00000100) {
      // file may be CPC snapshot, check header
      fileType = 2;
      for (int i = 0; i < 8; i++) {
        int     c = std::fgetc(f);
        if (c == EOF) {
          fileSize = 0;
          fileType = -1;
          break;
        }
        if ((unsigned char) (c & 0xFF) != cpcSNAFile_Magic[i]) {
          fileType = -1;
          break;
        }
      }
      if (fileSize > 0) {
        if (std::fseek(f, (fileType < 0 ? 0L : 16L), SEEK_SET) < 0) {
          fileSize = 0;
          fileType = -1;
        }
      }
      if (fileType >= 0)
        fileSize = fileSize - 16;
    }
    if (fileSize < 1)
      throw Exception("empty file or error seeking file");
    // Classic CPC RAM is at most 576 KiB; leave generous room for
    // optional peripheral chunks without allocating unbounded input.
    if (fileType == 2 && fileSize > 16U * 1024U * 1024U)
      throw Exception("CPC snapshot file is too large");
    if (fileType < 0 && nameLen >= 5) {
      if (fileName[nameLen - 4] == '.' &&
          (fileName[nameLen - 3] | char(0x20)) == 's' &&
          (fileName[nameLen - 2] | char(0x20)) == 'n' &&
          (fileName[nameLen - 1] | char(0x20)) == 'a') {
        fileType = 0;
      }
      else if (fileName[nameLen - 4] == '.' &&
               (fileName[nameLen - 3] | char(0x20)) == 'z' &&
               fileName[nameLen - 2] == '8' && fileName[nameLen - 1] == '0') {
        fileType = 1;
      }
    }
    if (!((fileType == 0 && (fileSize == 49179 || fileSize == 131103 ||
                             fileSize == 147487)) ||
          (fileType == 1 && fileSize >= 1054 && fileSize < 262256) ||
          fileType == 2)) {
      throw Exception("invalid file header");
    }
    buf.setPosition(fileSize + 24);
    buf.setPosition(0);
    buf.writeUInt32(uint32_t(fileType == 0 ?
                             EP128EMU_CHUNKTYPE_ZX_SNA_FILE
                             : (fileType == 1 ?
                                EP128EMU_CHUNKTYPE_ZX_Z80_FILE
                                : EP128EMU_CHUNKTYPE_CPC_SNA_FILE)));
    buf.writeUInt32(uint32_t(fileSize));
    for (size_t i = 0; i < fileSize; i++) {
      int     c = std::fgetc(f);
      if (c == EOF)
        throw Exception("error reading ZX snapshot file");
      buf.writeByte((unsigned char) (c & 0xFF));
    }
    buf.writeUInt32(hash_32(buf.getData(), fileSize + 8));
    buf.writeUInt32(uint32_t(EP128EMU_CHUNKTYPE_END_OF_FILE));
    buf.writeUInt32(0U);
    buf.writeUInt32(hash_32(buf.getData() + (fileSize + 12), 8));
    buf.setPosition(0);
  }

  void File::loadCompressedFile(std::FILE *f)
  {
    long    fileSize = 0L;
    if (std::fseek(f, 0L, SEEK_END) < 0 || (fileSize = std::ftell(f)) < 0L ||
        std::fseek(f, 0L, SEEK_SET) < 0) {
      throw Exception("error seeking file");
    }
    if (fileSize < 20L || fileSize >= 0x00500000L)
      throw Exception("invalid file header");
    std::vector< unsigned char >  tmpBuf;
    {
      std::vector< unsigned char >  inBuf(fileSize);
      if (std::fread(&(inBuf.front()), sizeof(unsigned char), size_t(fileSize),
                     f) != size_t(fileSize)) {
        throw Exception("error reading file");
      }
      tmpBuf.reserve(fileSize);
      try {
        Ep128Emu::decompressData(tmpBuf, &(inBuf.front()), inBuf.size());
      }
      catch (...) {
        throw Exception("invalid file header or error in compressed file");
      }
    }
    for (size_t i = 0; i < 16; i++) {
      if (i >= tmpBuf.size() || tmpBuf[i] != ep128EmuFile_Magic[i])
        throw Exception("invalid file header");
    }
    buf.clear();
    buf.setPosition(tmpBuf.size() - 16);
    buf.setPosition(0);
    if (buf.getDataSize() > 0) {
      std::memcpy(const_cast< unsigned char * >(buf.getData()),
                  &(tmpBuf.front()) + 16, buf.getDataSize());
    }
  }

  File::File()
  {
  }

  File::File(const unsigned char *buf_, size_t nBytes)
    : buf(buf_, nBytes)
  {
  }

  File::File(const char *fileName, bool useHomeDirectory)
  {
    bool    err = false;

    if (fileName != (char*) 0 && fileName[0] != '\0') {
      std::string fullName;
      if (useHomeDirectory)
        getFullPathFileName(fileName, fullName);
      else
        fullName = fileName;
      std::FILE *f = fileOpen(fullName.c_str(), "rb");
      if (f) {
        try {
          int     c;
          for (int i = 0; i < 16; i++) {
            c = std::fgetc(f);
            if (c == EOF ||
                (unsigned char) (c & 0xFF) != ep128EmuFile_Magic[i]) {
              try {
                loadZXSnapshotFile(f, fileName);
              }
              catch (Exception& e) {
                // check for compressed file format
                if (std::strcmp(e.what(), "invalid file header") != 0)
                  throw;
                loadCompressedFile(f);
              }
              std::fclose(f);
              return;
            }
          }
          while ((c = std::fgetc(f)) != EOF)
            buf.writeByte((unsigned char) (c & 0xFF));
        }
        catch (...) {
          buf.clear();
          std::fclose(f);
          throw;
        }
        buf.setPosition(0);
        if (std::ferror(f))
          err = true;
        if (std::fclose(f) != 0)
          err = true;
      }
      else
        err = true;
    }
    else
      err = true;
    if (err) {
      buf.clear();
      throw Exception("error opening or reading file");
    }
  }

  File::~File()
  {
    std::map< int, ChunkTypeHandler * >::iterator   i;

    for (i = chunkTypeDB.begin(); i != chunkTypeDB.end(); i++)
      delete (*i).second;
    chunkTypeDB.clear();
  }

  void File::resetForReuse()
  {
    buf.resetForReuse();
  }

  void File::addChunk(ChunkType type, const Buffer& buf_)
  {
    if (type == EP128EMU_CHUNKTYPE_END_OF_FILE)
      throw Exception("internal error: invalid chunk type");
    size_t  startPos = buf.getPosition();
    // writeUInt32/writeData below fill the whole new chunk. Reserving
    // capacity directly avoids zeroing the payload and then overwriting it.
    buf.reserve(startPos + buf_.getDataSize() + 12);
    buf.writeUInt32(uint32_t(type));
    buf.writeUInt32(uint32_t(buf_.getDataSize()));
    buf.writeData(buf_.getData(), buf_.getDataSize());
    buf.writeUInt32(hash_32(buf.getData() + startPos, buf_.getDataSize() + 8));
  }

  void File::addMachineTypeMetadata(int machineType)
  {
    if (machineType < 0 || machineType > 3)
      throw Exception("invalid machine type metadata");
    Buffer tmp;
    tmp.writeUInt32(0x01000000U);
    tmp.writeByte((unsigned char) machineType);
    addChunk(EP128EMU_CHUNKTYPE_MACHINE_TYPE, tmp);
  }

  const char *File::getMachineTypeName(int machineType)
  {
    static const char *names[4] = {
      "Enterprise 128", "ZX Spectrum", "Amstrad CPC", "Videoton TVC"
    };
    if (machineType >= 0 && machineType < 4)
      return names[machineType];
    if (machineType == 4)
      return "Commodore Plus/4";
    return "unknown machine";
  }

  int File::getMachineType() const
  {
    if (buf.getDataSize() < 12)
      return -1;
    Buffer in(buf.getData(), buf.getDataSize());
    in.setPosition(0);
    int machineType = -1;
    while (in.getPosition() < (in.getDataSize() - 12)) {
      size_t startPos = in.getPosition();
      uint32_t type = in.readUInt32();
      size_t len = size_t(in.readUInt32());
      if (len > (in.getDataSize() - (startPos + 12)))
        throw Exception("unexpected end of file");

      int t = -1;
      if (type == uint32_t(EP128EMU_CHUNKTYPE_MACHINE_TYPE)) {
        if (len != 5)
          throw Exception("invalid machine type metadata");
        Buffer meta(in.getData() + in.getPosition(), len);
        meta.setPosition(0);
        if (meta.readUInt32() != 0x01000000U)
          throw Exception("unsupported machine type metadata version");
        t = int(meta.readByte());
        if (t < 0 || t > 3)
          throw Exception("invalid machine type metadata");
      }
      else {
        switch (type) {
        case EP128EMU_CHUNKTYPE_MEMORY_STATE:
        case EP128EMU_CHUNKTYPE_DAVE_STATE:
        case EP128EMU_CHUNKTYPE_NICK_STATE:
        case EP128EMU_CHUNKTYPE_VM_CONFIG:
        case EP128EMU_CHUNKTYPE_VM_STATE:
        case EP128EMU_CHUNKTYPE_DEMO_STREAM:
          t = 0;
          break;
        case EP128EMU_CHUNKTYPE_ZXMEM_STATE:
        case EP128EMU_CHUNKTYPE_ZXIO_STATE:
        case EP128EMU_CHUNKTYPE_ZXULA_STATE:
        case EP128EMU_CHUNKTYPE_ZXVM_CONFIG:
        case EP128EMU_CHUNKTYPE_ZXVM_STATE:
        case EP128EMU_CHUNKTYPE_ZX_DEMO:
        case EP128EMU_CHUNKTYPE_ZX_SNA_FILE:
        case EP128EMU_CHUNKTYPE_ZX_Z80_FILE:
          t = 1;
          break;
        case EP128EMU_CHUNKTYPE_CPCMEM_STATE:
        case EP128EMU_CHUNKTYPE_CPCIO_STATE:
        case EP128EMU_CHUNKTYPE_CPCVID_STATE:
        case EP128EMU_CHUNKTYPE_CPCVM_CONFIG:
        case EP128EMU_CHUNKTYPE_CPCVM_STATE:
        case EP128EMU_CHUNKTYPE_CPC_DEMO:
        case EP128EMU_CHUNKTYPE_CPC_SNA_FILE:
          t = 2;
          break;
        case EP128EMU_CHUNKTYPE_TVCMEM_STATE:
        case EP128EMU_CHUNKTYPE_TVCVID_STATE:
        case EP128EMU_CHUNKTYPE_TVCVM_CONFIG:
        case EP128EMU_CHUNKTYPE_TVCVM_STATE:
        case EP128EMU_CHUNKTYPE_TVC_DEMO:
        case EP128EMU_CHUNKTYPE_TVC_2DFX_STATE:
          t = 3;
          break;
        case EP128EMU_CHUNKTYPE_M7501_STATE:
        case EP128EMU_CHUNKTYPE_TED_STATE:
        case EP128EMU_CHUNKTYPE_P4VM_CONFIG:
        case EP128EMU_CHUNKTYPE_P4VM_STATE:
        case EP128EMU_CHUNKTYPE_PLUS4_DEMO:
        case EP128EMU_CHUNKTYPE_PLUS4_PRG:
          t = 4;
          break;
        default:
          break;
        }
      }

      if (t >= 0) {
        if (machineType >= 0 && machineType != t)
          throw Exception("mixed machine types in ep128emu file");
        machineType = t;
      }
      in.setPosition(startPos + len + 12);
    }
    return machineType;
  }

  bool File::getChunkData(ChunkType chunkType, Buffer& output) const
  {
    if (buf.getDataSize() < 12)
      throw Exception("file is too short (no data)");
    Buffer in(buf.getData(), buf.getDataSize());
    in.setPosition(0);
    bool found = false;
    while (in.getPosition() < in.getDataSize() - 12) {
      const size_t start = in.getPosition();
      const ChunkType type = ChunkType(in.readUInt32());
      const size_t len = size_t(in.readUInt32());
      if (type == EP128EMU_CHUNKTYPE_END_OF_FILE ||
          len > in.getDataSize() - start - 12)
        throw Exception("invalid chunk length or premature end of file");
      in.setPosition(start + len + 8);
      if (in.readUInt32() != hash_32(in.getData() + start, len + 8))
        throw Exception("CRC error in file data");
      if (type == chunkType) {
        if (found)
          throw Exception("duplicate device state chunk");
        output.resetForReuse();
        output.writeData(in.getData() + start + 8, len);
        output.setPosition(0);
        found = true;
      }
    }
    if (in.getPosition() != in.getDataSize() - 12 ||
        ChunkType(in.readUInt32()) != EP128EMU_CHUNKTYPE_END_OF_FILE ||
        in.readUInt32() != 0 ||
        in.readUInt32() != hash_32(in.getData() + in.getDataSize() - 12, 8))
      throw Exception("invalid end of file chunk");
    return found;
  }

  bool File::hasChunkType(ChunkType chunkType) const
  {
    if (buf.getDataSize() < 12)
      return false;
    Buffer in(buf.getData(), buf.getDataSize());
    in.setPosition(0);
    while (in.getPosition() < (in.getDataSize() - 12)) {
      size_t startPos = in.getPosition();
      ChunkType type = ChunkType(in.readUInt32());
      size_t len = size_t(in.readUInt32());
      if (len > (in.getDataSize() - (startPos + 12)))
        throw Exception("unexpected end of file");
      if (type == chunkType)
        return true;
      in.setPosition(startPos + len + 12);
    }
    return false;
  }

  void File::processAllChunks()
  {
    if (buf.getDataSize() < 12)
      throw Exception("file is too short (no data)");
    buf.setPosition(0);
    while (buf.getPosition() < (buf.getDataSize() - 12)) {
      size_t  startPos = buf.getPosition();
      int     type = int(buf.readInt32());
      size_t  len = buf.readUInt32();
      if (len > (buf.getDataSize() - (startPos + 12)))
        throw Exception("unexpected end of file");
      buf.setPosition(startPos + len + 8);
      if (buf.readUInt32() != hash_32(buf.getData() + startPos, len + 8))
        throw Exception("CRC error in file data");
      if (ChunkType(type) == EP128EMU_CHUNKTYPE_END_OF_FILE)
        throw Exception("unexpected 'end of file' chunk");
      if (chunkTypeDB.find(type) != chunkTypeDB.end()) {
        Buffer  tmpBuf(buf.getData() + (startPos + 8), len);
        tmpBuf.setPosition(0);
        chunkTypeDB[type]->processChunk(tmpBuf);
      }
    }
    if (buf.getPosition() != (buf.getDataSize() - 12))
      throw Exception("file is truncated (missing 'end of file' chunk)");
    if (ChunkType(buf.readUInt32()) != EP128EMU_CHUNKTYPE_END_OF_FILE)
      throw Exception("file is truncated (missing 'end of file' chunk)");
    if (buf.readUInt32() != 0)
      throw Exception("invalid length for 'end of file' chunk (must be zero)");
    if (buf.readUInt32()
        != hash_32(buf.getData() + (buf.getDataSize() - 12), 8))
      throw Exception("CRC error in file data");
  }

  void File::writeFile(const char *fileName, bool useHomeDirectory,
                       bool enableCompression)
  {
    writeFileOrMem(fileName,useHomeDirectory,enableCompression,false,nullptr,0);
  }

  void File::writeMem(void * data, size_t maxMemSize)
  {
    writeFileOrMem("",false,false,true,data, maxMemSize);
  }

  void File::writeFileOrMem(const char *fileName, bool useHomeDirectory,
                   bool enableCompression, bool useMem, void * data, size_t maxMemSize)
  {
    size_t  startPos = buf.getPosition();
    bool    err = true;

    if (enableCompression) {
      buf.setPosition(startPos + 28);
      if (startPos > 0) {
        std::memmove(const_cast< unsigned char * >(buf.getData() + 16),
                     buf.getData(), startPos);
      }
      std::memcpy(const_cast< unsigned char * >(buf.getData()),
                  &(ep128EmuFile_Magic[0]), 16);
      startPos = startPos + 16;
    }
    else {
      buf.setPosition(startPos + 12);
    }
    buf.setPosition(startPos);
    buf.writeUInt32(uint32_t(EP128EMU_CHUNKTYPE_END_OF_FILE));
    buf.writeUInt32(0U);
    buf.writeUInt32(hash_32(buf.getData() + startPos, 8));
    if (enableCompression) {
      try {
        std::vector< unsigned char >  tmpBuf;
        compressData(tmpBuf, buf.getData(), startPos + 12);
        buf.clear();
        buf.setPosition(tmpBuf.size());
        std::memcpy(const_cast< unsigned char * >(buf.getData()),
                    &(tmpBuf.front()), tmpBuf.size());
      }
      catch (...) {
        buf.clear();
        throw Exception("error compressing file");
      }
    }
    if (useMem) {
        std::memcpy(data,&(ep128EmuFile_Magic[0]),16);
        if (buf.getDataSize()+16 > maxMemSize) {
          err=true;
        } else {
          std::memcpy((unsigned char*) data+16,buf.getData(),buf.getDataSize());
          err=false;
        }
    }
    else 
    if (fileName != (char*) 0 && fileName[0] != '\0') {
      std::string fullName;
      if (useHomeDirectory)
        getFullPathFileName(fileName, fullName);
      else
        fullName = fileName;
      std::FILE *f = fileOpen(fullName.c_str(), "wb");
      if (f) {
        err = !(enableCompression ||
                std::fwrite(&(ep128EmuFile_Magic[0]), 1, 16, f) == 16);
        if (!err) {
          if (std::fwrite(buf.getData(),
                          sizeof(unsigned char), buf.getDataSize(), f)
              != buf.getDataSize()) {
            err = true;
          }
        }
        if (std::fclose(f) != 0)
          err = true;
        if (err)
          fileRemove(fullName.c_str());
      }
    }
    buf.clear();
    if (err)
      throw Exception("error opening or writing file");
  }

  // --------------------------------------------------------------------------

  File::ChunkTypeHandler::~ChunkTypeHandler()
  {
  }

  void File::registerChunkType(ChunkTypeHandler *p)
  {
    if (!p)
      throw Exception("internal error: NULL chunk type handler");

    int     type = int(p->getChunkType());

    if (chunkTypeDB.find(type) != chunkTypeDB.end()) {
      delete chunkTypeDB[type];
      chunkTypeDB.erase(type);
    }
    chunkTypeDB[type] = p;
  }

}       // namespace Ep128Emu

