/* SPDX-License-Identifier: MIT */
#include "ep128emu_twodfx_adapter.hpp"
int main(void) {
  Ep128emuTwoDfxAdapter enterprise(TWODFX_EMU_ENTERPRISE);
  if (!enterprise.valid()) return 1;
  enterprise.writePort(0xf8,0x50);
  enterprise.writePort(0xf9,1);
  enterprise.videoVSync();
  enterprise.videoHSync(42);
  TwoDfxAdapter tvc(TWODFX_EMU_TVC);
  if (!tvc.valid()) return 2;
  tvc.writePort(0xf8,0x50);
  tvc.writePort(0xf9,1);
  tvc.videoVSync();
  /* Guest OUT/IN through the connector: 8Ah writes, 8Ch reads sequentially. */
  const uint8_t block[] = {0xff,0xff,0x7f,3};
  tvc.writePort(0xf8,0x8a);
  for (int i=0;i<4;i++) tvc.writePort(0xf9,block[i]);
  for (int i=0;i<3;i++) tvc.writePort(0xf9,(uint8_t)(0x31+i));
  tvc.writePort(0xf8,0x8c);
  for (int i=0;i<4;i++) tvc.writePort(0xf9,block[i]);
  const TwoDfxAdapter& debugger = tvc;
  for (int i=0;i<3;i++) {
    if (debugger.peekPort(0xf8) != 0x31+i || debugger.wantsInterrupt()) return 3;
    if (tvc.readPort(0x12f8) != 0x31+i) return 4;
  }
  if (tvc.readPort(0xf8) != debugger.peekPort(0xf8)) return 5;
  return 0;
}
