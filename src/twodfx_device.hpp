// SPDX-License-Identifier: GPL-2.0-or-later

// Retains independently licensed core copyright in third_party/2dfxemu/LICENSE.
#ifndef EP128EMU_A02_2DFX_DEVICE_HPP
#define EP128EMU_A02_2DFX_DEVICE_HPP

#ifdef ENABLE_A02_2DFX
#define EP128EMU_A02_SNAPSHOT_SUPPORTED 1
#include "twodfx_emu.h"
#include "fileio.hpp"
#include "twodfx_rewind.hpp"
#include <vector>
#include <algorithm>
#include "twodfx_video_line.hpp"
#include "display.hpp"   // canonical VM display VSYNC line thresholds
#include <string.h>
#include <new>
#include <atomic>
#include <stdint.h>

namespace Ep128Emu {
  class A02TwoDFX {
   private:
    twodfx_emu *device_;
    const A02CoreApi *api_;
    std::atomic<bool> newer_;
    mutable A02Rewind rewind_;
    uint16_t line_;
    uint8_t lastCommand_;
    std::atomic<bool> touched_;
    std::atomic<bool> engineActive_;
    mutable std::atomic<uint8_t> statusByte_;
    std::atomic<bool> enabled_;
    bool frameBoundarySeen_;
    uint8_t visibilityMask_; // host presentation preference; never serialized
    uint8_t composedLine_[A02VideoLine::kMaxEncodedBytes];

    A02TwoDFX(const A02TwoDFX&);
    A02TwoDFX& operator=(const A02TwoDFX&);
   public:
    enum { ShowNativeLayer = 8u };
    explicit A02TwoDFX(twodfx_machine machine)
      : device_(A02CoreApi::select(false).create(machine)),
        api_(&A02CoreApi::select(false)), newer_(false),
        line_(0), lastCommand_(0xFF), touched_(false),
        engineActive_(false), statusByte_(0xFF),
        enabled_(true), frameBoundarySeen_(false), visibilityMask_(TWODFX_DISPLAY_ALL | ShowNativeLayer)
    {
      if (!device_)
        throw std::bad_alloc();
    }

    ~A02TwoDFX()
    {
      api_->destroy(device_);
    }

    void saveSnapshot(File::Buffer& b) const
    {
      b.writeUInt32(newer() ? 0x01000001U : 0x01000000U);
      b.writeBoolean(enabled());
      const bool used = touched();
      b.writeBoolean(used);
      b.writeUInt16(line_);
      b.writeByte(lastCommand_);
      b.writeBoolean(frameBoundarySeen_);
      b.writeByte(statusByte_.load(std::memory_order_relaxed));
      b.writeBoolean(engineActive_.load(std::memory_order_relaxed));
      b.writeUInt64(videoFrames());
      const size_t n = used ? api_->snapshot_size() : 0;
      b.writeUInt32(uint32_t(n));
      if (n) {
        std::vector<unsigned char> data(n);
        if (!api_->save_snapshot(device_, data.data(), n))
          throw Exception("cannot save 2DFX device state");
        b.writeData(data.data(), n);
      }
    }

    // Decode into a detached device. The live VM is unchanged on rejection.
    void loadSnapshot(File::Buffer& b)
    {
      const uint32_t version = b.readUInt32();
      if (version != 0x01000000U && version != 0x01000001U)
        throw Exception("unsupported 2DFX host state version");
      setNewer(version == 0x01000001U);
      const unsigned enabled = b.readByte(), used = b.readByte();
      const uint16_t line = b.readUInt16();
      const uint8_t command = b.readByte(), boundary = b.readByte();
      const uint8_t status = b.readByte(), engine = b.readByte();
      const uint64_t frames = b.readUInt64();
      const size_t n = size_t(b.readUInt32());
      if (enabled > 1 || used > 1 || boundary > 1 || engine > 1 ||
          (!enabled && (used || engine)) || (!used && engine) ||
          n != (used ? api_->snapshot_size() : 0) ||
          b.getDataSize() - b.getPosition() != n)
        throw Exception("invalid 2DFX host state");
      if (used) {
        if (!api_->load_snapshot(device_, b.getData() + b.getPosition(), n) ||
            api_->video_frame_count(device_) != frames ||
            bool(api_->engine_mode(device_)) != bool(engine))
          throw Exception("invalid 2DFX device snapshot");
      }
      else if (!api_->restore_cold_frame_count(device_, frames))
        throw Exception("cannot restore cold 2DFX clock");
      b.setPosition(b.getPosition() + n);
      enabled_.store(bool(enabled), std::memory_order_relaxed);
      touched_.store(bool(used), std::memory_order_relaxed);
      line_ = line; lastCommand_ = command; frameBoundarySeen_ = bool(boundary);
      statusByte_.store(status, std::memory_order_relaxed);
      engineActive_.store(bool(engine), std::memory_order_relaxed);
    }

