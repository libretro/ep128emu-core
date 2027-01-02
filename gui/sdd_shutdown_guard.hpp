#ifndef EP128EMU_SDD_SHUTDOWN_GUARD_HPP
#define EP128EMU_SDD_SHUTDOWN_GUARD_HPP
#include "ep_fdd.hpp"

// Never stop on unsynced original SDD data.
// Read-only and unrelated floppy types require no new sync behavior.

inline bool ep128emuSDDCanGracefullyStop(Ep128Emu::FloppyDrive& disk)
{
  return !disk.isNativeSDDWritable() || disk.syncNativeSDD();
}

#endif
