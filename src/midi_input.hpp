// ep128emu -- packed PortMidi input events
// See the main emulator source for the GPL license terms.
#ifndef EP128EMU_MIDI_INPUT_HPP
#define EP128EMU_MIDI_INPUT_HPP

#include <stdint.h>
#include <stddef.h>

namespace Ep128Emu {

  // PortMidi's bundled parser packs four stream bytes into each SysEx
  // event (including interleaved realtime bytes). EOX ends the packet;
  // the remaining zero padding is not MIDI data. Short events contain
  // status and at most two data bytes. This state is host input only.
  class MIDIInputDecoder {
    bool sysEx;
    bool discardSysEx;
   public:
    MIDIInputDecoder() : sysEx(false), discardSysEx(false) {}
    void reset() { sysEx = false; discardSysEx = false; }
    // A packet did not fit in the guest FIFO. Do not feed orphaned
    // SysEx body bytes after the gap. A fresh status/EOX resynchronizes.
    void fifoOverflow() { if (sysEx) discardSysEx = true; }
    size_t decode(uint32_t event, uint8_t (&output)[4])
    {
      uint8_t st = uint8_t(event);
      if (st == 0xF0) {
        sysEx = true;
        discardSysEx = false;
      }
      else if (sysEx && st >= 0x80 && st < 0xF8 && st != 0xF7) {
        reset(); // non-realtime status after an interrupted SysEx
      }
      if (sysEx) {
        size_t n = 0;
        for (size_t i = 0; i < 4; i++) {
          uint8_t b = uint8_t(event >> (i * 8));
          if (b == 0xF7) {
            output[n++] = b;
            reset();
            break;
          }
          if (b >= 0x80 && b < 0xF8 && b != 0xF0) {
            // Invalid packed data: do not treat a short message's
            // status/data as a continuation of this SysEx.
            reset();
            break;
          }
          if (b == 0xF0) {
            discardSysEx = false;
            output[n++] = b;
          }
          else if (b >= 0xF8 || !discardSysEx) {
            output[n++] = b;
          }
        }
        return n;
      }
      if (st < 0x80)
        return 0; // continuation without an accepted SysEx start
      size_t n = 1;
      if (st < 0xF0)
        n = (((st & 0xE0) == 0xC0) ? 2 : 3);
      else if (st == 0xF1 || st == 0xF3)
        n = 2;
      else if (st == 0xF2)
        n = 3;
      for (size_t i = 0; i < n; i++)
        output[i] = uint8_t(event >> (i * 8));
      return n;
    }
  };
}

#endif
