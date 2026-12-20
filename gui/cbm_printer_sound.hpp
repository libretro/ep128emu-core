#ifndef EP128EMU_CBM_PRINTER_SOUND_HPP
#define EP128EMU_CBM_PRINTER_SOUND_HPP
#include <stdint.h>
#include <stddef.h>
#include <vector>
#include "cbm_printer_sound_samples.hpp"
#include "cbm_printer_motion.hpp"

// Host-only recorded dot-matrix effect. No guest timing or audio path.
namespace CbmPrinterSound {
enum Action { None, Start, Stop, Replace };
enum Motion { Still, Print, Return };
inline Motion desiredMotion(size_t travel,bool returned,bool hasReturn){return returned&&hasReturn?Return:travel?Print:Still;}
inline Action motionAction(bool allowed,Motion requested,Motion active,bool playing){
  if(!allowed)return playing?Stop:None;
  if(requested==Still)return None;
  return !playing?Start:requested!=active?Replace:None;
}
inline Action action(bool allowed, bool newBytes, bool playing) {
  if (!allowed) return playing ? Stop : None;
  return newBytes && !playing ? Start : None;
}
inline void put16(std::vector<unsigned char>& b, uint16_t n) {
  b.push_back(static_cast<unsigned char>(n));
  b.push_back(static_cast<unsigned char>(n >> 8));
}
inline void put32(std::vector<unsigned char>& b, uint32_t n) {
  put16(b, uint16_t(n)); put16(b, uint16_t(n >> 16));
}
inline void tag(std::vector<unsigned char>& b, const char* s) {
  for (int i=0;i<4;++i) b.push_back(static_cast<unsigned char>(s[i]));
}
// One full 50 ms real reference fragment per printable head advance,
// with bounded 150 ms maximum, no pending playback queue.
enum { BurstCount=3 };
inline unsigned burstIndex(size_t ink){return ink>=3?2:ink==2?1:0;}
inline unsigned burstFrames(unsigned burst){return (burst%3+1)*1200;}
inline unsigned nextClip(unsigned clip) { return (clip+1U)%ClipCount; }
// Optional owner-provided private sample pack: three contiguous 50 ms
// signed PCM clips at SampleRate, little-endian. No public asset embedded.
enum { ReferenceFrames=1200, ReferenceBytes=ClipCount*ReferenceFrames*2 };
inline std::vector<unsigned char> wav(unsigned clip=0,unsigned burst=2,
                                      const unsigned char* reference=0,size_t referenceSize=0) {
  const unsigned rate=SampleRate, samples=burstFrames(burst);
  clip%=ClipCount;
  std::vector<unsigned char> b; b.reserve(44+samples*2);
  tag(b,"RIFF"); put32(b,36+samples*2); tag(b,"WAVE");
  tag(b,"fmt "); put32(b,16); put16(b,1); put16(b,1);
  put32(b,rate); put32(b,rate*2); put16(b,2); put16(b,16);
  tag(b,"data"); put32(b,samples*2);
  for(unsigned i=0;i<samples;++i){
    const unsigned start=720; // avoid inherited 6 ms attack
    const unsigned within=i%ReferenceFrames;
    const unsigned sourceClip=(clip+i/ReferenceFrames)%ClipCount;
    unsigned fade=within<48?within:48;
    if(ReferenceFrames-1-within<fade)fade=ReferenceFrames-1-within;
    int sample=int(recordedSamples[sourceClip][start+within]);
    if(reference&&referenceSize==ReferenceBytes){
      const size_t j=(sourceClip*ReferenceFrames+within)*2;
      sample=int(reference[j])+(int(reference[j+1])<<8);
      if(sample>=32768)sample-=65536;
    }
    const int value=sample*int(fade)/48;
    put16(b,static_cast<uint16_t>(value));
  }
  return b;
}
// Private v2 recording: continuous 420 ms print segment and 300 ms
// carriage return, in that order. No internal joins or repeated attacks.
enum { ContinuousPrintFrames=10080, ContinuousReturnFrames=7200,
       ReferenceV2Bytes=(ContinuousPrintFrames+ContinuousReturnFrames)*2 };
inline unsigned continuousFrames(unsigned burst){return burst%3==0?1920:burst%3==1?3600:7200;}
inline std::vector<unsigned char> continuousWav(unsigned clip,unsigned burst,
    const unsigned char* reference,size_t size,bool returning=false){
  if(!reference||size!=ReferenceV2Bytes)return returning?std::vector<unsigned char>():wav(clip,burst,reference,size);
  const unsigned frames=returning?ContinuousReturnFrames:continuousFrames(burst);
  const unsigned offset=returning?ContinuousPrintFrames:(clip%ClipCount)*1440;
  std::vector<unsigned char> b;b.reserve(44+frames*2);
  tag(b,"RIFF");put32(b,36+frames*2);tag(b,"WAVE");
  tag(b,"fmt ");put32(b,16);put16(b,1);put16(b,1);
  put32(b,SampleRate);put32(b,SampleRate*2);put16(b,2);put16(b,16);
  tag(b,"data");put32(b,frames*2);
  for(unsigned i=0;i<frames;++i){
    const size_t j=(offset+i)*2;
    int sample=int(reference[j])+(int(reference[j+1])<<8);
    if(sample>=32768)sample-=65536;
    unsigned fade=i<96?i:96;
    if(frames-1-i<fade)fade=frames-1-i;
    put16(b,static_cast<uint16_t>(sample*int(fade)/96));
  }
  return b;
}

// Lengthen only the steady motor portion of the recorded return, preserving
// its onset and tail. The inserted middle is crossfaded at both splice
// boundaries; this is a duration approximation, not a new field recording.
enum { ExtendedReturnFrames=10800 };
inline int returnSample(const unsigned char* reference,unsigned i){
  const size_t j=(ContinuousPrintFrames+i)*2;
  int v=int(reference[j])+(int(reference[j+1])<<8);
  return v>=32768?v-65536:v;
}
inline std::vector<unsigned char> extendedReturnWav(const unsigned char* ref,size_t size,unsigned variant=2){
  if(!ref||size!=ReferenceV2Bytes)return std::vector<unsigned char>();
  if(!variant)return continuousWav(0,0,ref,size,true);
  const unsigned extra=variant==1?1800:3600, frames=ContinuousReturnFrames+extra, splice=3600, repeatStart=1800, blend=240;
  std::vector<unsigned char> b;b.reserve(44+frames*2);
  tag(b,"RIFF");put32(b,36+frames*2);tag(b,"WAVE");
  tag(b,"fmt ");put32(b,16);put16(b,1);put16(b,1);
  put32(b,SampleRate);put32(b,SampleRate*2);put16(b,2);put16(b,16);
  tag(b,"data");put32(b,frames*2);
  for(unsigned i=0;i<frames;++i){
    int sample;
    if(i<splice)sample=returnSample(ref,i);
    else if(i<splice+extra){
      const unsigned j=i-splice;
      // Repeat a steady interior segment (1800 frames), twice.
      const unsigned k=j%1800;
      sample=returnSample(ref,repeatStart+k);
      if(k<blend)sample=(returnSample(ref,splice+k)*int(blend-k)+sample*int(k))/int(blend);
      if(j>=extra-blend){
        const unsigned f=j-(extra-blend);
        sample=(sample*int(blend-f)+returnSample(ref,splice-blend+f)*int(f))/int(blend);
      }
    }else sample=returnSample(ref,i-extra);
    unsigned fade=i<96?i:96;if(frames-1-i<fade)fade=frames-1-i;
    put16(b,static_cast<uint16_t>(sample*int(fade)/96));
  }
  return b;
}

}
#endif
