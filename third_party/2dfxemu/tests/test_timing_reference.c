/* SPDX-License-Identifier: MIT */
/* Official 2DFX 1.1.4 handbook, physical render-time reference pp. 137-138.
 * CBh 43.1 ms is measured on BOTH EP and TVC: exceeds 50 fps (20 ms)
 * AND 25 fps (40 ms). No claim of generalized MCU cycle emulation. */
#include "test_helpers.h"

static void cb_reference(unsigned profile) {
  twodfx_emu *d = device(profile);
  CHECK(twodfx_emu_read_f8(d) & 0x20u);
  /* The CB demo intentionally stresses PIE/ARC with an unchanged scene. */
  send_command(d, 0xcbu, NULL, 0);
  twodfx_emu_vsync(d);
  CHECK(!(twodfx_emu_read_f8(d) & 0x20u)); /* RED before reference fix. */
  send_command(d, 0x53, NULL, 0);
  CHECK(twodfx_emu_read_f8(d) & 0x20u);
  twodfx_emu_vsync(d);
  CHECK(!(twodfx_emu_read_f8(d) & 0x20u));
  /* A skipped 25fps VSYNC does not trigger a new render. */
  send_command(d, 0x53, NULL, 0);
  uint8_t fps25=1;
  send_command(d, 0x51, &fps25, 1);
  CHECK(twodfx_emu_fps(d)==25);
  for(unsigned i=0;i<4;i++)twodfx_emu_vsync(d);
  CHECK(!(twodfx_emu_read_f8(d)&0x20u));
  /* Switching to a light reference scene resets the diagnostic and
   * never invents an overrun. */
  send_command(d, 0xc2, NULL, 0);
  for (unsigned i=0;i<3;i++)twodfx_emu_vsync(d);
  CHECK(twodfx_emu_read_f8(d)&0x20u);
  /* Bounded resource job FIFO still has its own separate overrun trigger. */
  send_command(d,0x8f,NULL,0);
  CHECK(twodfx_emu_read_f8(d)&0x20u);
  twodfx_emu_destroy(d);
}
int main(void) {
  cb_reference(0);
  cb_reference(1);
  puts("PASS: EP/TVC CBh 43.1ms measured over-budget STATUS5 sticky/53 ACK, "
       "25/50 fps, C2 normal and SYS_RESET");
  return 0;
}
