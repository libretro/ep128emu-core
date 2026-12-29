// SPDX-License-Identifier: GPL-2.0-or-later
#include "modern.hpp"
#include "video.hpp"
#include "fileio.hpp"
#include "system.hpp"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <sstream>
#include <stdexcept>
#ifdef WIN32
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif
namespace Ep128ImgConv
{
namespace
{
static int lines(const ImageData &image)
{
  return int(image[6]) | (int(image[7]) << 8);
}
static size_t paletteOffset(const ImageData &image, int field, int row)
{
  size_t offset = image.getPaletteDataOffset((field && (image[5] & 4)) ? 1 : 0);
  return offset + (image[4] ? size_t(row / image[4]) * image.paletteSize() : 0);
}
static bool equalPalette(const ImageData &image, int field, int a, int b)
{
  int n = image.paletteSize();
  size_t x = paletteOffset(image, field, a), y = paletteOffset(image, field, b);
  for (int i = 0; i < n; ++i) {
    if (image[x + i] != image[y + i]) {
      return false;
    }
  }
  return true;
}
static void pixels(std::vector<unsigned char> &output, const ImageData &image,
                   bool attributes)
{
  int height = lines(image), chars = image[8];
  bool attr = (image[image.getVideoModeTableOffset()] & 14) == 4;
  size_t stride = attributes ? size_t(chars) : size_t(chars) * (attr ? 1 : 2);
  int fields = (image[5] & 0x80) ? 2 : 1;
  for (int field = 0; field < fields; ++field) {
    size_t offset =
        attributes ? image.getAttributeDataOffset(field) : image.getVideoDataOffset(field);
    if (!offset && field) {
      offset = attributes ? image.getAttributeDataOffset(0) : image.getVideoDataOffset(0);
    }
    if (!offset) {
      continue;
    }
    if (offset + stride * height > image.size()) {
      throw Ep128Emu::Exception("Invalid image plane bounds");
    }
    for (size_t i = 0; i < stride * height; ++i) {
      output.push_back(image[offset + i]);
    }
  }
}
static bool exists(const std::string &path)
{
  FILE *f = Ep128Emu::fileOpen(path.c_str(), "rb");
  if (!f) {
    return false;
  }
  std::fclose(f);
  return true;
}
static FILE *exclusive(const std::string &path)
{
#ifdef WIN32
  wchar_t name[2048];
  Ep128Emu::convertUTF8(name, path.c_str(), 2048);
  int fd = _wopen(name, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
  FILE *f = fd < 0 ? 0 : _fdopen(fd, "wb");
  if (fd >= 0 && !f) {
    _close(fd);
  }
#else
  int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
  FILE *f = fd < 0 ? 0 : fdopen(fd, "wb");
  if (fd >= 0 && !f) {
    ::close(fd);
  }
#endif
  if (!f) {
    throw Ep128Emu::Exception("Cannot reserve Modern export temporary file");
  }
  return f;
}
static bool removeFile(const std::string &path)
{
#ifdef WIN32
  wchar_t name[2048];
  Ep128Emu::convertUTF8(name, path.c_str(), 2048);
  return _wremove(name) == 0;
#else
  return std::remove(path.c_str()) == 0;
#endif
}
static void publish(const std::string &from, const std::string &to, bool replace)
{
#ifdef WIN32
  wchar_t a[2048], b[2048];
  Ep128Emu::convertUTF8(a, from.c_str(), 2048);
  Ep128Emu::convertUTF8(b, to.c_str(), 2048);
  if (!MoveFileExW(a, b, replace ? MOVEFILE_REPLACE_EXISTING : 0)) {
    throw Ep128Emu::Exception(
        "Cannot publish Modern export; original files retained or restored");
  }
#else
  if (replace) {
    if (::rename(from.c_str(), to.c_str())) {
      throw Ep128Emu::Exception("Cannot publish Modern export");
    }
  } else {
    if (::link(from.c_str(), to.c_str())) {
      throw Ep128Emu::Exception("Cannot publish Modern export");
    }
    ::unlink(from.c_str());
  }
#endif
}
static void write(FILE *file, const std::vector<unsigned char> &data)
{
  bool ok = data.empty() || std::fwrite(data.data(), 1, data.size(), file) == data.size();
  int closed = std::fclose(file);
  if (!ok || closed) {
    throw Ep128Emu::Exception("Cannot finish Modern export temporary file");
  }
}
static void backupFile(FILE *out, const std::string &path)
{
  FILE *in = Ep128Emu::fileOpen(path.c_str(), "rb");
  bool ok = in != nullptr;
  if (in) {
    unsigned char buf[16384];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, in)) != 0) {
      if (std::fwrite(buf, 1, n, out) != n) { ok = false; break; }
    }
    ok = ok && !std::ferror(in);
    std::fclose(in);
  }
  if (std::fclose(out) || !ok)
    throw Ep128Emu::Exception("Cannot back up Modern export destination");
}
} // namespace
std::vector<int> modernProgramRuns(const ImageData &image)
{
  std::vector<int> runs;
  int total = lines(image), first = 0;
  for (int y = 1; y <= total; ++y) {
    bool split = y == total || y - first == 256;
    if (!split) {
      for (int field = 0; field < ((image[5] & 0x80) ? 2 : 1); ++field) {
        if (!equalPalette(image, field, first, y)) {
          split = true;
          break;
        }
      }
    }
    if (split) {
      runs.push_back(y - first);
      first = y;
    }
  }
  return runs;
}
std::vector<ModernBundleFile> makeModernBundle(const char *file, const ImageData &image,
    bool program, const std::vector<unsigned char> *layout)
{
  if (!file || !*file || !image.isModern()) {
    throw Ep128Emu::Exception("Raw image + LPT requires a completed Modern conversion");
  }
  checkModernLPTWidth(image[8]);
  std::string base(file);
  size_t slash = base.find_last_of("/\\"), dot = base.find_last_of('.');
  if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
    base.resize(dot);
  }
  if (base.empty() || base.back() == '/' || base.back() == '\\') {
    throw Ep128Emu::Exception("Missing export base name");
  }
  std::vector<ModernBundleFile> out;
  out.push_back({base + ".bin", {}});
  const int count = image.glyphCount, h = lines(image), w = image[8];
  const int nFields = (image[5] & 128) ? 2 : 1;
  const int unit = image.repeatLines ? 2 : 1;
  if (count) {
    out.back().data.reserve(image.screen.size());
    out.push_back({base + ".fnt", image.glyphs});
  } else if (image.repeatLines || (image[16] & 14) == 14) {
    int stride = w * ((image[16] & 14) == 14 ? 1 : 2);
    for (int f = 0; f < nFields; ++f)
      for (int y = 0; y < h; y += unit) {
        size_t pos = image.getVideoDataOffset(f) + y * stride;
        for (int i = 0; i < stride; ++i) out[0].data.push_back(image[pos+i]);
      }
  } else pixels(out.back().data, image, false);
  out.push_back({base + ".lpt", {}});
  auto &lpt = out.back().data;
  int height = lines(image), chars = image[8],
      mode = image[image.getVideoModeTableOffset()], pal = image.paletteSize();
  for (int field = 0; field < ((image[5] & 0x80) ? 2 : 1); ++field) {
    int index=0;
    for (int first = 0; first < height;) {
      int end = first + (count || image.blockAttr ?
          VideoMode::blockLines(image.cellHeight,nFields,field,index++) : unit);
      while (!count && !image.blockAttr && !image.repeatLines &&
             end < height && end - first < 256 && equalPalette(image, field, first, end) &&
             ((mode & 14)!=14 || nFields==1 || equalPalette(image,1-field,first,end))) {
        ++end;
      }
      size_t start = lpt.size();
      lpt.resize(start + 16, 0);
      lpt[start] = static_cast<unsigned char>(256 - (end - first));
      int vm = count ? ((mode & 14) == 4 ? 0 : mode & 96) |
                       (count==64 ? 10 : count==128 ? 8 : 6) : mode;
      lpt[start + 1] = static_cast<unsigned char>((vm & ~16) | (count || image.blockAttr || image.repeatLines ? 0 : 16));
      lpt[start + 2] = static_cast<unsigned char>(31 - chars / 2);
      lpt[start + 3] = static_cast<unsigned char>((31 + (chars + 1) / 2) | image.altMask);
      size_t offset = paletteOffset(image, field, first);
      for (int i = 0; i < pal; ++i) {
        lpt[start + 8 + i] = image[offset + i];
      }
      first = end;
    }
  }
  if (count) {
    // Pack the shared map in visual row order. Both fields must agree
    // on the horizontal span even when their palettes differ.
    const int cell=image.cellHeight,rows=h*nFields/cell;
    const int left=31-w/2, step=image.getPixelWidth()/w;
    auto &map=out[0].data;
    if (image.screen.size()!=size_t(rows*w) || (layout && layout->size()!=lpt.size()))
      throw Ep128Emu::Exception("Inconsistent character map or LPT");
    // RAW has no border colour register. Leave non-black margins explicit.
    const bool trim=program || !image[9];
    const bool split=!program && nFields==2 && cell==1;
    bool varied=false;
    for (int r=0;r<rows;r++) {
      int first=0,last=w;
      int block=cell==1 && nFields==2 ? (r&1)*h+r/2 : r;
      if (layout) {
        first=(*layout)[16*block+2]-left;
        last=((*layout)[16*block+3]&63)-left;
        if (first<0 || last>w || first>=last)
          throw Ep128Emu::Exception("Invalid character row margins");
      } else if (trim) {
        auto blank=[&](int x){
          for(int y=r*cell;y<(r+1)*cell;y++)
            for(int j=0;j<step;j++)
              if(image.getPixelColor(x*step+j,y)!=image[9])return false;
          return true;
        };
        while(first<last && blank(first))++first;
        if(first==last){first=w/2;last=first+1;}
        else while(last>first+1 && blank(last-1))--last;
      }
      if(split && r && (lpt[2]!=left+first || (lpt[3]&63)!=left+last))varied=true;
      auto start=image.screen.begin()+r*w;
      map.insert(map.end(),start+first,start+last);
      for(int f=0;f<(cell==1?1:nFields);f++){
        size_t pos=16*(block+f*rows);
        lpt[pos+2]=static_cast<unsigned char>(left+first);
        lpt[pos+3]=static_cast<unsigned char>((left+last)|image.altMask);
      }
    }
    // A one-line RAW map has no field marker. For variable spans store
    // rows in LPB order so either interpretation has valid row boundaries.
    // Fixed-width files retain their original visual row order.
    if(split && varied){
      map.clear();
      for(int block=0;block<rows;block++){
        int r=(block%h)*2+block/h;
        auto origin=image.screen.begin()+r*w;
        map.insert(map.end(),origin+(lpt[16*block+2]-left),
                   origin+((lpt[16*block+3]&63)-left));
      }
    }
  }
  if ((mode & 14) == 4 && !count) {
    out.push_back({base + ".atr", {}});
    if (image.blockAttr) {
      for (int y=0;y<h*nFields;y+=image.cellHeight) {
        size_t pos=image.getAttributeDataOffset(y%nFields)+(y/nFields)*w;
        for (int x=0;x<w;++x) out.back().data.push_back(image[pos+x]);
      }
    } else pixels(out.back().data, image, true);
  }
  if (((mode & 14) == 4 && !count) || ((mode >> 5) & 3) == 2) {
    size_t offset = image.getFixBiasTableOffset();
    if (!offset) {
      throw Ep128Emu::Exception("Missing shared FIXBIAS");
    }
    std::string value = std::to_string(unsigned(image[offset] & 31)) + "\n";
    out.push_back({base + ".fxb", std::vector<unsigned char>(value.begin(), value.end())});
  }
  return out;
}
std::vector<std::string> unusedModernFiles(const std::vector<ModernBundleFile> &files)
{
  std::vector<std::string> unused;
  const std::string base = files.at(0).path.substr(0, files[0].path.size() - 4);
  for (const char *ext : {".atr", ".fxb", ".fnt"}) {
    std::string path = base + ext;
    if (std::none_of(files.begin(), files.end(),
                     [&](const ModernBundleFile &f) { return f.path == path; }) && exists(path))
      unused.push_back(path);
  }
  return unused;
}
bool writeModernBundle(const char *file, const ImageData &image, bool overwrite)
{
  const auto files = makeModernBundle(file, image);
  return writeModernFiles(files, std::vector<bool>(files.size(), overwrite));
}
bool writeModernFiles(const std::vector<ModernBundleFile> &files,
                      const std::vector<bool> &approved)
{
  for (size_t i = 0; i < files.size(); ++i)
    if (!approved.at(i) && exists(files[i].path))
      throw Ep128Emu::Exception(
          "Modern export would replace files; use --overwrite or choose another name");
  static std::atomic<unsigned long> serial(0);
#ifdef WIN32
  unsigned long process = GetCurrentProcessId();
#else
  unsigned long process = static_cast<unsigned long>(getpid());
#endif
  std::string suffix =
      ".modern-" + std::to_string(process) + "-" + std::to_string(++serial);
  std::vector<std::string> temps(files.size()), backups(files.size());
  std::vector<bool> published(files.size(), false), existed(files.size(), false);
  try {
    // Reserve all staging/backup files before replacing any destination.
    for (size_t i = 0; i < files.size(); ++i) {
      std::string temporary = files[i].path + suffix + ".partial";
      FILE *staging = exclusive(temporary);
      temps[i] = temporary;
      write(staging, files[i].data);
      existed[i] = exists(files[i].path);
      if (existed[i]) {
        if (!approved[i]) {
          throw Ep128Emu::Exception("Modern export destination appeared during save");
        }

        std::string backup = files[i].path + suffix + ".backup";
        FILE *saved = exclusive(backup);
        backups[i] = backup;
        backupFile(saved, files[i].path);
      }
    }
    for (size_t i = 0; i < files.size(); ++i) {
      publish(temps[i], files[i].path, existed[i]);
      temps[i].clear();
      published[i] = true;
    }
  } catch (...) {
    const std::string *failed = nullptr;
    for (size_t i = files.size(); i--;) {
      if (published[i]) {
        if (existed[i]) {
          try {
            publish(backups[i], files[i].path, true);
            backups[i].clear();
          } catch (...) {
            failed = &files[i].path;
          }
        } else {
          if (!removeFile(files[i].path)) failed = &files[i].path;
        }
      }
    }
    for (const auto &p : temps) {
      if (!p.empty()) {
        removeFile(p);
      }
    }
    if (!failed) {
      for (const auto &p : backups) {
        if (!p.empty()) {
          removeFile(p);
        }
      }
    }
    if (failed) {
      std::string message = "Modern export rollback failed. Check backups for " + *failed;
      throw std::runtime_error(message);
    }
    throw;
  }
  for (const auto &p : backups) {
    if (!p.empty()) {
      removeFile(p);
    }
  }
  return true;
}
} // namespace Ep128ImgConv
