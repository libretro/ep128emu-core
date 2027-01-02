#ifndef EP128EMU_SD_ROM_ROW_HPP
#define EP128EMU_SD_ROM_ROW_HPP

#include <FL/Fl_Input.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Value_Input.H>

namespace Ep128Emu {
// This is only a view of the configured ROM; never write the placeholder
// into EmulatorConfiguration. SD ownership comes from the machine/config.
inline void updateSDROM07Row(Fl_Input& file, Fl_Button& browse,
                            Fl_Value_Input& offset, bool sdOwnsSegment,
                            bool flashConfigured, const char* storedFile,
                            int storedOffset)
{
  if (sdOwnsSegment) {
    file.deactivate(); browse.deactivate(); offset.deactivate();
    file.value(flashConfigured ? "SD banked ROM" : "SD adapter: no ROM");
    const char* tip = "Segment 07 is owned by the SD adapter. Set the banked flash ROM in the SD card 64K flash ROM image field below. The normal ROM filename and offset are retained for SD-disabled operation.";
    file.tooltip(tip); browse.tooltip(tip); offset.tooltip(tip);
  } else {
    file.value(storedFile);
    file.tooltip(0); browse.tooltip(0); offset.tooltip(0);
    file.activate(); browse.activate(); offset.activate();
  }
  offset.value(double(storedOffset));
}
}
#endif
