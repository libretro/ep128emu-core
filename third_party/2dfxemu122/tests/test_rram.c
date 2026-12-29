/* SPDX-License-Identifier: MIT */
/* RRAM byte/block commands 89h..8Dh, raster IRQ suppression and SHOW_FW labels. */
#include "test_helpers.h"

enum { WRITE_BYTE = 0x89, WRITE_BLOCK8, READ_BYTE, READ_BLOCK8, READ_BLOCK16 };
static uint8_t pattern(unsigned i) { return (uint8_t)(i * 73u + (i >> 8) * 5u + 18u); }

/* Sends the exact header of each command; a length of 256/65536 encodes as zero. */
static void header(twodfx_emu *d, unsigned op, uint32_t a, unsigned length) {
  uint8_t h[5] = {(uint8_t)a, (uint8_t)(a >> 8), (uint8_t)(a >> 16),
                  (uint8_t)length, (uint8_t)(length >> 8)};
  send_command(d, op, h, op == WRITE_BYTE || op == READ_BYTE ? 3 : op == READ_BLOCK16 ? 5 : 4);
}
static void idle(twodfx_emu *d) { /* status, repeated, and no open session */
  uint8_t status = twodfx_emu_peek_f8(d);
  CHECK(twodfx_emu_read_f8(d) == status && twodfx_emu_read_f8(d) == status);
  send_command(d, 0x45, NULL, 0); CHECK(twodfx_emu_transparent_colour(d) == 5);
  send_command(d, 0x40, NULL, 0); CHECK(twodfx_emu_transparent_colour(d) == 0);
}
static void read_back(twodfx_emu *d, unsigned op, uint32_t a, unsigned length) {
  header(d, op, a, length);
  for (unsigned i = 0; i < length; i++) CHECK(twodfx_emu_read_f8(d) == pattern(i));
  idle(d);
}
static void transfers(twodfx_emu *d) {
  static const unsigned sizes[] = {1, 2, 255, 256};
  static const uint32_t bases[] = {0x000000, 0x123456, 0x7fffff, 0x7fff80};
  for (unsigned b = 0; b < 4; b++) for (unsigned s = 0; s < 4; s++) {
    uint32_t a = bases[b]; unsigned n = sizes[s];
    uint32_t before = (a - 1) & 0x7fffff, after = (a + n) & 0x7fffff;
    header(d, WRITE_BYTE, before, 0); twodfx_emu_write_f9(d, 0xa5);
    header(d, WRITE_BYTE, after, 0); twodfx_emu_write_f9(d, 0x5a);
    /* Bit 23 is ignored on writes and reads. */
    header(d, WRITE_BLOCK8, a | 0x800000, n);
    for (unsigned i = 0; i < n; i++) {
      send_command(d, 0x4f, NULL, 0); /* strict: ignored */
      twodfx_emu_write_f9(d, pattern(i));
    }
    CHECK(twodfx_emu_transparent_colour(d) == 0);
    twodfx_emu_write_f9(d, 0xee); /* idle byte, not a 257th payload byte */
    for (unsigned i = 0; i < n; i++)
      CHECK(twodfx_emu_resource_byte(d, a + i) == pattern(i));
    CHECK(twodfx_emu_resource_byte(d, before) == 0xa5);
    CHECK(twodfx_emu_resource_byte(d, after) == 0x5a);
    idle(d);
    read_back(d, READ_BLOCK8, a, n);
    read_back(d, READ_BLOCK16, a | 0x800000, n);
    read_back(d, READ_BYTE, a | 0x800000, 1);
  }
  /* 65,536 bytes across the end of RRAM, plus one length over 255. */
  uint8_t h[5] = {0x00, 0x80, 0x7f, 0, 0};
  send_command(d, 0x80, h, 5);
  for (unsigned i = 0; i < 65536; i++) twodfx_emu_write_f9(d, pattern(i));
  read_back(d, READ_BLOCK16, 0x7f8000, 65536);
  read_back(d, READ_BLOCK16, 0x7f8000, 0x0102);
  /* Converted uploads read back as stored, not as sent. */
  for (unsigned f = 0; f < 3; f++) {
    uint8_t v = 0x1e; upload_bytes(d, 0x2000, &v, 1, f);
    header(d, READ_BYTE, 0x2000, 0);
    CHECK(twodfx_emu_read_f8(d) == twodfx_emu_convert_byte(v, f));
  }
  uint8_t v = 0x80; upload_bytes(d, 0x2000, &v, 1, 1); /* source 7 = left index bit 0 */
  header(d, READ_BYTE, 0x2000, 0); CHECK(twodfx_emu_read_f8(d) == 0x01);
}
static void framing(twodfx_emu *d, unsigned profile) {
  const uint8_t data[3] = {0x11, 0x22, 0x33}, low[5] = {0x00, 0x30, 0x00, 3, 0};
  upload_bytes(d, 0x3000, data, 3, 0);
  for (unsigned op = READ_BYTE; op <= READ_BLOCK16; op++) {
    unsigned need = op == READ_BYTE ? 3 : op == READ_BLOCK8 ? 4 : 5, n = op == READ_BYTE ? 1 : 3;
    uint8_t status = twodfx_emu_read_f8(d);
    twodfx_emu_write_f8(d, (uint8_t)op);
    for (unsigned i = 0; i < need; i++) {
      /* Partial header: status, then the unconsumed first byte. */
      for (unsigned k = 0; k < 3; k++) CHECK(twodfx_emu_read_f8(d) == (i < 3 ? status : 0x11));
      send_command(d, 0x4f, NULL, 0); send_command(d, 0x8e, NULL, 0);
      twodfx_emu_write_f9(d, low[i]);
    }
    for (unsigned i = 0; i < n; i++) {
      for (unsigned k = 0; k < 9; k++) twodfx_emu_write_f9(d, 0xff);
      for (unsigned c = 0; c < 256; c++) if (c != 0x8f) twodfx_emu_write_f8(d, (uint8_t)c);
      CHECK(twodfx_emu_peek_f8(d) == data[i]); /* host inspection does not consume */
      (void)twodfx_emu_irq_asserted(d); (void)pixel(d, 200, 100);
      CHECK(twodfx_emu_read_f8(d) == data[i]);
    }
    idle(d);
    for (unsigned i = 0; i < 3; i++) CHECK(twodfx_emu_resource_byte(d, 0x3000 + i) == data[i]);
  }
  /* Read-session F9h bytes never reach the demo FIFO; idle ones do again. */
  uint8_t in;
  send_command(d, 0xc2, NULL, 0); twodfx_emu_vsync(d); CHECK(twodfx_emu_egg_active(d));
  header(d, WRITE_BYTE, 0x3000, 0); twodfx_emu_write_f9(d, 0x44);
  header(d, READ_BYTE, 0x3000, 0); twodfx_emu_write_f9(d, 0x99);
  CHECK(!twodfx_emu_egg_pop_input(d, &in));
  CHECK(twodfx_emu_read_f8(d) == 0x44);
  twodfx_emu_write_f9(d, 0x77); CHECK(twodfx_emu_egg_pop_input(d, &in) && in == 0x77);
  /* Reset and power cycle end each session type at any point. */
  for (unsigned op = WRITE_BYTE; op <= READ_BLOCK16; op++) for (unsigned part = 0; part < 6; part++) {
    send_command(d, 0x8f, NULL, 0); send_command(d, op, low, part);
    send_command(d, 0x8f, NULL, 0); idle(d);
    send_command(d, op, low, part); twodfx_emu_power_cycle(d);
    CHECK(twodfx_emu_read_f8(d) == 0xff);
    header(d, READ_BYTE, 0, 0); CHECK(twodfx_emu_read_f8(d) == 0xff); /* asleep */
    uint8_t on = 1; send_command(d, 0x50, &on, 1); idle(d);
    CHECK(twodfx_emu_machine(d) == (twodfx_machine)profile);
  }
}
static void raster_irq(twodfx_emu *d) {
  send_command(d, 0x8f, NULL, 0);
  for (unsigned i = 0; i < 4; i++) {
    uint8_t line[2] = {0, (uint8_t)(60 + i)}; send_command(d, 0x54 + i, line, 2);
  }
  const uint8_t zeros[2] = {0, 0}, h[4] = {0, 0x30, 0, 2};
  upload_bytes(d, 0x3000, zeros, 2, 0); /* zero bits would look like pending flags */
  const uint8_t stream[4] = {0x40, 0x66, 1, 254}, job[6] = {0, 0x40, 0, 0, 0x50, 0};
  upload_bytes(d, 0x4000, stream, 4, 0);
  for (unsigned genuine = 0; genuine < 2; genuine++) {
    if (genuine) { twodfx_emu_hsync(d, 61); CHECK(twodfx_emu_irq_asserted(d)); }
    uint8_t kept = genuine ? 2 : 0;
    send_command(d, 0x83, job, 6);
    twodfx_emu_write_f8(d, READ_BLOCK8);
    for (unsigned i = 0; i <= 5; i++) { /* opcode, four header bytes, one data byte */
      CHECK(!twodfx_emu_irq_asserted(d) && twodfx_emu_raster_pending(d) == kept);
      if (i < 3) CHECK((twodfx_emu_read_f8(d) & 0x1e) == (0x1e & ~(kept << 1)));
      for (unsigned l = 60; l < 64; l++) twodfx_emu_hsync(d, (uint16_t)l);
      twodfx_emu_vsync(d);
      CHECK(!twodfx_emu_irq_asserted(d) && twodfx_emu_raster_pending(d) == kept);
      if (i < 4) twodfx_emu_write_f9(d, h[i]); else CHECK(twodfx_emu_read_f8(d) == 0);
    }
    /* The queued job was serviced during the read. */
    CHECK(twodfx_emu_resource_job_status(d) == TWODFX_RESOURCE_JOB_SUCCESS);
    CHECK(twodfx_emu_resource_byte(d, 0x5000) == 0x66);
    CHECK(twodfx_emu_irq_asserted(d) == (int)genuine); /* nothing replayed */
    CHECK((twodfx_emu_read_f8(d) & 0x1e) == (0x1e & ~(kept << 1)));
    twodfx_emu_hsync(d, 60);
    CHECK(twodfx_emu_irq_asserted(d) && twodfx_emu_raster_pending(d) == (kept | 1));
    send_command(d, 0x58, NULL, 0); CHECK(!twodfx_emu_irq_asserted(d));
  }
  /* A queued job is not drained by a read; it still is by the next HSYNC. */
  header(d, WRITE_BYTE, 0x5000, 0); twodfx_emu_write_f9(d, 0x12);
  send_command(d, 0x83, job, 6);
  header(d, READ_BYTE, 0x5000, 0); CHECK(twodfx_emu_read_f8(d) == 0x12);
  twodfx_emu_hsync(d, 0);
  header(d, READ_BYTE, 0x5000, 0); CHECK(twodfx_emu_read_f8(d) == 0x66);
}
/* Every lit glyph pixel must reach the framebuffer, inside the BASIC-safe area. */
static void label(twodfx_emu *d, unsigned profile, unsigned slot, const char *text) {
  twodfx_2dpt_entry e, colour; twodfx_font_descriptor f; unsigned lit = 0;
  CHECK(twodfx_emu_get_2dpt(d, 1, 0, 1, &colour) && colour.opcode == 0x61);
  CHECK(twodfx_emu_get_2dpt(d, 1, slot, 1, &e) && e.opcode == 0x70);
  CHECK(twodfx_emu_get_font(d, e.payload[3], &f));
  unsigned x = ((e.payload[0] & 0x30u) << 4) | e.payload[1], y = ((e.payload[0] & 8u) << 5) | e.payload[2];
  uint32_t string = e.payload[4] | (uint32_t)e.payload[5] << 8 | (uint32_t)e.payload[6] << 16;
  unsigned w = f.width_units * 8u, h = f.height_units * 8u, n = (unsigned)strlen(text);
  CHECK(x >= (profile ? 126u : 124u) && x + n * w - 1 <= (profile ? 637u : 763u));
  CHECK(y >= (profile ? 49u : 38u) && y + h - 1 <= (profile ? 288u : 262u));
  for (unsigned i = 0; i < n; i++) {
    CHECK(twodfx_emu_resource_byte(d, string + i) == (uint8_t)text[i]);
    for (unsigned gy = 0; gy < h; gy++) for (unsigned gx = 0; gx < w; gx++) {
      uint32_t a = f.resource_address + ((uint8_t)text[i] * h + gy) * f.width_units + gx / 8;
      if (!((twodfx_emu_resource_byte(d, a) << (gx & 7)) & 0x80)) continue;
      CHECK(pixel(d, x + i * w + gx, y + gy) == colour.payload[0] >> 4); lit++;
    }
  }
  CHECK(lit && twodfx_emu_resource_byte(d, string + n) == 0x80);
}
static void show_fw(twodfx_emu *d, unsigned profile) {
  send_command(d, 0x8e, NULL, 0); twodfx_emu_vsync(d);
  label(d, profile, 1, "FIRMWARE: " TWODFX_EMU_VERSION);
  label(d, profile, 2, profile ? "MODE: TVC" : "MODE: ENTERPRISE");
  label(d, profile, 3, "TYPE: EMU");
  /* Terminal: new commands are ignored too. */
  uint32_t page = frame_hash(d); uint8_t status = twodfx_emu_read_f8(d);
  header(d, READ_BYTE, 0x7c5000, 0); CHECK(twodfx_emu_read_f8(d) == status);
  header(d, WRITE_BYTE, 0, 0); twodfx_emu_write_f9(d, 1); twodfx_emu_vsync(d);
  CHECK(twodfx_emu_resource_byte(d, 0) == 0 && frame_hash(d) == page);
}
int main(void) {
  CHECK(!strcmp(TWODFX_EMU_VERSION, "1.2.2"));
  for (unsigned profile = 0; profile < 2; profile++) {
    twodfx_emu *d = device(profile);
    transfers(d); framing(d, profile); raster_irq(d);
    send_command(d, 0x8f, NULL, 0); show_fw(d, profile);
    twodfx_emu_destroy(d);
  }
  puts("PASS: RRAM byte/block transfers, wrap, zero lengths, strict framing, raster IRQ suppression and SHOW_FW labels");
  return 0;
}
