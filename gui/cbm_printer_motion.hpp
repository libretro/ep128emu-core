#ifndef EP128EMU_CBM_PRINTER_MOTION_HPP
#define EP128EMU_CBM_PRINTER_MOTION_HPP
#include <stddef.h>
// Host-only acoustic events. Fixed storage, no allocation or guest wait.
namespace CbmPrinterSound {
enum MechanicalKind { Quiet, Printing, Returning };
struct MotionRun {
  MechanicalKind kind; unsigned amount; size_t markEnd;
  MotionRun(MechanicalKind k=Quiet,unsigned n=0,size_t m=0):kind(k),amount(n),markEnd(m){}
};
class MotionBatch {
  MotionRun runs_[4];
  unsigned count_;
  bool paced_,bell_;
public:
  MotionBatch():count_(0),paced_(false),bell_(false){}
  void clear(){count_=0;paced_=false;bell_=false;}
  void setPaced(bool enabled){paced_=enabled;}
  bool paced()const{return paced_;}
  void bell(){bell_=true;}bool hasBell()const{return bell_;}
  unsigned size()const{return count_;}
  const MotionRun& operator[](unsigned n)const{return runs_[n];}
  void pop(){if(count_){for(unsigned i=1;i<count_;++i)runs_[i-1]=runs_[i];--count_;}}
  void add(MechanicalKind kind,size_t amount,size_t markEnd=0){
    if(!amount||kind==Quiet)return;
    const unsigned n=amount>2880?2880:static_cast<unsigned>(amount);
    if(count_&&runs_[count_-1].kind==kind){
      MotionRun& r=runs_[count_-1];
      if(kind==Printing)r.amount=r.amount+n>2880?2880:r.amount+n;
      else if(n>r.amount)r.amount=n;
      if(markEnd>r.markEnd)r.markEnd=markEnd;
      return;
    }
    if(count_==4)pop(); // keep recent activity, never grow a delayed backlog
    runs_[count_++]=MotionRun(kind,n,markEnd);
  }
};
inline unsigned returnVariant(unsigned distance){return distance<=960?0:distance<=1920?1:2;}
// A single final carriage-return effect is inferred from host-side motion
// inactivity. Intermediate returns never delay presentation. The same
// print clock still controls the visible mark watermark.
class MechanicalScheduler {
  MotionBatch queued_;
  MechanicalKind active_,last_;
  double start_,end_,switchAfter_,lastMotion_;
  size_t markStart_,markTarget_;
  unsigned terminalDistance_;
  bool afterReturn_;
  void advance(double now,size_t* shown){
    if(!shown||active_!=Printing||markTarget_<=*shown)return;
    if(now>=end_){*shown=markTarget_;return;}
    if(now<=start_||end_<=start_)return;
    const size_t n=markStart_+static_cast<size_t>((markTarget_-markStart_)*((now-start_)/(end_-start_)));
    if(n>*shown)*shown=n;
  }
public:
  MechanicalScheduler():active_(Quiet),last_(Quiet),start_(0),end_(0),switchAfter_(0),lastMotion_(0),markStart_(0),markTarget_(0),terminalDistance_(0),afterReturn_(false){}
  void clear(){queued_.clear();active_=last_=Quiet;start_=end_=switchAfter_=lastMotion_=0;markStart_=markTarget_=0;terminalDistance_=0;afterReturn_=false;}
  bool busy()const{return active_!=Quiet||queued_.size()!=0||terminalDistance_!=0;}
  unsigned pending()const{return queued_.size();}
  // A new job can arrive after an idle-based end estimate. Stop the
  // cosmetic return first rather than delaying it or overlapping sounds.
  bool interruptReturn(const MotionBatch* batch){
    if(active_!=Returning||!batch)return false;
    for(unsigned i=0;i<batch->size();++i)if((*batch)[i].kind==Printing){
      active_=last_=Quiet;start_=end_=switchAfter_=0;return true;
    }
    return false;
  }
  MotionRun next(bool allowed,const MotionBatch* batch,bool hasReturn,bool playing,double now,size_t* shown=0){
    if(!allowed){clear();return MotionRun();}
    advance(now,shown);
    if(!hasReturn)terminalDistance_=0;
    if(batch)for(unsigned i=0;i<batch->size();++i){
      const MotionRun& r=(*batch)[i];
      if(r.kind==Returning){
        if(hasReturn&&terminalDistance_){terminalDistance_=r.amount;afterReturn_=true;lastMotion_=now;}
        continue;
      }
      if(r.kind!=Printing)continue;
      if(hasReturn){
        // No final CR is required: estimate distance from the print run.
        // An actual interpreted return supersedes that estimate.
        const unsigned n=r.amount>80?2880:r.amount*36;
        if(afterReturn_)terminalDistance_=0;
        terminalDistance_=terminalDistance_+n>2880?2880:terminalDistance_+n;
        afterReturn_=false;lastMotion_=now;
      }
      if(active_==Printing&&playing&&!queued_.size()&&now<end_){
        if(shown&&r.markEnd>markTarget_){markStart_=*shown;markTarget_=r.markEnd;start_=now;}
        continue;
      }
      queued_.add(Printing,r.amount,r.markEnd);
    }
    if(active_!=Quiet){
      if(playing||now<end_)return MotionRun();
      last_=active_;active_=Quiet;switchAfter_=now+0.040;
    }else if(playing)return MotionRun();
    if(queued_.size()){
      MotionRun r=queued_[0];queued_.pop();return r;
    }
    if(terminalDistance_&&now-lastMotion_>=0.600&&now>=switchAfter_){
      MotionRun r(Returning,terminalDistance_,shown?*shown:0);
      terminalDistance_=0;afterReturn_=false;return r;
    }
    return MotionRun();
  }
  void started(MechanicalKind kind,double now,double duration,size_t target=0,size_t shown=0){active_=kind;start_=now;end_=now+duration;markStart_=shown;markTarget_=target>shown?target:shown;}
};
}
#endif
