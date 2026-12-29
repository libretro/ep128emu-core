// Process-local RAM checkpoint identity; never part of a snapshot file.
#ifndef EP128EMU_REWIND_MEMORY_STATE_HPP
#define EP128EMU_REWIND_MEMORY_STATE_HPP
#include "ep128emu.hpp"
namespace Ep128Emu {
struct RewindMemoryState {
  const void *const owner;
  const uint64_t generation;
  RewindMemoryState(const void *o, uint64_t g) : owner(o), generation(g) {}
  virtual ~RewindMemoryState() {}
};
}
#endif