    void swapSnapshot(A02TwoDFX& other)
    {
      rewind_.invalidate(); other.rewind_.invalidate();
      std::swap(device_, other.device_); std::swap(api_, other.api_);
      const bool oldModel = newer_.exchange(other.newer(), std::memory_order_relaxed);
      other.newer_.store(oldModel, std::memory_order_relaxed);
      std::swap(line_, other.line_);
      std::swap(lastCommand_, other.lastCommand_);
      std::swap(frameBoundarySeen_, other.frameBoundarySeen_);
      const bool enabled = enabled_.exchange(other.enabled(), std::memory_order_relaxed);
      other.enabled_.store(enabled, std::memory_order_relaxed);
      const bool used = touched_.exchange(other.guestBusTouched(), std::memory_order_relaxed);
      other.touched_.store(used, std::memory_order_relaxed);
      const bool engine = engineActive_.exchange(other.engineActive_.load(std::memory_order_relaxed), std::memory_order_relaxed);
      other.engineActive_.store(engine, std::memory_order_relaxed);
      const uint8_t status = statusByte_.exchange(other.statusByte_.load(std::memory_order_relaxed), std::memory_order_relaxed);
      other.statusByte_.store(status, std::memory_order_relaxed);
    }

    std::shared_ptr<const VirtualMachine::RewindDeviceState> captureRewind() const
    {
      if (!enabled()) return std::shared_ptr<const VirtualMachine::RewindDeviceState>();
      A02Rewind::HostState h;
      h.line=line_; h.command=lastCommand_; h.boundary=frameBoundarySeen_;
      h.used=guestBusTouched(); h.engine=engineActive_.load(std::memory_order_relaxed);
      h.status=statusByte_.load(std::memory_order_relaxed);
      return rewind_.capture(device_, h, *api_);
    }
    bool canRestoreRewind(const std::shared_ptr<const VirtualMachine::RewindDeviceState>& state) const
    {
      return enabled() ? rewind_.accepts(state) : !state;
    }
    void restoreRewind(const std::shared_ptr<const VirtualMachine::RewindDeviceState>& state)
    {
      if (!canRestoreRewind(state))
        throw Exception("stale or foreign 2DFX rewind owner");
      if (!state) return;
      std::shared_ptr<const A02Rewind::State> s =
          std::static_pointer_cast<const A02Rewind::State>(state);
      rewind_.restore(device_, s, *api_);
      line_=s->host.line; lastCommand_=s->host.command;
      frameBoundarySeen_=s->host.boundary != 0;
      touched_.store(s->host.used != 0, std::memory_order_relaxed);
      engineActive_.store(s->host.engine != 0, std::memory_order_relaxed);
      statusByte_.store(s->host.status, std::memory_order_relaxed);
    }
    size_t rewindMemoryUsage() const { return rewind_.memoryUsage(); }

    // Runtime expansion switch. Resetting on every transition drops all
    // framebuffer/resource, pending IRQ, and parser state atomically.
    bool enabled() const { return enabled_.load(std::memory_order_relaxed); }
    void setEnabled(bool state)
    {
      if (enabled() == state)
        return;
      enabled_ = state;
      reset();
    }

