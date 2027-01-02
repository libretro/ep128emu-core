/* SPDX-License-Identifier: MIT */
/* Focused checks for the defects corrected in 1.2.1. */
#include "test_helpers.h"

static uint8_t slot, layer;
static void put(twodfx_emu *d, unsigned op, const uint8_t *p, unsigned n) {
  uint8_t a[12]; a[0] = slot++; if (n) memcpy(a + 1, p, n);
  send_command(d, op | layer, a, n + 1);
}
typedef struct { int x, y, rx, ry; unsigned stroke; uint8_t a, b; } curve;
static const uint8_t ops[4] = {0x6a, 0x6b, 0x6c, 0x6d};
/* One curve, its centre expressed as (centre - offset) + SET_XY_OFFSET. */
static uint32_t draw(twodfx_emu *d, unsigned fg, unsigned op, curve c, int dx, int dy,
                     const uint8_t *clip, uint8_t colours) {
  uint8_t off[2] = {(uint8_t)dx, (uint8_t)dy}; int x = c.x - dx, y = c.y - dy;
  uint8_t p[7] = {(uint8_t)((c.stroke - 1) << 6 | (x >> 8) << 4 | (y >> 8) << 3 | (c.rx >> 8) << 1 | c.ry >> 8),
                  (uint8_t)x, (uint8_t)y, (uint8_t)c.rx, (uint8_t)c.ry, c.a, c.b};
  CHECK(x >= 0 && x < 1024 && y >= 0 && y < 512);
  for (unsigned l = 0; l < 2; l++) { uint8_t zero = 0; send_command(d, l ? 0xff : 0x7f, &zero, 1); }
  layer = fg ? 0x80 : 0; slot = 0;
  put(d, 0x61, &colours, 1); put(d, 0x6e, off, 2);
  if (clip) put(d, 0x79, clip, 5);
  put(d, op, p, op >= 0x6c ? 7 : 5); put(d, 0x7f, NULL, 0);
  twodfx_emu_vsync(d); return frame_hash(d);
}
static void curves(twodfx_emu *d, unsigned profile) {
  const int left = profile ? 0 : 88, top = profile ? 41 : 16;
  const int right = left + (int)twodfx_emu_framebuffer_width(d) - 1;
  const int bottom = top + (int)twodfx_emu_framebuffer_height(d) - 1;
  const curve set[] = {
    {444, 2, 240, 120, 1, 20, 150},             /* reported case */
    {3, 170, 200, 60, 2, 200, 90}, {0, 0, 300, 200, 3, 64, 128}, {5, 6, 30, 20, 1, 0, 255},
    {left, top, 40, 30, 1, 100, 10}, {left + 20, top + 10, 20, 10, 2, 1, 200},
    {left + 19, top + 9, 20, 10, 2, 1, 200}, {right, bottom, 90, 70, 4, 230, 40},
    {right - 5, top, 1023, 511, 4, 10, 140}, {400, 150, 1023, 511, 1, 0, 64},
    {300, 160, 50, 30, 1, 30, 220}, {450, 130, 7, 3, 2, 128, 129}};
  const uint8_t clip[5] = {0x10 | 0, 0x2c, 60, 90, 80}; /* 300,60 90x80 */
  for (unsigned i = 0; i < sizeof set / sizeof *set; i++) for (unsigned o = 0; o < 4; o++)
    for (unsigned style = 0; style < 4; style++) { /* paper on/off, with/without clip */
      const uint8_t colours = style & 1 ? 0x97 : 0x90, *c = style & 2 ? clip : NULL;
      uint32_t zero = draw(d, 0, ops[o], set[i], 0, 0, c, colours);
      static const int shift[][2] = {{0, -8}, {-1, 0}, {-128, -128}, {-37, -90}};
      for (unsigned s = 0; s < 4; s++) CHECK(draw(d, 0, ops[o], set[i], shift[s][0], shift[s][1], c, colours) == zero);
      CHECK(draw(d, 1, ops[o], set[i], 0, 0, c, colours) == zero);
      CHECK(draw(d, 1, ops[o], set[i], -9, -5, c, colours) == zero);
    }
  /* Clipping must crop: compare with the same curve drawn fully visible. */
  static uint8_t full[100][744]; uint8_t cover[744], row[744];
  for (unsigned o = 0; o < 4; o++) {
    curve v = {left + 100, top + 100, 60, 45, 2, 210, 120}, h = v; h.y = top + 10; h.x = left + 30;
    (void)draw(d, 0, ops[o], v, 0, 0, NULL, 0x97);
    for (unsigned y = 0; y < 60; y++) twodfx_emu_overlay_line(d, 0, 90 + y, full[y], cover, 744);
    (void)draw(d, 0, ops[o], h, 0, 0, NULL, 0x97);
    for (unsigned y = 0; y < 60; y++) {
      twodfx_emu_overlay_line(d, 0, y, row, cover, 744); CHECK(!memcmp(row, full[y] + 70, 200));
    }
  }
  /* Fully visible curves: one digest per profile, recorded from 1.2.0. */
  uint32_t digest = 0;
  for (unsigned k = 0; k < 64; k++) {
    curve c = {260 + (int)k * 5, 130 + (int)(k * 7) % 60, 1 + (int)(k * 11) % 120, 1 + (int)(k * 5) % 60,
               1 + k % 4, (uint8_t)(k * 37), (uint8_t)(k * 91 + 5)};
    if (c.rx == 2 * (int)c.stroke) c.rx++; /* one-pixel core: corrected separately below */
    digest = digest * 31 + draw(d, 0, ops[(k / 4) % 4], c, 0, 0, NULL, k & 1 ? 0x97 : 0x90);
  }
  CHECK(digest == (profile ? 3173159433u : 1305067817u));
}
static void one_pixel_diameters(twodfx_emu *d) {
  static const struct { int rx, ry; unsigned stroke; } set[] = {
    {0, 0, 1}, {0, 20, 1}, {0, 20, 3}, {30, 0, 2}, {2, 20, 1}, {4, 20, 2}, {8, 30, 4}, {30, 1, 1}, {30, 4, 4}};
  for (unsigned i = 0; i < sizeof set / sizeof *set; i++) {
    curve c = {301, 150, set[i].rx, set[i].ry, set[i].stroke, 0, 0};
    uint32_t fill = draw(d, 0, 0x6b, c, 0, 0, NULL, 0x90); /* extent is 2r+1 on each axis */
    CHECK(pixel(d, 301 - c.rx, 150) == 9 && pixel(d, 301 + c.rx, 150) == 9);
    CHECK(pixel(d, 300 - c.rx, 150) == 0 && pixel(d, 302 + c.rx, 150) == 0);
    CHECK(pixel(d, 301, 150 - c.ry) == 9 && pixel(d, 301, 150 + c.ry) == 9);
    CHECK(pixel(d, 301, 149 - c.ry) == 0 && pixel(d, 301, 151 + c.ry) == 0);
    CHECK(draw(d, 0, 0x6a, c, 0, 0, NULL, 0x99) == fill); /* paper equal to ink */
    /* The ring is the same whether or not the interior is painted. */
    static uint8_t ring[70][140];
    (void)draw(d, 0, 0x6a, c, 0, 0, NULL, 0x90);
    for (unsigned y = 0; y < 70; y++) for (unsigned x = 0; x < 140; x++) ring[y][x] = pixel(d, 231 + x, 115 + y);
    (void)draw(d, 0, 0x6a, c, 0, 0, NULL, 0x97);
    for (unsigned y = 0; y < 70; y++) for (unsigned x = 0; x < 140; x++)
      CHECK((ring[y][x] == 9) == (pixel(d, 231 + x, 115 + y) == 9));
  }
}
static void overrun_marker(twodfx_emu *d) {
  const uint8_t on = 1, job[6] = {0};
  send_command(d, 0x8f, NULL, 0); send_command(d, 0x52, &on, 1);
  for (unsigned i = 0; i < 17; i++) send_command(d, 0x83, job, 6);
  twodfx_emu_hsync(d, 0); twodfx_emu_vsync(d); twodfx_emu_vsync(d);
  int w = (int)twodfx_emu_framebuffer_width(d), h = (int)twodfx_emu_framebuffer_height(d);
  int x0 = w, x1 = -1, y0 = h, y1 = -1; uint8_t row[744], cover[744];
  for (int y = 0; y < h; y++) {
    twodfx_emu_overlay_line(d, 0, (unsigned)y, row, cover, 744);
    for (int x = 0; x < w; x++) if (row[x]) {
      if (y < y0) y0 = y;
      if (y > y1) y1 = y;
      if (x < x0) x0 = x;
      if (x > x1) x1 = x;
      CHECK(row[w - 1 - x] == row[x]); /* bar and dot share the screen centre */
    }
  }
  CHECK(x0 == w / 2 - 20 && x1 == w / 2 + 19 && y0 == (h - 170) / 2 && y1 == y0 + 169);
  send_command(d, 0x8f, NULL, 0);
}
static void show_fw_after_application(unsigned profile) {
  uint32_t page[2];
  for (unsigned used = 0; used < 2; used++) {
    twodfx_emu *d = device(profile);
    if (used) {
      const uint8_t data[2] = {0x55, 0x55}, sprite[9] = {0xd0, 40, 120, 0, 0, 0, 0xc0, 2, 1};
      upload_bytes(d, 0, data, 2, 0); send_command(d, 0, sprite, 9); send_command(d, 63, sprite, 9);
      twodfx_emu_vsync(d); CHECK(pixel(d, 0x128, 120) == 5);
    }
    send_command(d, 0x8e, NULL, 0); twodfx_emu_vsync(d); page[used] = frame_hash(d);
    twodfx_emu_destroy(d);
  }
  CHECK(page[0] == page[1]);
}
int main(void) {
  for (unsigned profile = 0; profile < 2; profile++) {
    twodfx_emu *d = device(profile);
    curves(d, profile); one_pixel_diameters(d); overrun_marker(d); show_fw_after_application(profile);
    twodfx_emu_destroy(d);
  }
  puts("PASS: curve clipping, one-pixel diameters, overrun marker and SHOW_FW after an application");
  return 0;
}
