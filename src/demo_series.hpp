// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef EP128EMU_DEMO_SERIES_HPP
#define EP128EMU_DEMO_SERIES_HPP
#include "fileio.hpp"
#include "system.hpp"
#include <vector>
#include <string>
#include <memory>
#include <cstdio>
#include <limits>
#include <fcntl.h>
#include <sys/stat.h>
#ifdef WIN32
# include <windows.h>
# include <io.h>
#else
# include <unistd.h>
#endif

namespace Ep128Emu {

struct DemoSeriesEntry {
  bool enabled;
  uint64_t frames, microseconds;
  std::string file;
};

class DemoSeriesIndex {
  static bool safeName(const std::string& name)
  {
    if (name.empty() || name == "." || name == ".." || name.size() > 1024)
      return false;
    for (unsigned char c : name) {
      if (c < 32 || c == 127 || c == '/' || c == '\\' || c == ':')
        return false;
    }
    return true;
  }
  static uint64_t number(const std::string& text)
  {
    if (text.empty()) throw Exception("Missing demo series number");
    uint64_t value = 0;
    for (char c : text) {
      if (c < '0' || c > '9' ||
          value > ((std::numeric_limits<uint64_t>::max)() - unsigned(c - '0')) / 10)
        throw Exception("Invalid demo series number");
      value = value * 10 + unsigned(c - '0');
    }
    return value;
  }
 public:
  static bool exists(const std::string& path)
  {
    std::FILE *f = fileOpen(path.c_str(), "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
  }
  static std::FILE *exclusive(const std::string& path)
  {
#ifdef WIN32
    wchar_t widePath[2048];
    convertUTF8(widePath, path.c_str(), 2048);
    int fd = _wopen(widePath, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY,
                    _S_IREAD | _S_IWRITE);
    std::FILE *f = fd < 0 ? 0 : _fdopen(fd, "wb");
    if (fd >= 0 && !f) _close(fd);
#else
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
    std::FILE *f = fd < 0 ? 0 : fdopen(fd, "wb");
    if (fd >= 0 && !f) ::close(fd);
#endif
    if (!f)
      throw Exception("Cannot create demo series file; choose an unused name");
    return f;
  }
  static void commit(const std::string& temporary, const std::string& path,
                     bool replace)
  {
#ifdef WIN32
    wchar_t from[2048], to[2048];
    convertUTF8(from, temporary.c_str(), 2048);
    convertUTF8(to, path.c_str(), 2048);
    if (!MoveFileExW(from, to, replace ? MOVEFILE_REPLACE_EXISTING : 0))
      throw Exception("Cannot publish demo series file; temporary file retained");
#else
    if (replace) {
      if (::rename(temporary.c_str(), path.c_str()) != 0)
        throw Exception("Cannot replace demo series file; temporary file retained");
    }
    else {
      if (::link(temporary.c_str(), path.c_str()) != 0)
        throw Exception("Cannot publish demo series file; temporary file retained");
      ::unlink(temporary.c_str());
    }
#endif
  }
  static void create(const std::string& path, bool replace = false)
  {
    // Replacement is published only after the new header is complete.
    const std::string output = replace ? path + ".partial" : path;
    std::FILE *f = exclusive(output);
    const bool ok = std::fputs("EP128EMU DEMO SERIES 1\n"
                              "# enabled\tframes\tduration_us\tfile\n", f) >= 0;
    const int closed = std::fclose(f);
    if (!ok || closed) throw Exception("Cannot write demo series index");
    if (replace) commit(output, path, true);
  }
  static std::string resolve(const std::string& list, const std::string& part)
  {
    if (!safeName(part)) throw Exception("Invalid demo series part name");
    std::string directory, base;
    splitPath(list, directory, base);
    if (!directory.empty() && directory.back() != '/' && directory.back() != '\\')
      directory += '/';
    return directory + part;
  }
  static std::string partName(const std::string& list, unsigned int number)
  {
    std::string directory, base;
    splitPath(list, directory, base);
    const size_t dot = base.rfind('.');
    if (dot != std::string::npos) base.resize(dot);
    char suffix[40];
    std::snprintf(suffix, sizeof suffix, ".part%04u.ep128d", number);
    base += suffix;
    if (!safeName(base)) throw Exception("Invalid demo series base name");
    return base;
  }
  static unsigned int appendStartNumber(const std::string& path)
  {
    const std::vector<DemoSeriesEntry> entries = read(path);
    if (entries.size() >= 16384) throw Exception("Demo series part limit reached");
    unsigned int last = 0;
    for (const DemoSeriesEntry& entry : entries) {
      std::string name = entry.file;
      std::string sample = partName(path, 1);
#ifdef WIN32
      // Windows file names are case insensitive; reserve missing disabled parts too.
      for (char& c : name) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
      for (char& c : sample) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
#endif
      const size_t digits = sample.size() - 11; // 0001.ep128d
      if (name.compare(0, digits, sample, 0, digits) != 0 ||
          name.size() < digits + 11 || name.size() > digits + 12 ||
          name.compare(name.size() - 7, 7, ".ep128d") != 0) continue;
      const std::string text = name.substr(digits, name.size() - digits - 7);
      unsigned int value = 0;
      for (char c : text) {
        if (c < '0' || c > '9') { value = 0; break; }
        value = value * 10 + unsigned(c - '0');
      }
      if (!value || value > 16384) continue;
      std::string canonical = partName(path, value);
#ifdef WIN32
      for (char& c : canonical) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
#endif
      if (canonical == name && value > last) last = value;
    }
    if (last >= 16384) throw Exception("Demo series part limit reached");
    return last;
  }
  static void stagePart(File& file, const std::string& temporary)
  {
    std::FILE *f = exclusive(temporary);
    if (std::fclose(f)) throw Exception("Cannot reserve temporary demo part");
    file.writeFile(temporary.c_str(), false, true);
  }
  static bool discard(const std::string& path)
  {
#ifdef WIN32
    wchar_t name[2048];
    convertUTF8(name, path.c_str(), 2048);
    return _wremove(name) == 0;
#else
    return ::unlink(path.c_str()) == 0;
#endif
  }
  static void append(const std::string& path, const DemoSeriesEntry& entry,
                     File *part = 0, bool replace = false, bool fresh = false)
  {
    if (!safeName(entry.file)) throw Exception("Invalid demo series part name");

    const std::string row = (entry.enabled ? "1\t" : "0\t") +
        std::to_string(entry.frames) + "\t" + std::to_string(entry.microseconds) +
        "\t" + entry.file + "\n";
    const std::string temporary = path + ".partial";
    const std::string target = resolve(path, entry.file);
    const std::string backup = target + ".previous";
    std::FILE *output = exclusive(temporary);
    try {
      if (fresh) {
        if (std::fputs("EP128EMU DEMO SERIES 1\n# enabled\tframes\tduration_us\tfile\n", output) < 0)
          throw Exception("Cannot write demo series header");
      }
      else if (read(path, output).size() >= 16384)
        throw Exception("Demo series part limit reached");
      if (std::fwrite(row.data(), 1, row.size(), output) != row.size())
        throw Exception("Cannot extend demo series index");
    }
    catch (...) {
      std::fclose(output);
      discard(temporary);
      throw;
    }
    if (std::fclose(output)) {
      discard(temporary);
      throw Exception("Cannot finish demo series index");
    }
    if (!part) { commit(temporary, path, true); return; }
    // Keep the previous bytes until both publications have succeeded.
    bool saved = false, installed = false;
    try {
      const std::string staged = target + ".partial";
      stagePart(*part, staged);
      if (replace && exists(target)) {
        commit(target, backup, false);
        saved = true;
      }
      commit(staged, target, false);
      installed = true;
      commit(temporary, path, true);
    }
    catch (...) {
      discard(temporary);
      // Keep completed recordings recoverable even if index publication fails.
      if (installed) commit(target, target + ".partial", false);
      if (saved) commit(backup, target, false);
      throw;
    }
    if (saved && !discard(backup))
      throw Exception("Series saved but the .previous backup could not be removed");
  }
  static std::vector<DemoSeriesEntry> read(const std::string& path, std::FILE *copy = 0)
  {
    std::unique_ptr<std::FILE, int(*)(std::FILE*)> f(
        fileOpen(path.c_str(), "rb"), &std::fclose);
    if (!f) throw Exception("Cannot open demo series index");
    char line[4096];
    if (!std::fgets(line, sizeof line, f.get()))
      throw Exception("Missing demo series header");
    const auto copyLine = [&]() {
      if (copy && std::fputs(line, copy) < 0) throw Exception("Cannot copy demo index");
    };
    copyLine();
    std::string header(line);
    if (header.compare(0, 3, "\xef\xbb\xbf") == 0) header.erase(0, 3);
    if (header != "EP128EMU DEMO SERIES 1\n" &&
        header != "EP128EMU DEMO SERIES 1\r\n")
      throw Exception("Unsupported demo series index");
    std::vector<DemoSeriesEntry> entries;
    while (std::fgets(line, sizeof line, f.get())) {
      copyLine();
      std::string row(line);
      if (row.empty() || row.back() != '\n')
        throw Exception("Truncated demo series index");
      row.pop_back();
      if (!row.empty() && row.back() == '\r') row.pop_back();
      if (row.empty() || row[0] == '#') continue;
      if (entries.size() >= 16384) throw Exception("Too many demo series parts");
      const size_t a = row.find('\t');
      const size_t b = row.find('\t', a == std::string::npos ? row.size() : a + 1);
      const size_t c = row.find('\t', b == std::string::npos ? row.size() : b + 1);
      if (a != 1 || (row[0] != '0' && row[0] != '1') ||
          b == std::string::npos || c == std::string::npos)
        throw Exception("Invalid demo series entry");
      DemoSeriesEntry entry;
      entry.enabled = row[0] == '1';
      entry.frames = number(row.substr(a + 1, b - a - 1));
      entry.microseconds = number(row.substr(b + 1, c - b - 1));
      entry.file = row.substr(c + 1);
      if (!safeName(entry.file)) throw Exception("Invalid demo series part name");
      entries.push_back(entry);
    }
    if (std::ferror(f.get())) throw Exception("Cannot read demo series index");
    return entries;
  }
  static void validateStream(File::Buffer& buffer)
  {
    buffer.setPosition(0);
    if (buffer.readUInt32() != 0x0002000B)
      throw Exception("Unsupported demo part input stream");
    uint64_t duration = 0;
    while (true) {
      const uint64_t delta = buffer.readUIntVLen();
      if (delta > (std::numeric_limits<uint64_t>::max)() - duration)
        throw Exception("Demo part duration overflow");
      duration += delta;
      const uint8_t event = buffer.readByte(), length = buffer.readByte();
      if (event == 0 && length == 0) {
        if (buffer.getPosition() != buffer.getDataSize())
          throw Exception("Trailing data after demo part EOF");
        return;
      }
      if ((event == 1 || event == 2) && length == 1) {
        if (buffer.readByte() >= 128) throw Exception("Invalid demo part key");
      }
      else if (event == 3 && length == 4) {
        for (unsigned int i = 0; i < 4; ++i) (void) buffer.readByte();
      }
      else throw Exception("Invalid demo part input event");
    }
  }
};
} // namespace Ep128Emu
#endif