    bool newer() const { return newer_.load(std::memory_order_relaxed); }
    void setNewer(bool state)
    {
      if (newer() == state) return;
      const A02CoreApi& next = A02CoreApi::select(state);
      twodfx_emu *replacement = next.create(api_->machine(device_));
      if (!replacement) throw std::bad_alloc();
      api_->destroy(device_);
      device_ = replacement;
      api_ = &next;
      newer_.store(state, std::memory_order_relaxed);
      reset();
    }

    void reset()
    {
      rewind_.invalidate();
      api_->power_cycle(device_);
      line_ = 0;
      lastCommand_ = 0xFF;
      touched_ = false;
      engineActive_.store(false, std::memory_order_relaxed);
      statusByte_.store(0xFF, std::memory_order_relaxed);
      frameBoundarySeen_ = false;
    }

    void write(uint16_t port, uint8_t value)
    {
      if (!enabled()) return;
      if ((port & 0xFFu) == 0xF8u) {
        api_->write_f8(device_, value);
        lastCommand_ = value;
      }
      else if ((port & 0xFFu) == 0xF9u) {
        api_->write_f9(device_, value);
      }
      else {
        return;
      }
      touched_ = true;
      // The physical board's green LED reflects the running 2DFX engine,
      // not the host's expansion-card attachment or historical bus traffic.
      // Read the C core on its emulation owner thread and publish atomically.
      engineActive_.store(api_->engine_mode(device_) !=
                          TWODFX_EMU_ENGINE_OFF, std::memory_order_relaxed);
      statusByte_.store(api_->peek_f8(device_),
                        std::memory_order_relaxed);
    }

    uint8_t read(uint16_t port) const
    {
      if (!enabled()) return 0xFF;
      if ((port & 0xFFu) != 0xF8u) return 0xFF;
      const uint8_t value = api_->read_f8(device_);
      if (newer()) statusByte_.store(api_->peek_f8(device_), std::memory_order_relaxed);
      return value;
    }

    uint8_t debugRead(uint16_t port) const
    {
      if (!enabled()) return 0xFF;
      return ((port & 0xFFu) == 0xF8u ? lastCommand_ : uint8_t(0xFF));
    }

    void hsync()
    {
      if (!enabled()) return;
      api_->hsync(device_, line_);
      statusByte_.store(api_->peek_f8(device_),
                        std::memory_order_relaxed);
      if (line_ < 0xFFFFu)
        line_++;
    }

    // Direct core clock for standalone firmware/host unit tests.
    void vsync()
    {
      if (!enabled()) return;
      api_->vsync(device_);
      // The portable core can change the engine state on the VSYNC edge
      // (e.g. final firmware demo); reflect that in the host status LED.
      engineActive_.store(api_->engine_mode(device_) !=
                          TWODFX_EMU_ENGINE_OFF, std::memory_order_relaxed);
      statusByte_.store(api_->peek_f8(device_),
                        std::memory_order_relaxed);
      line_ = 0;
      frameBoundarySeen_ = true;
    }

    // Real NICK asserts VSYNC repeatedly on successive scanlines, whereas
    // the 2DFX core accepts one 50 Hz FRAME edge. Reuse the existing
    // FLTK/capture minimum-line gate; never count one NICK pulse as a frame.
    // TVC CRTC normally supplies one VSYNC per 312 scanlines.
    bool hardwareVsync()
    {
      if (!enabled()) return false;
      const unsigned minFrameLines =
          EP128EMU_VSYNC_MIN_LINES - EP128EMU_VSYNC_OFFSET;
      if (frameBoundarySeen_ && line_ < minFrameLines)
        return false;
      vsync();
      return true;
    }

    uint64_t videoFrames() const
    {
      return api_->video_frame_count(device_);
    }

