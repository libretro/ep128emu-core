
// ep128emu -- portable Enterprise 128 emulator
// Copyright (C) 2003-2017 Istvan Varga <istvanv@users.sourceforge.net>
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

#ifndef EP128EMU_SOUNDIO_HPP
#define EP128EMU_SOUNDIO_HPP

#include "ep128emu.hpp"
#include "system.hpp"

#ifndef EXCLUDE_SOUND_LIBS
#  include <sndfile.h>
#endif
#ifndef EP128EMU_LIBRETRO_CORE
#  include <portaudio.h>
#endif
#ifdef ENABLE_MIDI_PORT
#  include <portmidi.h>
#  include <porttime.h>
#endif
#include <vector>
#include <atomic>
#if defined(WIN32) && defined(EP128EMU_WINPACING) && !defined(USING_OLD_PORTAUDIO_API)
#  include "audiofifo.hpp"
#endif
#if defined(WIN32) && defined(EP128EMU_WINPERF_PROFILE)
#  include "winperf_metrics.hpp"
#endif

namespace Ep128Emu {

  class AudioOutput {
   private:
    std::string outputFileName;
#ifndef EXCLUDE_SOUND_LIBS
    class MP3WriterThread;
    SNDFILE *soundFile;
    MP3WriterThread *mp3Writer;
#endif
    void closeOutputFile_();
    void openOutputFile_();
   protected:
    int     deviceNumber;
    float   sampleRate;
    float   totalLatency;
    int     nPeriodsHW;
    int     nPeriodsSW;
   public:
    AudioOutput();
    virtual ~AudioOutput();
    /*!
     * Set audio output parameters (changing these settings implies
     * restarting the audio output stream if it is already open).
     */
    void setParameters(int deviceNumber_, float sampleRate_,
                       float totalLatency_ = 0.1f,
                       int nPeriodsHW_ = 4, int nPeriodsSW_ = 4);
    inline float getSampleRate() const
    {
      return this->sampleRate;
    }
    /*!
     * Write sound output to the specified file name, closing any
     * previously opened file with a different name.
     * If the name is an empty string, no file is written.
     */
    void setOutputFile(const std::string& fileName);
    /*!
     * Write 'nFrames' interleaved stereo sample frames from 'buf'
     * (in 16 bit signed PCM format) to the audio output device and file.
     */
    virtual void sendAudioData(const int16_t *buf, size_t nFrames);
#ifdef EP128EMU_LIBRETRO_CORE
    // Frontend owns the stereo output buffer; no native audio device.
    virtual void forwardAudioData(int16_t *buf_out, size_t* nFrames, int expectedFrames) = 0;
#endif
    // Called by the VM thread at emulation Pause/Resume boundaries. The
    // default implementation does not affect recorded PCM output.
    virtual void setEmulationPaused(bool paused);
    /*!
     * Close the audio device.
     */
    virtual void closeDevice();
    /*!
     * Returns an array of the available audio device names,
     * indexed by the device number (starting from zero).
     */
    virtual std::vector< std::string > getDeviceList();
   protected:
    virtual void openDevice();
  };

#ifndef EP128EMU_LIBRETRO_CORE
  class AudioOutput_PortAudio : public AudioOutput {
   private:
    struct Buffer {
      ThreadLock  paLock;
      ThreadLock  epLock;
      std::vector< int16_t >    audioData;
      size_t      writePos;
      Buffer()
        : paLock(true), epLock(false), writePos(0)
      {
      }
      ~Buffer()
      {
      }
    };
    bool          paInitialized;
    bool          disableRingBuffer;
    bool          usingBlockingInterface;
#ifdef WIN32
    bool          emulationPaused;
#endif
    unsigned int  paLockTimeout;
    std::vector< Buffer >   buffers;
    size_t        writeBufIndex;
    size_t        readBufIndex;
    PaStream      *paStream;
    long          latencyFramesHW;
    Timer         timer_;
    double        nextTime;
    ThreadLock    closeDeviceLock;
#if defined(WIN32) && defined(EP128EMU_WINPACING) && !defined(USING_OLD_PORTAUDIO_API)
    // Set before starting the stream, cleared only after callback termination.
    bool          usingWinAudioFIFO;
    AudioFIFO     winAudioFIFO;
    uint32_t      winTargetFrames;
    uint32_t      winPeriodFrames;
    bool tryOpenWinAudioFIFO(int device);
#endif
#if defined(WIN32) && defined(EP128EMU_WINPERF_PROFILE)
    WinPerfAudioMetrics winPerfMetrics;
#endif
#ifdef __APPLE__
    bool          usingMacAudioRing;
    std::vector< int16_t > macAudioRing;
    size_t        macAudioRingCapacityFrames;
    size_t        macAudioRingStartThresholdFrames;
    std::atomic<unsigned long long> macAudioWriteFrame;
    std::atomic<unsigned long long> macAudioReadFrame;
    std::atomic<bool> macAudioRingStarted;
#endif
#ifndef USING_OLD_PORTAUDIO_API
    static int portAudioCallback(const void *input, void *output,
                                 unsigned long frameCount,
                                 const PaStreamCallbackTimeInfo *timeInfo,
                                 PaStreamCallbackFlags statusFlags,
                                 void *userData);
#else
    static int portAudioCallback(void *input, void *output,
                                 unsigned long frameCount,
                                 PaTimestamp outTime, void *userData);
#endif
   public:
    AudioOutput_PortAudio();
    virtual ~AudioOutput_PortAudio();
    virtual void sendAudioData(const int16_t *buf, size_t nFrames);
    virtual void setEmulationPaused(bool paused);
    virtual void closeDevice();
    virtual std::vector< std::string > getDeviceList();
#if defined(WIN32) && defined(EP128EMU_WINPERF_PROFILE)
    // GUI reads after VMThread joins, never from a PortAudio callback.
    std::string getWinPerfSummary(unsigned kind) const;
#endif
   protected:
    virtual void openDevice();
  };

#endif

  // --------------------------------------------------------------------------

#ifdef ENABLE_MIDI_PORT
  class VirtualMachine;

  class MIDIPort {
   protected:
    VirtualMachine& vm;
    Ep128Emu::Mutex portMidiStreamMutex;
    PortMidiStream  *portMidiInStream;
    PortMidiStream  *portMidiOutStream;
    int     portMidiDevNum;
    bool    portMidiSystemMessages;
    // --------
    static void portTimeInCallback(PtTimestamp timestamp, void *userData);
    static void portTimeOutCallback(PtTimestamp timestamp, void *userData);
   public:
    MIDIPort(VirtualMachine& vm_);
    virtual ~MIDIPort();
    virtual std::vector< std::string > getDeviceList();
    virtual void openDevice(int n, bool allowSystemMessages = false);
  };
#endif

}       // namespace Ep128Emu

#endif  // EP128EMU_SOUNDIO_HPP

