#ifndef EP128EMU_POKE_INPUT_HPP
#define EP128EMU_POKE_INPUT_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Ep128EmuPoke {

struct Poke {
  uint16_t address;
  uint8_t value;
};

inline bool horizontalSpace(char c)
{
  return c == ' ' || c == '\t';
}

inline bool separator(char c)
{
  return c == '\n' || c == '\r' || c == ';' || c == ':';
}

inline void skipSpace(const std::string& s, size_t& pos)
{
  while (pos < s.size() && horizontalSpace(s[pos]))
    ++pos;
}

inline bool readNumber(const std::string& s, size_t& pos,
                       unsigned int limit, unsigned int& result)
{
  unsigned int base = 10;
  if (pos < s.size() && s[pos] == '$') {
    base = 16;
    ++pos;
  }
  else if (pos + 1 < s.size() && s[pos] == '0' &&
           (s[pos + 1] == 'x' || s[pos + 1] == 'X')) {
    base = 16;
    pos += 2;
  }
  const size_t start = pos;
  result = 0;
  while (pos < s.size()) {
    const char c = s[pos];
    unsigned int digit;
    if (c >= '0' && c <= '9')
      digit = unsigned(c - '0');
    else if (c >= 'a' && c <= 'f')
      digit = unsigned(c - 'a') + 10U;
    else if (c >= 'A' && c <= 'F')
      digit = unsigned(c - 'A') + 10U;
    else
      break;
    if (digit >= base || result > (limit - digit) / base)
      return false;
    result = result * base + digit;
    ++pos;
  }
  return pos != start;
}

// Decimal by default. Accept both "address value" and conventional
// "POKE address,value" syntax. Each entry must supply exactly one byte.
inline bool parse(const std::string& s, std::vector<Poke>& out,
                  std::string& error)
{
  out.clear();
  error.clear();
  if (s.size() > 16384U) {
    error = "Input is too long.";
    return false;
  }
  std::vector<Poke> entries;
  size_t pos = 0;
  while (true) {
    while (pos < s.size() && (horizontalSpace(s[pos]) || separator(s[pos])))
      ++pos;
    if (pos == s.size())
      break;
    const std::string prefix = "Entry " + std::to_string(entries.size() + 1U) +
                               ": ";
    if (entries.size() >= 1024U) {
      error = "At most 1024 POKEs can be entered at once.";
      return false;
    }
    if (pos + 4 < s.size() &&
        (s[pos] == 'P' || s[pos] == 'p') &&
        (s[pos + 1] == 'O' || s[pos + 1] == 'o') &&
        (s[pos + 2] == 'K' || s[pos + 2] == 'k') &&
        (s[pos + 3] == 'E' || s[pos + 3] == 'e') &&
        horizontalSpace(s[pos + 4])) {
      pos += 4;
      skipSpace(s, pos);
    }
    unsigned int addr = 0, val = 0;
    if (!readNumber(s, pos, 65535U, addr)) {
      error = prefix + "address must be 0 to 65535.";
      return false;
    }
    const size_t afterAddress = pos;
    skipSpace(s, pos);
    if (pos < s.size() && s[pos] == ',') {
      ++pos;
      skipSpace(s, pos);
    }
    else if (pos == afterAddress) {
      error = prefix + "separate address and value with a space or comma.";
      return false;
    }
    if (!readNumber(s, pos, 255U, val)) {
      error = prefix + "value must be 0 to 255.";
      return false;
    }
    skipSpace(s, pos);
    if (pos < s.size() && !separator(s[pos])) {
      error = prefix + "start each additional POKE on a new line or use ';'.";
      return false;
    }
    entries.push_back(Poke{uint16_t(addr), uint8_t(val)});
  }
  if (entries.empty()) {
    error = "Enter at least one address and value.";
    return false;
  }
  out.swap(entries);
  return true;
}

// The caller must own the stopped VM thread. Validate the entire batch before
// clearing rewind or writing a byte; neither ROM nor mapped device registers
// are suitable POKE targets. The history fence must be synchronous.
template <class VM, class HistoryFence>
inline bool applyLocked(VM& vm, const std::vector<Poke>& entries,
                        HistoryFence fence, std::string& error)
{
  error.clear();
  if (entries.empty()) {
    error = "No POKEs to apply.";
    return false;
  }
  if (vm.getIsPlayingDemo() || vm.getIsRecordingDemo() ||
      vm.getIsDemoRecordingPending()) {
    error = "Stop demo recording or playback before entering POKEs.";
    return false;
  }
  for (const Poke& p : entries) {
    if (!vm.isCPUAddressRAM(p.address)) {
      error = "Address " + std::to_string(p.address) +
              " is not currently mapped to ordinary RAM. No POKEs applied.";
      return false;
    }
  }
  fence();
  for (const Poke& p : entries)
    vm.writeMemory(p.address, p.value, true);
  return true;
}

} // namespace Ep128EmuPoke
#endif
