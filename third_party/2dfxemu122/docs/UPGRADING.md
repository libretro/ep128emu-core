# Updating an integration to 1.2.2

## From 1.2.1 to 1.2.2

Portable 1.2.2 is a version-alignment release for the physical 2dfx 1.2.2 firmware candidate. The only production-code change from portable 1.2.1 is `TWODFX_EMU_VERSION`, which also updates the SHOW_FW information screen. There are no changes to guest commands, rendering, IRQ behaviour, the host API or snapshot format. Rebuild the module; no additional host integration changes are needed.

## From 1.1.4 to 1.2.2

Versions 1.2.0 and 1.2.1 were development deliveries; this section covers everything since the public 1.1.4 release.

The complete package can replace the old module directory. The accompanying patch targets the exact 1.1.4 `2dfx_portable_emulator/` tree. From inside that directory:

```sh
git apply --check /path/to/2dfxemu_v1_1_4_to_v1_2_2.patch
git apply /path/to/2dfxemu_v1_1_4_to_v1_2_2.patch
```

`patch -p1` also works. Integrations still on 1.1.0 need the changes in the second half of this document as well.

Guest programs gain five commands, `89h..8Dh`, for direct RRAM byte/block writes and reads; see `COMMAND_REFERENCE.md`. SHOW_FW reports 1.2.2 and adds `TYPE: EMU`. Four display defects are corrected; everything else renders as in 1.1.4:

- ELLIPSE, FILL_ELLIPSE, ARC and PIE (6Ah..6Dh, EAh..EDh) keep their shape when they extend past the top or left edge and the XY offset is (0,0). Previously they were squeezed. Workarounds that use a nonzero offset still work and now give the same picture.
- ELLIPSE and FILL_ELLIPSE with a zero X radius are one pixel wide, and the paper core of an ELLIPSE no longer spills over its ring when it is one pixel wide. Previously both were two pixels wide.
- SHOW_FW no longer shows the application's sprites on top of the page.
- The dot of the overrun marker is centred under its bar.

### Required host changes

Rebuild every integration. The library's production source file list is the same, ABI version 1 is retained and existing functions keep their names and C linkage, but one source-level signature changed because a guest read can now consume data:

| 1.1.4 | 1.2.2 |
|---|---|
| `uint8_t twodfx_emu_read_f8(const twodfx_emu *d)` | `uint8_t twodfx_emu_read_f8(twodfx_emu *d)` |
| `TwoDfxAdapter::readPort(uint16_t) const` | `TwoDfxAdapter::readPort(uint16_t)` |
| — | new: `uint8_t twodfx_emu_peek_f8(const twodfx_emu *d)` |
| — | new: `TwoDfxAdapter::peekPort(uint16_t) const` |

1. Guest F8h reads: keep calling `twodfx_emu_read_f8` / `readPort`, exactly once per I/O read. Make a calling method non-const where the compiler reports it; do not cast const away. Matching function-pointer types need the same change.
2. Debugger, monitor and status displays: switch to `twodfx_emu_peek_f8` / `peekPort`. A leftover inspection call to the read function would steal a byte from a running guest transfer.
3. Interrupts: keep using `twodfx_emu_irq_asserted` / `wantsInterrupt`, which now include the suppression during RRAM reads. If the host updates its interrupt line only on HSYNC or port writes, also update it after F8h reads.

The snapshot format is still 15 and 1.1.4 states load. Restoring a snapshot taken in the middle of an RRAM transfer is not supported; a state saved during a read is rejected on load. See `SNAPSHOT_FORMAT.md`.

## From 1.1.0 to 1.1.4

The complete package can replace the old module directory. Preserve and reapply any host-local integration changes. An accompanying unified patch targets the exact `2dfx_portable_emulator/` directory from `2dfx_portable_emulator_complete_source_MIT.zip`.

From inside that old module directory:

