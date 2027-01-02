#ifndef EP128EMU_ROM_EJECT_HPP
#define EP128EMU_ROM_EJECT_HPP

#include <cstddef>
#include <string>

namespace Ep128Emu {
inline bool isROMEjectSlot(unsigned segment, bool sdOwns07)
{
  return segment < 0x44 && (segment < 8 || (segment & 0x0F) < 4)
      && !(sdOwns07 && segment == 7);
}

// The ROM loader auto-fills at most one four-segment block. Match only
// its adjacent file slices, never unrelated copies of the same file.
template<class ROM, std::size_t N>
unsigned ejectROMGroup(ROM (&rom)[N], unsigned segment, bool sdOwns07,
                       bool externalMemoryConfig)
{
  if (externalMemoryConfig || segment >= N || !isROMEjectSlot(segment, sdOwns07)
      || rom[segment].file.empty()) return 0;
  const std::string file = rom[segment].file;
  const unsigned block = segment & ~3U;
  unsigned first=segment, last=segment;
  while (first>block && isROMEjectSlot(first-1, sdOwns07)
         && rom[first-1].file==file
         && (long long)rom[first-1].offset+16384LL==rom[first].offset) --first;
  while (last<block+3 && last+1<N && isROMEjectSlot(last+1, sdOwns07)
         && rom[last+1].file==file
         && (long long)rom[last].offset+16384LL==rom[last+1].offset) ++last;
  for (unsigned n=first; n<=last; ++n) {
    rom[n].file.clear(); rom[n].offset=0;
  }
  return last-first+1;
}
}
#endif
