// Adapted from Kroy 01 (host pacing), original supplied patch.
// Single-producer/single-consumer stereo PCM queue. C++11.
#ifndef EP128EMU_AUDIOFIFO_HPP
#define EP128EMU_AUDIOFIFO_HPP
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>
#include <stdexcept>
namespace Ep128Emu {
class AudioFIFO {
  std::vector<int16_t> data;
  uint32_t mask;
  std::atomic<uint32_t> readIndex;
  char readPadding[64 - sizeof(std::atomic<uint32_t>)];
  std::atomic<uint32_t> writeIndex;
 public:
  AudioFIFO() : mask(0), readIndex(0), writeIndex(0) {}
  // Configure/reset only while both endpoints are stopped.
  void reset(uint32_t capacity, uint32_t initialIndex = 0) {
    if (capacity < 2 || capacity > 1048576 || (capacity & (capacity - 1)))
      throw std::invalid_argument("invalid audio FIFO capacity");
    data.assign(size_t(capacity) * 2, 0);
    mask = capacity - 1;
    readIndex.store(initialIndex, std::memory_order_relaxed);
    writeIndex.store(initialIndex, std::memory_order_relaxed);
  }
  // Only while the producer and callback are both stopped. No allocation
  // on Pause/Resume; prefill with silence, never stale playback.
  void prefillSilence(uint32_t frames) {
    if (data.empty() || frames > mask + 1)
      throw std::invalid_argument("invalid audio FIFO prefill");
    std::fill(data.begin(), data.end(), int16_t(0));
    readIndex.store(0, std::memory_order_relaxed);
    writeIndex.store(frames, std::memory_order_relaxed);
  }
  uint32_t queuedByProducer() const {
    return writeIndex.load(std::memory_order_relaxed)
         - readIndex.load(std::memory_order_acquire);
  }
  uint32_t write(const int16_t *src, uint32_t frames) {
    uint32_t w = writeIndex.load(std::memory_order_relaxed);
    uint32_t free = mask + 1 - (w - readIndex.load(std::memory_order_acquire));
    if (frames > free) frames = free;
    uint32_t first = mask + 1 - (w & mask);
    if (first > frames) first = frames;
    if (first) std::memcpy(&data[size_t(w & mask) * 2], src, size_t(first) * 4);
    if (frames > first)
      std::memcpy(&data[0], src + size_t(first) * 2, size_t(frames-first) * 4);
    writeIndex.store(w + frames, std::memory_order_release);
    return frames;
  }
  uint32_t read(int16_t *dst, uint32_t frames) {
    uint32_t r = readIndex.load(std::memory_order_relaxed);
    uint32_t available = writeIndex.load(std::memory_order_acquire) - r;
    if (frames > available) frames = available;
    uint32_t first = mask + 1 - (r & mask);
    if (first > frames) first = frames;
    if (first) std::memcpy(dst, &data[size_t(r & mask) * 2], size_t(first) * 4);
    if (frames > first)
      std::memcpy(dst + size_t(first) * 2, &data[0], size_t(frames-first) * 4);
    readIndex.store(r + frames, std::memory_order_release);
    return frames;
  }
};
static_assert(ATOMIC_INT_LOCK_FREE == 2, "audio callback requires lock-free counters");
}
#endif
