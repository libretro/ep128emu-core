


#ifndef EP128EMU_WINPERF_METRICS_HPP
#define EP128EMU_WINPERF_METRICS_HPP
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

// Win7 x86 callback code cannot tolerate library-level hidden atomic locks.
static_assert(ATOMIC_INT_LOCK_FREE == 2,
              "Windows audio metrics requires lock-free 32-bit counters");

namespace Ep128Emu {
class WinPerfAudioMetrics {
  std::atomic<uint32_t> sendCalls_;
  std::atomic<uint32_t> sendFrames_;
  std::atomic<uint32_t> sendUsBuckets_[6];
  std::atomic<uint32_t> callbackCalls_;
  std::atomic<uint32_t> callbackFrames_;
  std::atomic<uint32_t> callbackSilenceFrames_;
  std::atomic<uint32_t> callbackDriverUnderruns_;
  std::atomic<uint32_t> producerWaitCalls_;
  std::atomic<uint32_t> producerWaitTimeouts_;
  std::atomic<uint32_t> producerWaitUsBuckets_[6];
  std::atomic<uint32_t> blockingWriteCalls_;
  std::atomic<uint32_t> droppedFrames_;
  std::atomic<uint32_t> blockingWriteUsBuckets_[6];
  static size_t bucket(uint32_t us) {
    if (us < 1000U) return 0;
    if (us < 2000U) return 1;
    if (us < 5000U) return 2;
    if (us < 10000U) return 3;
    if (us < 50000U) return 4;
    return 5;
  }
  static void observeBucket(std::atomic<uint32_t> (&b)[6], uint32_t us) {
    b[bucket(us)].fetch_add(1U, std::memory_order_relaxed);
  }
  static std::string row(const char *name,
                         const std::atomic<uint32_t> (&b)[6]) {
    char s[200];
    std::snprintf(s,sizeof(s),"%s_us_lt1ms=%u 1to2ms=%u 2to5ms=%u 5to10ms=%u 10to50ms=%u ge50ms=%u",
                  name, unsigned(b[0].load()), unsigned(b[1].load()),
                  unsigned(b[2].load()), unsigned(b[3].load()),
                  unsigned(b[4].load()), unsigned(b[5].load()));
    return std::string(s);
  }
public:
  WinPerfAudioMetrics()
    : sendCalls_(0), sendFrames_(0), callbackCalls_(0), callbackFrames_(0),
      callbackSilenceFrames_(0), callbackDriverUnderruns_(0),
      producerWaitCalls_(0), producerWaitTimeouts_(0), blockingWriteCalls_(0), droppedFrames_(0) {
    for (unsigned i=0;i<6;i++) {
      sendUsBuckets_[i].store(0U);
      producerWaitUsBuckets_[i].store(0U);
      blockingWriteUsBuckets_[i].store(0U);
    }
  }
  void onSend(uint32_t frames, uint32_t us) {
    sendCalls_.fetch_add(1U,std::memory_order_relaxed);
    sendFrames_.fetch_add(frames,std::memory_order_relaxed);
    observeBucket(sendUsBuckets_,us);
  }
  void onCallback(uint32_t frames,uint32_t silence,bool deviceUnderrun) {
    callbackCalls_.fetch_add(1U,std::memory_order_relaxed);
    callbackFrames_.fetch_add(frames,std::memory_order_relaxed);
    callbackSilenceFrames_.fetch_add(silence,std::memory_order_relaxed);
    if(deviceUnderrun)
      callbackDriverUnderruns_.fetch_add(1U,std::memory_order_relaxed);
  }
  void onProducerWait(uint32_t us,bool timedOut) {
    producerWaitCalls_.fetch_add(1U,std::memory_order_relaxed);
    if(timedOut)producerWaitTimeouts_.fetch_add(1U,std::memory_order_relaxed);
    observeBucket(producerWaitUsBuckets_,us);
  }
  void onBlockingWrite(uint32_t us) {
    blockingWriteCalls_.fetch_add(1U,std::memory_order_relaxed);
    observeBucket(blockingWriteUsBuckets_,us);
  }
  void onDroppedFrames(uint32_t n) {
    droppedFrames_.fetch_add(n,std::memory_order_relaxed);
  }
  std::string headline(const char *profile) const {
    char s[320];
    std::snprintf(s,sizeof(s),
      "target=%s audio_send_calls=%u produced_frames=%u callbacks=%u played_frames=%u silence_frames=%u driver_underruns=%u producer_wait_calls=%u wait_timeouts=%u blocking_writes=%u dropped_frames=%u",
      profile,unsigned(sendCalls_.load()),unsigned(sendFrames_.load()),
      unsigned(callbackCalls_.load()),unsigned(callbackFrames_.load()),
      unsigned(callbackSilenceFrames_.load()),
      unsigned(callbackDriverUnderruns_.load()),
      unsigned(producerWaitCalls_.load()),
      unsigned(producerWaitTimeouts_.load()),
      unsigned(blockingWriteCalls_.load()),unsigned(droppedFrames_.load()));
    return std::string(s);
  }
  std::string sendHistogram() const {return row("send",sendUsBuckets_);}
  std::string producerWaitHistogram() const {
    return row("producer_wait",producerWaitUsBuckets_);
  }
  std::string blockingWriteHistogram() const {
    return row("blocking_write",blockingWriteUsBuckets_);
  }
};
} // Ep128Emu
#endif // EP128EMU_WINPERF_METRICS_HPP
