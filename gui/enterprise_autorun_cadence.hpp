#ifndef EP128EMU_ENTERPRISE_AUTORUN_CADENCE_HPP
#define EP128EMU_ENTERPRISE_AUTORUN_CADENCE_HPP

#include <stdint.h>

namespace Ep128EmuArchiveAutoRun {
  // Four completed 50-Hz frames provide 80 ms per key state,
  // independent of host timer resolution and scheduling.
  // FrameSequenceNumber is monotonic across the emulation session.

  inline bool keyPhaseElapsed(uint64_t current, uint64_t start) {
    return (current - start) >= 4ULL;
  }
}
#endif
