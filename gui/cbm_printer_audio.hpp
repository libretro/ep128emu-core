#ifndef EP128EMU_CBM_PRINTER_AUDIO_HPP
#define EP128EMU_CBM_PRINTER_AUDIO_HPP
#include "cbm_printer_sound.hpp"
#include <portaudio.h>
#include <algorithm>
#include <cstring>
#include <vector>

namespace CbmPrinterSound {
// GUI-owned auxiliary output. The guest audio stream and its FIFO are untouched.
// A finite callback owns its cursor only between Start and Stop/Abort/Close.
// All sample storage is immutable until the callback has stopped.
class AudioPlayer {
  enum { PrintClips=ClipCount*BurstCount, TotalClips=PrintClips+3 };
  PaStream* stream_=nullptr;
  bool initialized_=false, hasReturn_=false;
  unsigned rate_=0, channels_=0, nextClip_=0;
  std::vector<int16_t> clips_[TotalClips];
  const std::vector<int16_t>* active_=nullptr;
  size_t cursor_=0;
  MechanicalScheduler mechanics_;
  MechanicalKind pacedKind_=Quiet;
  static int callback(const void*,void* output,unsigned long frames,
      const PaStreamCallbackTimeInfo*,PaStreamCallbackFlags,void* context){
    AudioPlayer& p=*static_cast<AudioPlayer*>(context);
    int16_t* out=static_cast<int16_t*>(output);
    const auto& clip=*p.active_;
    const size_t count=std::min(size_t(frames),clip.size()-p.cursor_);
    for(size_t i=0;i<count;++i){const int16_t v=clip[p.cursor_++];for(unsigned c=0;c<p.channels_;++c)*out++=v;}
    std::fill(out,out+(size_t(frames)-count)*p.channels_,int16_t(0));
    return p.cursor_==clip.size()?paComplete:paContinue;
  }
  static int sample(const std::vector<unsigned char>& wav,size_t n){
    const int v=int(wav[44+n*2])+(int(wav[45+n*2])<<8);return v>=32768?v-65536:v;
  }
  void makeClip(unsigned index,const std::vector<unsigned char>& wav){
    if(wav.size()<46)return;
    const size_t count=(wav.size()-44)/2;
    const size_t frames=(count*size_t(rate_)+SampleRate-1)/SampleRate;
    auto& out=clips_[index];out.resize(frames);
    for(size_t i=0;i<frames;++i){
      const size_t pos=i*size_t(SampleRate),n=pos/rate_,f=pos%rate_;
      const int a=sample(wav,std::min(n,count-1)),b=sample(wav,std::min(n+1,count-1));
      const int64_t v=(int64_t(a)*int64_t(rate_-f)+int64_t(b)*int64_t(f))/rate_;
      out[i]=static_cast<int16_t>(v*45/100);
    }
  }
  bool stopPlayback(){
    if(!stream_||!active_)return true;
    const PaError stopped=Pa_IsStreamStopped(stream_);
    if(stopped<0)return false;
    if(!stopped){
      const PaError playing=Pa_IsStreamActive(stream_);
      if(playing<0)return false;
      const PaError result=playing?Pa_AbortStream(stream_):Pa_StopStream(stream_);
      if(result!=paNoError&&result!=paStreamIsStopped)return false;
    }
    active_=nullptr;cursor_=0;return true;
  }
  bool play(unsigned index){
    if(!stream_||clips_[index].empty()||!stopPlayback())return false;
    active_=&clips_[index];cursor_=0;
    return Pa_StartStream(stream_)==paNoError;
  }
public:
  AudioPlayer()=default;
  AudioPlayer(const AudioPlayer&)=delete;
  AudioPlayer& operator=(const AudioPlayer&)=delete;
  ~AudioPlayer(){close();}
  bool ready()const{return stream_!=nullptr;}
  void close(){
    if(stream_){(void)stopPlayback();(void)Pa_CloseStream(stream_);stream_=nullptr;}
    active_=nullptr;cursor_=0;mechanics_.clear();pacedKind_=Quiet;
    if(initialized_){(void)Pa_Terminate();initialized_=false;}
    for(auto& c:clips_)std::vector<int16_t>().swap(c);
    rate_=channels_=nextClip_=0;hasReturn_=false;
  }
  bool prepare(const unsigned char* reference=nullptr,size_t size=0){
    if(ready())return true;
    if(Pa_Initialize()!=paNoError)return false;
    initialized_=true;
    try{
      const PaDeviceIndex device=Pa_GetDefaultOutputDevice();
      const PaDeviceInfo* info=device==paNoDevice?nullptr:Pa_GetDeviceInfo(device);
      if(!info||info->maxOutputChannels<1||!(info->defaultSampleRate>=8000&&info->defaultSampleRate<=192000)){close();return false;}
      rate_=static_cast<unsigned>(info->defaultSampleRate+0.5);
      PaStreamParameters params={};params.device=device;params.sampleFormat=paInt16;
      params.suggestedLatency=info->defaultLowOutputLatency;
      channels_=info->maxOutputChannels>=2?2:1;params.channelCount=int(channels_);
      if(Pa_IsFormatSupported(nullptr,&params,rate_)!=paFormatIsSupported){channels_=1;params.channelCount=1;}
      if(Pa_IsFormatSupported(nullptr,&params,rate_)!=paFormatIsSupported){close();return false;}
      for(unsigned i=0;i<PrintClips;++i)makeClip(i,continuousWav(i/BurstCount,i%BurstCount,reference,size));
      hasReturn_=reference&&size==ReferenceV2Bytes;
      if(hasReturn_)for(unsigned i=0;i<3;++i)makeClip(PrintClips+i,extendedReturnWav(reference,size,i));
      PaStream* opened=nullptr;
      if(Pa_OpenStream(&opened,nullptr,&params,rate_,paFramesPerBufferUnspecified,paNoFlag,&callback,this)!=paNoError){close();return false;}
      stream_=opened;return true;
    }catch(...){close();return false;}
  }
  bool update(bool allowed,const MotionBatch* batch,double now,size_t* shown=nullptr){
    if(!ready())return false;
    if(!allowed){mechanics_.clear();pacedKind_=Quiet;if(!stopPlayback())close();return false;}
    // For timed Epson jobs the host clock owns the actual print/return
    // transitions. Play the corresponding recorded sample promptly, with
    // no cosmetic delayed return queue and no control of the visible ink.
    if(batch&&batch->paced()){
      mechanics_.clear();
      const PaError playing=Pa_IsStreamActive(stream_);
      if(playing<0){close();return false;}
      if(!batch->size()){if(!playing)pacedKind_=Quiet;return playing!=0;}
      const MotionRun& run=(*batch)[batch->size()-1];
      if(run.kind==Returning&&!hasReturn_){
        pacedKind_=Quiet;if(!stopPlayback())close();return false;
      }
      if(run.kind==Quiet)return playing!=0;
      if(playing&&pacedKind_==run.kind)return true;
      const unsigned index=run.kind==Returning?PrintClips+returnVariant(run.amount):nextClip_*BurstCount+burstIndex(run.amount);
      if(!play(index)){close();return false;}
      pacedKind_=run.kind;
      if(run.kind==Printing)nextClip_=nextClip(nextClip_);
      return true;
    }
    if(pacedKind_!=Quiet){pacedKind_=Quiet;if(!stopPlayback()){close();return false;}}
    if((!batch||!batch->size())&&!mechanics_.busy())return false;
    if(mechanics_.interruptReturn(batch)&&!stopPlayback()){close();return false;}
    const PaError playing=Pa_IsStreamActive(stream_);
    if(playing<0){close();return false;}
    const MotionRun run=mechanics_.next(true,batch,hasReturn_,playing!=0,now,shown);
    if(run.kind!=Quiet){
      const unsigned index=run.kind==Returning?PrintClips+returnVariant(run.amount):nextClip_*BurstCount+burstIndex(run.amount);
      if(!play(index)){close();return false;}
      mechanics_.started(run.kind,now,double(clips_[index].size())/rate_,run.markEnd,shown?*shown:0);
      if(run.kind==Printing)nextClip_=nextClip(nextClip_);
    }
    return mechanics_.busy();
  }
};
}
#endif