    // VM owner lock is required for changing this host-only preference.
    void setShowLayer(unsigned layer, bool show)
    {
      layer &= TWODFX_DISPLAY_ALL | ShowNativeLayer;
      visibilityMask_ = uint8_t(show ? (visibilityMask_ | layer) : (visibilityMask_ & ~layer));
    }
    bool showLayer(unsigned layer) const { return (visibilityMask_ & layer) == layer; }
    void setShowSprites(bool show) { setShowLayer(TWODFX_DISPLAY_SPRITES, show); }
    bool showSprites() const { return showLayer(TWODFX_DISPLAY_SPRITES); }

    // The same bounded wire packet is sent to FLTK/GL and video capture.
    // When no selected pixels exist, return the original bytes unchanged.
    const uint8_t *composeLine(const uint8_t *src, size_t *nBytes,
                               const uint8_t *nickPalette,
                               const uint8_t *physicalGate = 0)
    {
      if (!enabled() || !src || !nBytes || *nBytes == 0)
        return src;
      const uint8_t *blankGate = showLayer(ShowNativeLayer) ? 0 : physicalGate;
      if (!touched_ && !blankGate) return src;
      const bool tvc = (api_->machine(device_) == TWODFX_EMU_TVC);




      const unsigned lineOffset = tvc ? 19U : 21U;
      const bool cardLine = touched_ && line_ >= lineOffset &&
          line_ - lineOffset < api_->framebuffer_height(device_);
      if (!cardLine && !blankGate) return src;
      uint8_t colours[A02VideoLine::kPixels] = {0};
      uint8_t coverage[A02VideoLine::kPixels] = {0};
      const size_t left = (tvc ? 2U : 28U);
      const bool cardVisible = cardLine && api_->display_layers_line(
                                   device_, 0U, line_ - lineOffset,
                                   colours + left, coverage + left,
                                   A02VideoLine::kPixels - left, visibilityMask_);
      if (!cardVisible && !blankGate) return src;
      // Physical /EXTC can override the computer's active video only.
      // A 2DFX-selected pixel in programmable NICK/CRTC border or sync
      // must NOT affect the transmitted frame. The hardware reader owns
      // the exact gate for each half slot, even in solid-colour video.
      if (physicalGate) {
        bool anyVisible = false;
        for (size_t slot = 0; slot < A02VideoLine::kSlots; ++slot) {
          if (!(physicalGate[slot] & 0x01u))
            memset(coverage + slot * 16, 0, 8);
          if (!(physicalGate[slot] & 0x02u))
            memset(coverage + slot * 16 + 8, 0, 8);
          for (size_t px = 0; px < 16; ++px)
            anyVisible |= (coverage[slot * 16 + px] != 0);
        }
        if (!anyVisible && !blankGate)
          return src;
      }
      size_t nextBytes = 0;
      if (!A02VideoLine::compose(src, *nBytes, colours, coverage,
                                  nickPalette, tvc,
                                  composedLine_, sizeof(composedLine_),
                                  nextBytes, blankGate))
        return src;  // Bounded fail-closed: no potentially corrupt output.
      *nBytes = nextBytes;
      return composedLine_;
    }

    bool irq() const { return enabled() && api_->irq_asserted(device_) != 0; }
    bool touched() const { return enabled() && touched_.load(std::memory_order_relaxed); }
    // Host UI polls this without taking the emulation thread's heavy lock.
    // It is a guest F8h/F9h access indicator, NOT a simulated PCB GPIO.
    // Thread-safe live engine state: OFF after power-cycle or 50h/00h,
    // lit after 50h/01h or 50h/FFh. No speculative PCB GPIO animation.
    bool engineActive() const
    {
      return enabled() && engineActive_.load(std::memory_order_relaxed);
    }
    uint8_t statusSnapshot() const
    {
      // Read-only GUI/debug sample: no guest port accesses or owner lock.
      return statusByte_.load(std::memory_order_relaxed);
    }
    bool guestBusTouched() const
    {
      return touched_.load(std::memory_order_relaxed);
    }
    uint16_t rawLine() const { return line_; }
    const twodfx_emu *native() const { return newer() ? 0 : device_; }
  };
}
#endif  // ENABLE_A02_2DFX
#endif  // EP128EMU_A02_2DFX_DEVICE_HPP
