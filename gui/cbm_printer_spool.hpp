#ifndef EP128EMU_CBM_PRINTER_SPOOL_HPP
#define EP128EMU_CBM_PRINTER_SPOOL_HPP
#include <string>
#include <vector>
#include <stdexcept>
#include <stdint.h>
#include "cbm_printer_paper.hpp"
#include "cbm_printer_motion.hpp"
class CbmPrinterSpool {
public:
  struct ModeEvent {
    size_t recordOffset;
    int mode;
    ModeEvent(size_t offset,int m):recordOffset(offset),mode(m){}
  };
private:
  std::string bytes_;
  std::vector<uint16_t> records_, staging_;
  uint64_t overflow_, overflowBase_, revision_;
  int initialMode_, mode_;
  PrinterPreview::EscpModel escpModel_=PrinterPreview::ESCP_COMPATIBLE;
  bool escpAuto_=false;
  unsigned escpAutoEvidence_=0;
  size_t escpDetectCursor_=0;
  PrinterPreview::Paper escpDetect_[3]={
    PrinterPreview::Paper(PrinterPreview::ESCP,false,false,true),
    PrinterPreview::Paper(PrinterPreview::ESCP,false,false,true),
    PrinterPreview::Paper(PrinterPreview::ESCP,false,false,true)};
  void resetEscpDetector(){
    escpDetectCursor_=0;escpAutoEvidence_=0;
    for(unsigned i=0;i<3;++i){
      escpDetect_[i]=PrinterPreview::Paper(PrinterPreview::ESCP,false,false,true);
      escpDetect_[i].setEscpModel(static_cast<PrinterPreview::EscpModel>(i+1));
    }
  }
  void detectEscp(){
    if(!escpAuto_)return;
    while(escpDetectCursor_<records_.size()){
      const auto record=records_[escpDetectCursor_++];
      for(unsigned i=0;i<3;++i){
        escpDetect_[i].addressed(record);
        if(escpDetect_[i].escpDialectEvidence())escpAutoEvidence_|=1U<<i;
      }
    }
    const auto model=overflow()!=0?PrinterPreview::ESCP_COMPATIBLE:escpAutoEvidence_==1?PrinterPreview::ESCP_FX9:
       escpAutoEvidence_==2?PrinterPreview::ESCP_LQ24:
       escpAutoEvidence_==4?PrinterPreview::ESCP_EP80:PrinterPreview::ESCP_COMPATIBLE;
    if(model!=escpModel_){
      const size_t consumed=clockRecord_;
      escpModel_=model;++revision_;activityValid_=activityAllowed_=false;
      // Reinterpret only the already played prefix silently; newly arrived
      // characters remain in the mechanical/audio queue.
      if(parallelPaced_){
        resetParallelClock(false);
        while(clockRecord_<consumed)parallelClock_.addressed(records_[clockRecord_++]);
        clockPages_=parallelClock_.pages();previewLimit_=parallelClock_.inkCount();
      }
    }
  }
  std::vector<ModeEvent> modeEvents_;
  // Count-only audio interpreter follows the exact same ordered stream.
  PrinterPreview::Paper activity_;
  size_t activityRecord_,activityMode_;
  uint64_t activityRevision_;
  int activityProfile_;
  bool activityValid_,activityAllowed_;
  size_t previewLimit_;
  // Independent host clock: immutable captured records remain available for
  // instant export, while the visible paper advances at mechanical speed.
  PrinterPreview::Paper parallelClock_;
  bool parallelPaced_=false,clockStarted_=false,lastRaster_=false;
  unsigned parallelInches_=11,clockPages_=1;
  size_t clockRecord_=0;
  double clockLast_=0.0,clockCredit_=0.0;
  void resetParallelClock(bool consume) {
    parallelClock_=PrinterPreview::Paper(PrinterPreview::ESCP,false,false,true);
    parallelClock_.setEscpModel(escpModel_);
    parallelClock_.setEscpPaperLength(parallelInches_);
    clockRecord_=0;clockStarted_=lastRaster_=false;clockCredit_=0;
    if(consume)while(clockRecord_<records_.size())parallelClock_.addressed(records_[clockRecord_++]);
    clockPages_=parallelClock_.pages();previewLimit_=parallelPaced_?parallelClock_.inkCount():unlimitedPreview();
  }
public:
  explicit CbmPrinterSpool(bool parallel=false,bool automatic=false):overflow_(0),overflowBase_(0),revision_(0),initialMode_(parallel?6:0),mode_(parallel?6:0),activity_(PrinterPreview::ASCII,false,false,true),activityRecord_(0),activityMode_(0),activityRevision_(0),activityProfile_(parallel?6:0),activityValid_(false),activityAllowed_(false),previewLimit_(size_t(-1)),parallelClock_(PrinterPreview::ESCP,false,false,true){if(parallel&&automatic){escpAuto_=true;resetEscpDetector();}}
  static size_t unlimitedPreview(){return size_t(-1);}
  size_t previewLimit()const{return previewLimit_;}
  bool parallelMechanical()const{return parallelPaced_;}
  unsigned parallelPaperLength()const{return parallelInches_;}
  unsigned parallelVisiblePages()const{return clockPages_;}
  void setParallelMechanical(bool enabled){
    if(initialMode_!=6||parallelPaced_==enabled)return;
    parallelPaced_=enabled;resetParallelClock(enabled); // no replay on toggling
  }
  void setParallelPaperLength(unsigned inches){
    if(initialMode_!=6||(inches!=11&&inches!=12))throw std::runtime_error("Invalid parallel paper length");
    if(inches==parallelInches_)return;
    parallelInches_=inches;if(parallelPaced_)resetParallelClock(true);
  }
  bool advanceParallel(double now,bool allowed,CbmPrinterSound::MotionBatch* motion=0){
    if(motion){motion->clear();motion->setPaced(parallelPaced_);}
    if(!parallelPaced_)return false;
    const size_t oldLimit=previewLimit_;const unsigned oldPages=clockPages_;
    const double elapsed=clockStarted_?std::max(0.0,std::min(0.100,now-clockLast_)):0.0;
    clockLast_=now;clockStarted_=true;
    if(!allowed)return false;
    clockCredit_+=elapsed;
    unsigned work=0;
    while(clockCredit_>=0.0){
      // A character/column is shown only once its scheduled strike completes.
      previewLimit_=parallelClock_.inkCount();clockPages_=parallelClock_.pages();
      if(clockRecord_==records_.size()){clockCredit_=0.0;break;}
      if(work++>=4096){clockCredit_=0.0;break;}
      const int x=parallelClock_.escpXExact(),y=parallelClock_.yExact();
      const unsigned pg=parallelClock_.pages();
      const size_t travel=parallelClock_.travelCount(),ret=parallelClock_.returnDistance(),bell=parallelClock_.bellCount();
      const bool raster=parallelClock_.escpRasterActive();
      const PrinterPreview::Style st=parallelClock_.currentStyle();
      parallelClock_.addressed(records_[clockRecord_++]);
      const size_t moves=parallelClock_.travelCount()-travel,returns=parallelClock_.returnDistance()-ret;
      const bool lq=escpModel_==PrinterPreview::ESCP_LQ24;
      const bool ep80=escpModel_==PrinterPreview::ESCP_EP80;
      const double cps=ep80?100.0:st.nlq?(lq?73.0:45.0):220.0; // 10 cpi specifications
      double cost=0.0;
      if(parallelClock_.bellCount()!=bell){if(motion)motion->bell();cost+=0.30;}
      if(returns){
        // Preview the logical return as a real carriage movement. The
        // bidirectional text profile uses a somewhat faster return than
        // unidirectional graphics, but even ordinary CR has travel time.
        // Rates are approximate; per-model physical measurements are absent.
        cost+=0.045+double(returns)/(lastRaster_||st.unidirectional?9000.0:11000.0);
        if(motion)motion->add(CbmPrinterSound::Returning,returns,parallelClock_.inkCount());
      }
      const double feed=double(parallelClock_.pages()-pg)*parallelInches_*2160.0+parallelClock_.yExact()-y;
      if(feed>0)cost+=std::max(0.016,feed*(ep80?0.200:lq?0.060:0.053)/360.0);
      if(moves){
        const double distance=std::max(6.0,double(parallelClock_.escpXExact()-x)+double(returns)*6.0);
        // Graphics need unidirectional pin passes; approximate at LQ/NLQ
        // travel speed, not bytes/sec. Text uses selected pitch and quality.
        const double speed=(raster?(lq?73.0:45.0):cps)*(st.lowSpeed?0.5:1.0);
        cost+=distance/(216.0*speed)*(st.effect||st.tall?1.5:1.0);
        lastRaster_=raster;
        if(motion)motion->add(CbmPrinterSound::Printing,moves,parallelClock_.inkCount());
      }
      clockCredit_-=cost;
    }
    return oldLimit!=previewLimit_||oldPages!=clockPages_;
  }
  bool setPreviewLimit(size_t n){if(n==previewLimit_)return false;previewLimit_=n;return true;}
  bool presentationReady()const{return activityValid_&&activityAllowed_;}
  size_t interpretedMarks()const{return activity_.inkCount();}
  const std::string& bytes() const { return bytes_; }
  const std::vector<uint16_t>& records() const { return records_; }
  uint64_t overflow() const { return overflow_>=overflowBase_?overflow_-overflowBase_:overflow_; }
  uint64_t revision() const { return revision_; }
  bool hasStaging() const { return !staging_.empty(); }
  int initialMode() const { return initialMode_; }
  int mode() const { return mode_; }
  PrinterPreview::EscpModel escpModel() const { return escpModel_; }
  bool escpAuto()const{return escpAuto_;}
  bool escpAutoConflict()const{return escpAutoEvidence_&&(escpAutoEvidence_&(escpAutoEvidence_-1));}
  int escpSelection()const{return escpAuto_?4:int(escpModel_);}
  void setEscpAuto(){
    if(initialMode_!=6||hasStaging())throw std::runtime_error("Invalid ESC/P auto boundary");
    if(escpAuto_)return;
    escpAuto_=true;resetEscpDetector();++revision_;activityValid_=activityAllowed_=false;
    detectEscp();
    if(parallelPaced_)resetParallelClock(true);
  }
  void setEscpModel(PrinterPreview::EscpModel model) {
    if(initialMode_!=6||hasStaging()||model<PrinterPreview::ESCP_COMPATIBLE||model>PrinterPreview::ESCP_EP80)
      throw std::runtime_error("Invalid ESC/P spool model");
    if(model==escpModel_&&!escpAuto_)return;
    escpAuto_=false;escpModel_=model;++revision_;activityValid_=activityAllowed_=false;
    if(parallelPaced_)resetParallelClock(true);
  }
  const std::vector<ModeEvent>& modeEvents() const { return modeEvents_; }
  // No replay sounds: initial opt-in and transitions from disallowed speed
  // consume the existing prefix silently; only fresh printable head advance in normal speed sounds. Blank cells
  // still move the head; control records alone do not trigger this effect.
  size_t soundActivity(bool enabled,bool allowed,size_t* returned=0,CbmPrinterSound::MotionBatch* batch=0){
    if(batch)batch->clear();
    if(returned)*returned=0;
    if(!enabled){activityValid_=activityAllowed_=false;return 0;}
    const bool first=!activityValid_;
    if(first||activityRevision_!=revision_){
      activityProfile_=initialMode_;
      activity_=PrinterPreview::Paper(activityProfile_>=2&&activityProfile_<=4?PrinterPreview::CBM:PrinterPreview::ASCII,activityProfile_==1,activityProfile_==3,true);
      if(activityProfile_>=5)activity_.selectMode(activityProfile_);
      if(activityProfile_==6)activity_.setEscpModel(escpModel_);
      activityRecord_=activityMode_=0;activityRevision_=revision_;
    }
    const size_t before=activity_.travelCount(),returnsBefore=activity_.returnCount();
    const bool play=!first&&allowed&&activityAllowed_;
    try {
      while(activityRecord_<records_.size()||activityMode_<modeEvents_.size()){
        if(activityMode_<modeEvents_.size()&&modeEvents_[activityMode_].recordOffset==activityRecord_){
          activityProfile_=modeEvents_[activityMode_++].mode;activity_.selectMode(activityProfile_);continue;
        }
        if(activityRecord_>=records_.size())throw std::runtime_error("Invalid sound mode history");
        const bool collect=play&&batch;
        const size_t oldTravel=collect?activity_.travelCount():0, oldDistance=collect?activity_.returnDistance():0, oldInk=collect?activity_.inkCount():0, oldBell=collect?activity_.bellCount():0;
        if(activityProfile_<2||activityProfile_>=4)activity_.addressed(records_[activityRecord_]);
        else activity_.feedManualRecord(records_[activityRecord_]);
        if(collect){
          if(activity_.bellCount()!=oldBell)batch->bell();
          const size_t t=activity_.travelCount()-oldTravel,r=activity_.returnDistance()-oldDistance;
          // Implicit line wrapping returns before the newly emitted glyph.
          const size_t ink=activity_.inkCount();
          if(activity_.lastMotionReturn()){batch->add(CbmPrinterSound::Printing,t,ink);batch->add(CbmPrinterSound::Returning,r,ink);}
          else {batch->add(CbmPrinterSound::Returning,r,oldInk);batch->add(CbmPrinterSound::Printing,t,ink);}
        }
        ++activityRecord_;
      }
    }catch(...){if(batch)batch->clear();activityValid_=activityAllowed_=false;return 0;}
    activityValid_=true;activityAllowed_=allowed;
    if(returned)*returned=play?activity_.returnCount()-returnsBefore:0;
    return play?activity_.travelCount()-before:0;
  }
  // The caller must first drain the VM and validate the old parser boundary.
  void selectMode(int mode) {
    if(mode<0||mode>5||initialMode_==6||hasStaging()) throw std::runtime_error("Invalid printer mode boundary");
    if(mode==mode_) return;
    modeEvents_.push_back(ModeEvent(records_.size(),mode));
    mode_=mode;
  }
  // Reserve both destinations before changing either logical size. A failed
  // allocation leaves all staging records intact and retryable.
  void appendStaging() {
    if(staging_.empty()) return;
    size_t n=0;for(size_t i=0;i<staging_.size();++i)if(!(staging_[i]&0x1000U))++n;
    if(staging_.size()>records_.max_size()-records_.size()||n>bytes_.max_size()-bytes_.size())throw std::length_error("Printer document too large");
    // Geometric growth avoids reallocating the whole document on each drain.
    size_t need=records_.size()+staging_.size();if(need>records_.capacity()){size_t cap=records_.capacity();records_.reserve(cap<=records_.max_size()/2&&cap*2>need?cap*2:need);}
    need=bytes_.size()+n;if(need>bytes_.capacity()){size_t cap=bytes_.capacity();bytes_.reserve(cap<=bytes_.max_size()/2&&cap*2>need?cap*2:need);}
    records_.insert(records_.end(),staging_.begin(),staging_.end());
    for(size_t i=0;i<staging_.size();++i)if(!(staging_[i]&0x1000U))bytes_.push_back(char(staging_[i]&255U));
    staging_.clear();
  }
  // Parallel transport stores bytes as unaddressed records, in its own spool.
  // Caller retains the original input until this transaction succeeds.
  void appendParallel(const std::string& data,uint64_t rejected) {
    if(initialMode_!=6)throw std::runtime_error("Not an ESC/P spool");
    appendStaging();
    if(data.size()>staging_.max_size())throw std::length_error("Printer document too large");
    staging_.reserve(data.size());
    for(unsigned char c:data)staging_.push_back(c);
    // appendStaging has a strong failure guarantee. The caller still owns
    // data; on failure roll back only this newly staged, uncommitted input.
    try{appendStaging();}catch(...){staging_.clear();throw;}
    overflow_=rejected;detectEscp();
  }
  template<class VM> void drain(VM& vm) {
    appendStaging();vm.takeCbmMFTPrinterRecords(staging_,overflow_);appendStaging();
  }
  // Explicit document boundary only. Export must never call this.
  void newPaper() {
    if (!staging_.empty()) throw std::runtime_error("Printer staging not drained");
    bytes_.clear(); records_.clear(); modeEvents_.clear(); initialMode_=mode_; overflowBase_=overflow_; ++revision_; previewLimit_=0;
    if(initialMode_==6){if(escpAuto_){resetEscpDetector();escpModel_=PrinterPreview::ESCP_COMPATIBLE;}if(parallelPaced_)resetParallelClock(false);else previewLimit_=unlimitedPreview();}
    else if(!activityAllowed_)previewLimit_=unlimitedPreview();
  }
};
// One host playback owner for the mutually exclusive physical printer routes.
// Fast Epson presentation is immediate; mechanical mode supplies timed motion.
namespace CbmPrinterSound {
enum PrinterSource { NoPrinter, IecPrinter, ParallelPrinter };
inline PrinterSource selectSource(bool enabled,bool iecOwnsPort,bool iecPrinter,
                           bool parallelCapture,int parallelFormat) {
  if(!enabled)return NoPrinter;
  if(iecOwnsPort)return iecPrinter?IecPrinter:NoPrinter;
  return parallelCapture&&parallelFormat==2?ParallelPrinter:NoPrinter;
}
class PrinterSoundRoute {
  PrinterSource source_;
  uint64_t revision_;
public:
  PrinterSoundRoute():source_(NoPrinter),revision_(0){}
  template<class Update>
  bool tick(CbmPrinterSpool& iec,CbmPrinterSpool& parallel,PrinterSource source,
            bool allowed,Update update,const MotionBatch* paced=0) {
    if(source!=source_){
      // Drop the former mechanism's audio and rebase its interpreter. A
      // newly selected document's historical prefix cannot replay.
      update(false,0,0);
      iec.soundActivity(false,false);
      parallel.soundActivity(false,false);
      source_=source;
      revision_=source==ParallelPrinter?parallel.revision():iec.revision();
    }
    if(!paced)parallel.setPreviewLimit(CbmPrinterSpool::unlimitedPreview());
    MotionBatch motion;
    if(source==ParallelPrinter){
      if(revision_!=parallel.revision()){
        update(false,0,0);revision_=parallel.revision();
      }
      if(paced)update(allowed,paced,0);
      else {parallel.soundActivity(true,allowed,0,&motion);
        update(allowed&&parallel.presentationReady(),&motion,0);}
    }else if(source==IecPrinter){
      iec.soundActivity(true,allowed,0,&motion);
      size_t shown=iec.previewLimit();
      const bool animate=allowed&&iec.presentationReady();
      if(shown==CbmPrinterSpool::unlimitedPreview())shown=iec.interpretedMarks();
      const bool busy=update(animate,&motion,&shown);
      return iec.setPreviewLimit(animate?(busy?shown:iec.interpretedMarks()):
                                CbmPrinterSpool::unlimitedPreview());
    }else{
      update(false,0,0);
    }
    return iec.setPreviewLimit(CbmPrinterSpool::unlimitedPreview());
  }
};
}
#endif
