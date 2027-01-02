
// ep128emu -- portable Enterprise 128 emulator
// Copyright (C) 2003-2010 Istvan Varga <istvanv@users.sourceforge.net>
// http://sourceforge.net/projects/ep128emu/
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

#ifndef EP128EMU_DISPLAY_HPP
#define EP128EMU_DISPLAY_HPP

#include "ep128emu.hpp"
#include <atomic>
#include <vector>

#define EP128EMU_VSYNC_MIN_LINES        290
#define EP128EMU_VSYNC_MAX_LINES        351
#define EP128EMU_VSYNC_OFFSET           21

namespace Ep128Emu {

  class VideoDisplay {
   private:
    std::atomic<uint64_t> frameSequenceNumber;
   protected:
    inline void notifyFrameDone()
    {
      frameSequenceNumber.fetch_add(1ULL, std::memory_order_relaxed);
    }
   public:
    class DisplayParameters {
     public:
      /*!
       * 0: full horizontal resolution, no interlace (768x288),
       *    no texture filtering, no blend effects
       * 1: half horizontal resolution, no interlace (384x288)
       * 2: full horizontal resolution, no interlace (768x288)
       * 3: full horizontal resolution, interlace (768x576)
       * 4: full horizontal resolution, interlace (768x576), TV emulation
       */
      int     displayQuality;
      /*!
       * 0: single buffered display
       * 1: double buffered display
       * 2: double buffered display with resampling to monitor refresh rate
       */
      int     bufferingMode;
      // 0: original; 2: Scale2x; 4: Scale4x; 8: OmniScale OpenGL.
      int     pixelArtScale;
      /*!
       * Function to convert 8-bit color indices to red, green, and blue
       * levels (in the range 0.0 to 1.0); if NULL, greyscale is assumed.
       */
      void    (*indexToRGBFunc)(uint8_t color,
                                float& red, float& green, float& blue);
      /*! Brightness (default: 0.0). */
      float   brightness;
      /*! Contrast (default: 1.0). */
      float   contrast;
      /*! Gamma (default: 1.0, higher values result in a brighter display). */
      float   gamma;
      /*! Color hue shift (-180.0 to 180.0, default: 0.0). */
      float   hueShift;
      /*! Color saturation (default: 1.0). */
      float   saturation;
      /*! Brightness for red channel. */
      float   redBrightness;
      /*! Contrast for red channel. */
      float   redContrast;
      /*! Gamma for red channel. */
      float   redGamma;
      /*! Brightness for green channel. */
      float   greenBrightness;
      /*! Contrast for green channel. */
      float   greenContrast;
      /*! Gamma for green channel. */
      float   greenGamma;
      /*! Brightness for blue channel. */
      float   blueBrightness;
      /*! Contrast for blue channel. */
      float   blueContrast;
      /*! Gamma for blue channel. */
      float   blueGamma;
      /*! Controls vertical filtering of textures (0.0 to 1.0). */
      float   lineShade;
      /*! Scale applied to pixels written to the frame buffer. */
      float   blendScale;
      /*! Scale applied to old pixels in frame buffer. */
      float   motionBlur;
      /*!
       * Pixel aspect ratio to assume.
       * (calculated as (screen_width / screen_height) / (X_res / Y_res))
       */
      float   pixelAspectRatio;
      /*! Use exact integer scaling of the raw 768x576 display raster. */
      bool    pixelPerfect;
     private:
      static void defaultIndexToRGBFunc(uint8_t color,
                                        float& red, float& green, float& blue);
      void copyDisplayParameters(const DisplayParameters& src);
     public:
      DisplayParameters();
      DisplayParameters(const DisplayParameters& dp);
      DisplayParameters& operator=(const DisplayParameters& dp);
      void applyColorCorrection(float& red, float& green, float& blue) const;
    };
    class RewindState {
     public:
      int   curLine;
      int   vsyncCnt;
      bool  vsyncState;
      bool  oddFrame;
      // Host-side completed-frame payload used by exact paused rewind.
      // The format is display-implementation-specific and never becomes
      // emulated target state.
      std::vector<unsigned char> frameData;
      // Producer-side video state at the snapshot point. This can already
      // contain scanlines from the next frame after the last completed one.
      std::vector<unsigned char> producerFrameData;
      int   producerLastLineNum;
      bool  producerPrvFrameWasOdd;
      bool  valid;
      RewindState()
        : curLine(0), vsyncCnt(0), vsyncState(false), oddFrame(false),
          producerLastLineNum(-2), producerPrvFrameWasOdd(false),
          valid(false)
      {
      }
    };
    // ----------------
    // ----------------
    VideoDisplay()
      : frameSequenceNumber(0ULL)
    {
    }
    virtual ~VideoDisplay();
    /*!
     * Monotonic count of completed emulated video frames. This is used by
     * the host-side paused frame-advance control; it does not affect target
     * timing or emulated memory.
     */
    inline uint64_t getFrameSequenceNumber() const
    {
      return frameSequenceNumber.load(std::memory_order_relaxed);
    }
    /*!
     * Set color correction and other display parameters
     * (see 'struct DisplayParameters' above for more information).
     */
    virtual void setDisplayParameters(const DisplayParameters& dp) = 0;
    virtual const DisplayParameters& getDisplayParameters() const = 0;
    /*!
     * Draw next line of display.
     * 'buf' defines a line of 768 pixels, as 48 groups of 16 pixels each,
     * in the following format: the first byte defines the number of
     * additional bytes that encode the 16 pixels to be displayed. The data
     * length also determines the pixel format, and can have the following
     * values:
     *   0x01: one 8-bit color index (pixel width = 16)
     *   0x02: two 8-bit color indices (pixel width = 8)
     *   0x03: two 8-bit color indices for background (bit value = 0) and
     *         foreground (bit value = 1) color, followed by a 8-bit bitmap
     *         (msb first, pixel width = 2)
     *   0x04: four 8-bit color indices (pixel width = 4)
     *   0x06: similar to 0x03, but there are two sets of colors/bitmap
     *         (c0a, c1a, bitmap_a, c0b, c1b, bitmap_b) and the pixel width
     *         is 1
     *   0x08: eight 8-bit color indices (pixel width = 2)
     * The buffer contains 'nBytes' (in the range of 96 to 432) bytes of data.
     */
    virtual void drawLine(const uint8_t *buf, size_t nBytes) = 0;
    /*!
     * Should be called at the beginning (newState = true) and end
     * (newState = false) of VSYNC. 'currentSlot_' is the position within
     * the current line (0 to 56).
     */
    virtual void vsyncStateChange(bool newState, unsigned int currentSlot_) = 0;
    /*!
     * Save/restore host-side video synchronization state used by paused
     * rewind. Displays that do not need or support this can return false.
     *
     * If resetOutput is true, restoreRewindState() must also discard any
     * queued/previously buffered host frames before new line data is accepted.
     */
    // Enable complete-frame mirrors for Enterprise mounted disk image rewind.
    virtual void setRewindFrameCaptureEnabled(bool enabled) { (void) enabled; }
    virtual bool getRewindState(RewindState& state) const;
    virtual bool restoreRewindState(const RewindState& state,
                                    bool resetOutput);
    /*!
     * If enabled, limit the number of frames displayed per second to a
     * maximum of 50.
     */
    virtual void limitFrameRate(bool isEnabled);
  };

}       // namespace Ep128Emu

#endif  // EP128EMU_DISPLAY_HPP

