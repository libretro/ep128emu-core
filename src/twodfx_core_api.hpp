// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef EP128EMU_A02_CORE_API_HPP
#define EP128EMU_A02_CORE_API_HPP
#include "twodfx_emu.h"

// Both firmware models expose the same opaque device handle ABI. Each
// device is owned exclusively by the API that created it.
extern "C" {
decltype(twodfx_emu_create) fx122_twodfx_emu_create;
decltype(twodfx_emu_destroy) fx122_twodfx_emu_destroy;
decltype(twodfx_emu_power_cycle) fx122_twodfx_emu_power_cycle;
decltype(twodfx_emu_write_f8) fx122_twodfx_emu_write_f8;
decltype(twodfx_emu_write_f9) fx122_twodfx_emu_write_f9;
decltype(twodfx_emu_hsync) fx122_twodfx_emu_hsync;
decltype(twodfx_emu_vsync) fx122_twodfx_emu_vsync;
decltype(twodfx_emu_engine_mode) fx122_twodfx_emu_engine_mode;
decltype(twodfx_emu_video_frame_count) fx122_twodfx_emu_video_frame_count;
decltype(twodfx_emu_machine) fx122_twodfx_emu_machine;
decltype(twodfx_emu_framebuffer_height) fx122_twodfx_emu_framebuffer_height;
decltype(twodfx_emu_display_layers_line) fx122_twodfx_emu_display_layers_line;
decltype(twodfx_emu_irq_asserted) fx122_twodfx_emu_irq_asserted;
decltype(twodfx_emu_snapshot_size) fx122_twodfx_emu_snapshot_size;
decltype(twodfx_emu_save_snapshot) fx122_twodfx_emu_save_snapshot;
decltype(twodfx_emu_load_snapshot) fx122_twodfx_emu_load_snapshot;
decltype(twodfx_emu_restore_cold_frame_count) fx122_twodfx_emu_restore_cold_frame_count;
decltype(twodfx_emu_rewind_page_count) fx122_twodfx_emu_rewind_page_count;
decltype(twodfx_emu_rewind_page_dirty) fx122_twodfx_emu_rewind_page_dirty;
decltype(twodfx_emu_rewind_read_page) fx122_twodfx_emu_rewind_read_page;
decltype(twodfx_emu_rewind_write_page) fx122_twodfx_emu_rewind_write_page;
decltype(twodfx_emu_rewind_clean) fx122_twodfx_emu_rewind_clean;
uint8_t fx122_twodfx_emu_read_f8(twodfx_emu *);
uint8_t fx122_twodfx_emu_peek_f8(const twodfx_emu *);
}
namespace Ep128Emu {
  struct A02CoreApi {
    decltype(&twodfx_emu_create) create;
    decltype(&twodfx_emu_destroy) destroy;
    decltype(&twodfx_emu_power_cycle) power_cycle;
    decltype(&twodfx_emu_write_f8) write_f8;
    decltype(&twodfx_emu_write_f9) write_f9;
    decltype(&twodfx_emu_hsync) hsync;
    decltype(&twodfx_emu_vsync) vsync;
    decltype(&twodfx_emu_engine_mode) engine_mode;
    decltype(&twodfx_emu_video_frame_count) video_frame_count;
    decltype(&twodfx_emu_machine) machine;
    decltype(&twodfx_emu_framebuffer_height) framebuffer_height;
    decltype(&twodfx_emu_display_layers_line) display_layers_line;
    decltype(&twodfx_emu_irq_asserted) irq_asserted;
    decltype(&twodfx_emu_snapshot_size) snapshot_size;
    decltype(&twodfx_emu_save_snapshot) save_snapshot;
    decltype(&twodfx_emu_load_snapshot) load_snapshot;
    decltype(&twodfx_emu_restore_cold_frame_count) restore_cold_frame_count;
    decltype(&twodfx_emu_rewind_page_count) rewind_page_count;
    decltype(&twodfx_emu_rewind_page_dirty) rewind_page_dirty;
    decltype(&twodfx_emu_rewind_read_page) rewind_read_page;
    decltype(&twodfx_emu_rewind_write_page) rewind_write_page;
    decltype(&twodfx_emu_rewind_clean) rewind_clean;
    uint8_t (*read_f8)(twodfx_emu *);
    uint8_t (*peek_f8)(const twodfx_emu *);
    static uint8_t legacyRead(twodfx_emu *p) { return twodfx_emu_read_f8(p); }
    static const A02CoreApi& select(bool newer) {
      static const A02CoreApi legacy = {
        twodfx_emu_create,
        twodfx_emu_destroy,
        twodfx_emu_power_cycle,
        twodfx_emu_write_f8,
        twodfx_emu_write_f9,
        twodfx_emu_hsync,
        twodfx_emu_vsync,
        twodfx_emu_engine_mode,
        twodfx_emu_video_frame_count,
        twodfx_emu_machine,
        twodfx_emu_framebuffer_height,
        twodfx_emu_display_layers_line,
        twodfx_emu_irq_asserted,
        twodfx_emu_snapshot_size,
        twodfx_emu_save_snapshot,
        twodfx_emu_load_snapshot,
        twodfx_emu_restore_cold_frame_count,
        twodfx_emu_rewind_page_count,
        twodfx_emu_rewind_page_dirty,
        twodfx_emu_rewind_read_page,
        twodfx_emu_rewind_write_page,
        twodfx_emu_rewind_clean,
        legacyRead, twodfx_emu_read_f8
      };
      static const A02CoreApi latest = {
        fx122_twodfx_emu_create,
        fx122_twodfx_emu_destroy,
        fx122_twodfx_emu_power_cycle,
        fx122_twodfx_emu_write_f8,
        fx122_twodfx_emu_write_f9,
        fx122_twodfx_emu_hsync,
        fx122_twodfx_emu_vsync,
        fx122_twodfx_emu_engine_mode,
        fx122_twodfx_emu_video_frame_count,
        fx122_twodfx_emu_machine,
        fx122_twodfx_emu_framebuffer_height,
        fx122_twodfx_emu_display_layers_line,
        fx122_twodfx_emu_irq_asserted,
        fx122_twodfx_emu_snapshot_size,
        fx122_twodfx_emu_save_snapshot,
        fx122_twodfx_emu_load_snapshot,
        fx122_twodfx_emu_restore_cold_frame_count,
        fx122_twodfx_emu_rewind_page_count,
        fx122_twodfx_emu_rewind_page_dirty,
        fx122_twodfx_emu_rewind_read_page,
        fx122_twodfx_emu_rewind_write_page,
        fx122_twodfx_emu_rewind_clean,
        fx122_twodfx_emu_read_f8, fx122_twodfx_emu_peek_f8
      };
      return newer ? latest : legacy;
    }
  };
}
#endif
