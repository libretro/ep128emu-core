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
  std::vector<ModeEvent> modeEvents_;
  // Count-only audio interpreter follows the exact same ordered stream.
  PrinterPreview::Paper activity_;
  size_t activityRecord_,activityMode_;
  uint64_t activityRevision_;
  int activityProfile_;
  bool activityValid_,activityAllowed_;
  size_t previewLimit_;
public:
  CbmPrinterSpool():overflow_(0),overflowBase_(0),revision_(0),initialMode_(0),mode_(0),activity_(PrinterPreview::ASCII,false,false,true),activityRecord_(0),activityMode_(0),activityRevision_(0),activityProfile_(0),activityValid_(false),activityAllowed_(false),previewLimit_(size_t(-1)){}
  static size_t unlimitedPreview(){return size_t(-1);}
  size_t previewLimit()const{return previewLimit_;}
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
      if(activityProfile_==5)activity_.selectMode(5);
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
        const size_t oldTravel=collect?activity_.travelCount():0, oldDistance=collect?activity_.returnDistance():0, oldInk=collect?activity_.inkCount():0;
        if(activityProfile_<2||activityProfile_>=4)activity_.addressed(records_[activityRecord_]);
        else activity_.feedManualRecord(records_[activityRecord_]);
        if(collect){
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
    if(mode<0||mode>5||hasStaging()) throw std::runtime_error("Invalid printer mode boundary");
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
  template<class VM> void drain(VM& vm) {
    appendStaging();vm.takeCbmMFTPrinterRecords(staging_,overflow_);appendStaging();
  }
  // Explicit document boundary only. Export must never call this.
  void newPaper() {
    if (!staging_.empty()) throw std::runtime_error("Printer staging not drained");
    bytes_.clear(); records_.clear(); modeEvents_.clear(); initialMode_=mode_; overflowBase_=overflow_; ++revision_; previewLimit_=0;
    if(!activityAllowed_)previewLimit_=unlimitedPreview();
  }
};
#endif
