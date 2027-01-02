// Rewind status text only: no changes to rewind/restore eligibility.
#ifndef EP128EMU_REWIND_STATUS_TEXT_HPP
#define EP128EMU_REWIND_STATUS_TEXT_HPP
#include <cstdio>
#include <cstddef>
namespace Ep128EmuRewindStatus {
  inline const char *reason(unsigned int code) {
    switch (code) {
      case 1: return "REWIND OFF: IDE/SD";
      case 2: return "REWIND OFF: FILE:";
      case 3: return "REWIND OFF: TAPE";
      case 4: return "REWIND OFF: ZX MODE";
      case 5: return "REWIND OFF: EP MEDIA/2DFX";
      case 6: return "REWIND OFF: SETTING";
      case 7: return "REWIND OFF: SPEED";
      case 8: return "REWIND OFF: SPECCYDOS";
      case 9: return "REWIND OFF: TR-DOS";
      case 10: return "REWIND OFF: CPC MEDIA";
      case 11: return "REWIND OFF: ZX TAPE";
      case 12: return "REWIND OFF: TVC MEDIA/2DFX";
      default: return (code ? "REWIND UNAVAILABLE" : (const char*) 0);
    }
  }
  inline void format(char *out, std::size_t cap, bool paused,
                     unsigned int blockedReason, std::size_t position,
                     std::size_t length, double fps, bool captionBrackets) {
    if (!cap) return;
    const char *blocked=reason(blockedReason);
    if (paused && blocked && length <= 1U) {
      std::snprintf(out,cap,(captionBrackets ? "[PAUSED: %s]" : "PAUSED: %s"),blocked);
    }
    else if (paused) {
      std::snprintf(out,cap,(captionBrackets ? "[PAUSED FRAME %zu/%zu]" : "PAUSED FRAME %zu/%zu"),position,length);
    }
    else if (fps < 0.0) {
      std::snprintf(out,cap,(captionBrackets ? "[FPS --.-]" : "FPS  --.-"));
    }
    else {
      std::snprintf(out,cap,(captionBrackets ? "[FPS %5.1f]" : "FPS %5.1f"),fps);
    }
  }
}
#endif
