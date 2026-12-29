#ifndef EP128EMU_REWIND_HISTORY_BUDGET_HPP
#define EP128EMU_REWIND_HISTORY_BUDGET_HPP

#include <cstddef>

namespace Ep128Emu {
  namespace RewindHistoryBudget {
    inline bool wideHost() { return sizeof(std::size_t) > 4; }
    inline int defaultMiB(bool wide) { return wide ? 64 : 16; }
    inline bool supported(int mib, bool wide)
    {
      return mib == 16 || mib == 32 || mib == 64 ||
             (wide && (mib == 128 || mib == 256));
    }
    inline int normalizeMiB(int mib, bool wide)
    {
      if (supported(mib, wide)) return mib;
      if (!wide && (mib == 128 || mib == 256)) return 64;
      return defaultMiB(wide);
    }
    inline std::size_t bytes(int mib, bool wide)
    {
      return std::size_t(normalizeMiB(mib, wide)) * 1024U * 1024U;
    }
  }
}
#endif
