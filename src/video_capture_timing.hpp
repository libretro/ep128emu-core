#ifndef EP128EMU_VIDEO_CAPTURE_TIMING_HPP
#define EP128EMU_VIDEO_CAPTURE_TIMING_HPP

#include <cstddef>

namespace Ep128Emu {
  // Capture PTS is the number of AVI frames actually written divided by
  // the encoder's effective FPS (which can differ from the requested FPS).
  // Neither wall-clock time nor host display frames represent MP4 duration.
  inline double recordedVideoSeconds(size_t framesWritten, int frameRate)
  {
    return (frameRate > 0 ?
            double(framesWritten) / double(frameRate) : 0.0);
  }
}
#endif