```sh
git apply --check /path/to/2dfxemu_v1_1_0_to_v1_1_4.patch
git apply /path/to/2dfxemu_v1_1_0_to_v1_1_4.patch
```

The patch also works with `patch -p1` on an unmodified baseline. If the host modified the old module, review conflicts instead of forcing application. Delete any old build directory and rebuild. `SOURCE_MANIFEST.sha256` describes the resulting release tree.

### Host-side changes

The `twodfx_emu_*` C interface and ABI version 1 are retained. CMake now compiles 22 demo units from `src/demos`; manual source lists must use the new paths, include the new D4 graphics file, and remove the former D4 scope and DF files. New helpers are `.inc` files included by the core, not separate compilation units. `portable_support.h` replaces the old support headers.

Prefer `twodfx_adapter.hpp` and `TwoDfxAdapter` in new integrations. The old adapter remains an alias. Save-state format is now 15 and includes independently maintained demo state. Existing format-13 peripheral chunks are rejected.

Remove host workarounds for NICK conversion or unwritten drawing slots. NICK/TVC converted uploads now produce the correct internal indices; every reset 2DPT slot contains RET. An unwritten gap therefore terminates drawing. Insert explicit NOP commands when a guest program deliberately needs gaps.

UNZX1 requests now enter a 16-job FIFO; overflow rejects only the new request and sets sticky STATUS5. `53h` acknowledges the latch. Keep calling HSYNC on every emulated scanline, including during uploads, with ENGINE_OFF and with raster interrupts disabled. Each callback services the entire FIFO; VSYNC is a fallback. No added guest delay or handshake is required for independent source regions. The C interface is unchanged. Saved state includes the queue and overrun latch.

### Guest program changes

Byte counts below exclude the F8h opcode and include the slot for drawing commands. All coordinates marked XYZ are signed 16-bit little-endian.

| Command | 1.1.4 F9h layout |
|---|---|
| TRIANGLE/FILL_TRIANGLE, 75h/76h | slot, H01, X0, Y0, X1, Y1, H2, X2, Y2 |
| DEFINE_MESH, 86h | id, address low, mid, high7, vertex count−1, triangle-count highbits, triangle-count low8 |
| SET_CAMERA_POSE, 88h | Xlo, Xhi, Ylo, Yhi, Zlo, Zhi, angle highbits, roll low8, yaw low8, pitch low8 |
| DRAW_MESH, 7Ah..7Ch | slot, Xlo, Xhi, Ylo, Yhi, Zlo, Zhi, angle highbits, roll low8, yaw low8, pitch low8, mesh id |

DEFINE_MESH's two triangle bytes encode **count−1**, high part first; only bit0 of the high byte is used. Angle highbits: roll in bits5..4, yaw in bits3..2, pitch in bits1..0; bits7..6 ignored. Do not retain the old contiguous 30-bit angle packing.

TRIANGLE uses H01 bits7..6 for native stroke width−1 (1..4 pixels), with paper fill when paper differs from the transparent key. FILL_TRIANGLE retains half-open pixel-centre coverage.

PATTERN_FILL and PATTERN_BUCKET_FILL use their first coordinate/highbits byte: bit6 selects screen-relative phase; bit7 skips source pixels equal to the transparent key. Clear bit6 means rectangle-local or seed-local phase. Bits live in the highbits byte, **not the pattern-bank byte**. Set bit6 for an older screen-relative bucket effect. Odd X/width in PATTERN_FILL are preserved.

SHOW_BUILTIN_LOGO 90h uses highbits bit7 for the 103 × 40 logo; clear selects 206 × 79. Pointer commands 92h..95h are additive. For exact layouts and unchanged commands, see `COMMAND_REFERENCE.md`.

D4 now selects the six-scene graphics demo, D5 the updated public-mesh tunnel. DF and D6 are unassigned. There is no pointer egg. Existing applications that explicitly set projection values keep those settings; applications using reset defaults receive FX=579/508 for Enterprise/TVC.
