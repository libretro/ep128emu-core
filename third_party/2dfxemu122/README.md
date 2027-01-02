# Portable 2dfx emulator — 1.2.2

A portable C99 behavioural model of 2dfx hardware for Enterprise and TVC emulator integrations. It includes the device's command parser, 8 MiB resource RAM, sprites, both retained 2D drawing layers, indexed-mesh rendering, cursor and logo overlays, raster interrupts, collision reporting, built-in demonstrations and the SHOW_FW information page.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```


```cmake
add_subdirectory(path/to/2dfx_portable_emulator)
target_link_libraries(your_emulator PRIVATE twodfx_emu)
```


- `START_HERE.md`: integration entry point.
- `docs/INTEGRATION.md`: ports, video, IRQ and lifecycle.
- `docs/COMMAND_REFERENCE.md`: byte layouts and current semantics.
- `docs/EGGS.md`: the 22 current demonstrations.
- `docs/SNAPSHOT_FORMAT.md`: saved state.

The module emits palette indices and coverage. The host applies the selected machine's palette and video behaviour. See `LICENSE`, `ASSET_LICENSES.md` and `CREDITS.md` for the code and asset terms.

Commands 89h..8Dh write and read RRAM directly in bytes or blocks. Raster IRQ output is suppressed while a read is in progress. Route each guest F8h read to `twodfx_emu_read_f8` exactly once and use `twodfx_emu_peek_f8` for host inspection.

UNZX1 uses a 16-job FIFO with sticky STATUS5 on overflow. The existing HSYNC callback services queued resources independently of rendering; no guest-side handshake is added. See `docs/INTEGRATION.md` for callback scheduling and `docs/COMMAND_REFERENCE.md` for resource lifetime rules.
