#include "gui.hpp"
#include "cbm1541_debugger.hpp"
#include "ep128vm.hpp"
#include <FL/Fl.H>
#include <FL/Fl_Widget.H>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <sstream>

#include "cbm1541_debug_gate.hpp"
#include "cbmiec.hpp"
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/Fl_Output.H>
#include <FL/fl_draw.H>
#include <algorithm>
#include <functional>
#include <map>
#include <memory>


namespace {
class StableDebuggerWindow : public Fl_Double_Window {
 public:
  StableDebuggerWindow(int w,int h,const char* title):Fl_Double_Window(w,h,title){}
  void restorePosition(int x,int y) {
    position(x,y);
    // Cocoa resize() only sets this flag when hidden coordinates differ.
    // Re-showing at the SAME coordinates still needs an explicit request.
    force_position(1);
  }
};
}
class Cbm1541DebuggerWindow::Impl {
  Ep128EmuGUI& gui_;
  Ep128::Cbm1541DebugGate gate_;
  std::unique_ptr<StableDebuggerWindow> window_;
  Fl_Choice *unit_, *breakType_;
  Fl_Output *regs_, *status_;
  Fl_Input *memAddress_, *bpAddress_, *byteValue_;
  Fl_Multiline_Output *memory_, *disassembly_, *breakpoints_;
  Fl_Button *step_, *resume_, *break_, *refresh_, *write_;
  std::map<uint16_t,int> points_;
  unsigned selected_=0;
  bool active_=false,cleanupPending_=false,modal_=false;
  uint64_t lastSerial_=0;
  bool withVM(const std::function<void(Ep128::CbmIEC&)>& fn);
  void status(const char*);
  void changeModal(bool);
  bool select(unsigned);
  bool selectFirstEnabled();
  void render(Ep128::CbmIEC&,bool followPC);
  void renderPoints();
  void run(bool step);
  void setPoint(bool remove);
  void clearPoints();
  void editRAM();
  void close();
  void updateButtons();
  static void dispatch(Fl_Widget*,void*);
 public:
  explicit Impl(Ep128EmuGUI&);
  ~Impl();
  void open();
  void poll();
  void shutdown();
  bool active() const { return active_; }
  bool stopped() const { return gate_.stopped(); }
};

namespace {
unsigned visibleRows(const Fl_Multiline_Output& view) {
  // Match Fl_Input::draw -> Fl_Input_::drawtext: inner box height
  // divided by native font line height, without a trailing empty line.
  const int inner=view.h()-Fl::box_dh(view.box());
  const int height=std::max(1,fl_height(view.textfont(),view.textsize()));
  return unsigned(std::max(1,inner/height));
}
bool parseHex(const char* txt,unsigned max,unsigned& out) {
  if(!txt || !*txt)return false;
  unsigned v=0,digits=0;
  if(*txt=='$')++txt;
  for(;*txt;++txt) {
    char c=*txt;unsigned b;
    if(c>='0'&&c<='9')b=unsigned(c-'0');
    else if(c>='A'&&c<='F')b=unsigned(c-'A'+10);
    else if(c>='a'&&c<='f')b=unsigned(c-'a'+10);
    else return false;
    if(v>(max-b)/16)return false;
    v=v*16+b;++digits;
  }
  if(!digits)return false;out=v;return true;
}
}
Cbm1541DebuggerWindow::Impl::Impl(Ep128EmuGUI& g):gui_(g) {
  window_.reset(new StableDebuggerWindow(850,570,"1541 drive debugger"));
  unit_=new Fl_Choice(62,12,100,26,"Drive");
  unit_->add("8|9|10|11");unit_->value(-1);
  break_=new Fl_Button(178,12,80,26,"Break");
  step_=new Fl_Button(266,12,80,26,"Step");
  resume_=new Fl_Button(354,12,95,26,"Continue");
  auto* closeButton=new Fl_Button(754,12,84,26,"Close");
  status_=new Fl_Output(12,48,826,26);
  regs_=new Fl_Output(12,82,826,27);regs_->textfont(FL_COURIER);regs_->textsize(16);
  memAddress_=new Fl_Input(93,120,88,26,"Address");memAddress_->value("0000");
  refresh_=new Fl_Button(188,120,89,26,"Refresh");
  byteValue_=new Fl_Input(349,120,55,26,"Byte");
  write_=new Fl_Button(411,120,108,26,"Write RAM");
  auto* memoryLabel=new Fl_Box(12,148,407,18,"Memory (hex / ASCII)");
  auto* codeLabel=new Fl_Box(429,148,409,18,"Disassembly (6502)");
  memoryLabel->align(FL_ALIGN_LEFT|FL_ALIGN_INSIDE);
  codeLabel->align(FL_ALIGN_LEFT|FL_ALIGN_INSIDE);
  memory_=new Fl_Multiline_Output(12,168,407,226,"");
  disassembly_=new Fl_Multiline_Output(429,168,409,226,"");
  memory_->textfont(FL_COURIER);memory_->textsize(13);
  disassembly_->textfont(FL_COURIER);disassembly_->textsize(13);
  bpAddress_=new Fl_Input(110,410,83,26,"Breakpoint");bpAddress_->value("C000");
  breakType_=new Fl_Choice(203,410,120,26);breakType_->add("Execute|Read|Write|Any access");breakType_->value(0);
  auto* add=new Fl_Button(331,410,78,26,"Set");
  auto* remove=new Fl_Button(417,410,78,26,"Remove");
  auto* clear=new Fl_Button(503,410,93,26,"Clear all");
  breakpoints_=new Fl_Multiline_Output(12,448,826,110);
  breakpoints_->textfont(FL_COURIER);breakpoints_->textsize(13);
  window_->end();
  // Widgets are owned by the window; callbacks execute only on the GUI thread.
  for(Fl_Widget* w:{static_cast<Fl_Widget*>(unit_),static_cast<Fl_Widget*>(break_),static_cast<Fl_Widget*>(step_),static_cast<Fl_Widget*>(resume_),static_cast<Fl_Widget*>(refresh_),static_cast<Fl_Widget*>(write_),static_cast<Fl_Widget*>(add),static_cast<Fl_Widget*>(remove),static_cast<Fl_Widget*>(clear),static_cast<Fl_Widget*>(closeButton)})
    w->callback(&dispatch,this);
  add->user_data(this); remove->user_data(this);clear->user_data(this);closeButton->user_data(this);
  // Assign individual callbacks without using translated labels as dispatch keys.
  add->callback([](Fl_Widget*,void* p){static_cast<Impl*>(p)->setPoint(false);},this);
  remove->callback([](Fl_Widget*,void* p){static_cast<Impl*>(p)->setPoint(true);},this);
  clear->callback([](Fl_Widget*,void* p){static_cast<Impl*>(p)->clearPoints();},this);
  closeButton->callback([](Fl_Widget*,void* p){static_cast<Impl*>(p)->close();},this);
  window_->callback([](Fl_Widget*,void* p){static_cast<Impl*>(p)->close();},this);
}
Cbm1541DebuggerWindow::Impl::~Impl(){shutdown();}
void Cbm1541DebuggerWindow::Impl::status(const char* s){status_->value(s);}
bool Cbm1541DebuggerWindow::Impl::withVM(const std::function<void(Ep128::CbmIEC&)>& fn) {
  bool locked=false;
  try {
    if(!gate_.stopped()) {
      if(gui_.guestFileIOPickerActive.load(std::memory_order_acquire))throw std::runtime_error("VM is waiting for a file picker");
      int rc=gui_.vmThread.lock(150);
      if(rc==0)locked=true;
      else if(!gate_.stopped())throw std::runtime_error("VM is busy; retry");
    }
    auto* ep=dynamic_cast<Ep128::Ep128VM*>(&gui_.vm);
    auto* iec=ep?ep->getCbmIECForDebug():nullptr;
    if(!iec)throw std::runtime_error("Enable Enterprise CBM-MFT first");
    fn(*iec);
    if(locked)gui_.vmThread.unlock();
    return true;
  }catch(const std::exception& e){if(locked)gui_.vmThread.unlock();status(e.what());return false;}
}
void Cbm1541DebuggerWindow::Impl::changeModal(bool b) {
  if(modal_==b)return;
  const bool visible=window_->shown();
  const int x=window_->x(),y=window_->y();
  if(visible)window_->hide();
  window_->clear_modal_states();
  if(b)window_->set_modal();else window_->set_non_modal();
  modal_=b;
  if(visible){
    // FLTK requires hiding before a modality change. Explicitly request
    // the same location so Cocoa does not center/cascade the new window.
    window_->restorePosition(x,y);
    window_->show();
    if(window_->x()!=x || window_->y()!=y)window_->position(x,y);
  }
}
bool Cbm1541DebuggerWindow::Impl::select(unsigned u) {
  if(u==selected_)return true;
  bool success=withVM([&](Ep128::CbmIEC& iec){
    if(!iec.driveEnabled(u))throw std::runtime_error("Selected drive is disabled");
    if(selected_ && iec.driveEnabled(selected_))iec.debugClear(selected_);
    selected_=u;points_.clear();breakpoints_->value("");
    iec.debugSetCallback(u,&Ep128::Cbm1541DebugGate::callback,&gate_);
    iec.debugStepMode(u,1);
    gate_.arm(u);
  });
  if(!success){unit_->value(selected_?int(selected_-8):-1);return false;}
  unit_->value(int(u-8));regs_->value("");memory_->value("");disassembly_->value("");
  status("Waiting for next drive instruction");
  gui_.vmThread.pause(false);updateButtons();return true;
}
bool Cbm1541DebuggerWindow::Impl::selectFirstEnabled() {
  unsigned u=0;
  if(withVM([&](Ep128::CbmIEC& iec){for(unsigned n=8;n<=11;++n)if(iec.driveEnabled(n)){u=n;break;}})&&u)
    return select(u);
  status("Enable a CBM-MFT drive, then press Break or select Drive");
  return false;
}
void Cbm1541DebuggerWindow::Impl::open() {
  if(active_){if(!window_->shown())window_->show();if(!selected_)selectFirstEnabled();return;}
  if(cleanupPending_){poll();if(cleanupPending_)return;}
  active_=true;selected_=0;unit_->value(-1);points_.clear();lastSerial_=0;changeModal(false);
  window_->show();
  selectFirstEnabled();
  updateButtons();
}
void Cbm1541DebuggerWindow::Impl::render(Ep128::CbmIEC& iec,bool followPC) {
  if(!selected_ || !iec.driveEnabled(selected_))throw std::runtime_error("Drive is disabled");
  auto r=iec.debugRegisters(selected_);
  char buf[192];std::snprintf(buf,sizeof(buf),"PC %04X    A %02X    X %02X    Y %02X    SP %02X    P %02X",unsigned(r.pc),unsigned(r.a),unsigned(r.x),unsigned(r.y),unsigned(r.sp),unsigned(r.p));
  regs_->value(buf);
  unsigned start=0;
  if(followPC){std::snprintf(buf,sizeof(buf),"%04X",unsigned(r.pc));memAddress_->value(buf);start=r.pc;}
  else if(!parseHex(memAddress_->value(),0xffff,start))throw std::runtime_error("Enter hexadecimal address 0000..FFFF");
  std::ostringstream mem,dis;
  const unsigned memRows=visibleRows(*memory_),disRows=visibleRows(*disassembly_);
  for(unsigned n=0;n<memRows;++n){
    if(n)mem<<"\n";
    unsigned p=(start+n*8)&0xffff;std::snprintf(buf,sizeof(buf),"%04X:",p);mem<<buf;
    char ascii[9];ascii[8]=0;
    for(unsigned b=0;b<8;++b){
      const unsigned v=iec.debugRead(selected_,uint16_t(p+b));
      std::snprintf(buf,sizeof(buf)," %02X",v);mem<<buf;
      ascii[b]=(v>=0x20 && v<=0x7e)?char(v):'.';
    }
    mem<<"  |"<<ascii<<"|";
  }
  uint16_t at=uint16_t(start);
  for(unsigned n=0;n<disRows;++n){
    if(n)dis<<"\n";
    std::string line;uint16_t next=iec.debugDisassemble(selected_,at,line);
    dis<<(at==r.pc?">":" ")<<line;at=next;
  }
  memory_->value(mem.str().c_str());disassembly_->value(dis.str().c_str());renderPoints();
}
void Cbm1541DebuggerWindow::Impl::renderPoints(){
  std::ostringstream bps;char buf[64];
  for(auto p:points_){std::snprintf(buf,sizeof(buf),"%04X  %s%s%s",unsigned(p.first),p.second&4?"X":"",p.second&1?"R":"",p.second&2?"W":"");bps<<buf<<"\n";}
  breakpoints_->value(bps.str().c_str());
}
void Cbm1541DebuggerWindow::Impl::poll() {
  if(cleanupPending_){
    // Session already disarmed; a callback cannot wait during cleanup.
    if(gui_.vmThread.lock(20)==0){
      if(auto* ep=dynamic_cast<Ep128::Ep128VM*>(&gui_.vm)) if(auto* iec=ep->getCbmIECForDebug())
        if(selected_&&iec->driveEnabled(selected_))iec->debugClear(selected_);
      gui_.vmThread.unlock();cleanupPending_=false;selected_=0;
    }
  }
  if(!active_)return;
  Ep128::Cbm1541DebugGate::Event event;
  if(gate_.event(event)&&event.serial!=lastSerial_){
    lastSerial_=event.serial;changeModal(true);if(!window_->shown())window_->show();
    withVM([&](Ep128::CbmIEC& iec){render(iec,true);});
    char s[120];std::snprintf(s,sizeof(s),"Drive %u stopped: %s $%04X = $%02X",event.unit,event.type==1?"read":event.type==2?"write":event.type==3?"step":"execute",unsigned(event.address),unsigned(event.value));status(s);
  }
  updateButtons();
}
void Cbm1541DebuggerWindow::Impl::updateButtons(){
  if(!active_)return;
  const bool stopped=gate_.stopped();
  if(stopped){step_->activate();resume_->activate();refresh_->activate();write_->activate();break_->deactivate();}
  else{step_->deactivate();resume_->deactivate();refresh_->deactivate();write_->deactivate();break_->activate();}
}
void Cbm1541DebuggerWindow::Impl::run(bool step){
  if(!selected_){if(step)selectFirstEnabled();return;}
  if(withVM([&](Ep128::CbmIEC& iec){iec.debugSetCallback(selected_,&Ep128::Cbm1541DebugGate::callback,&gate_);iec.debugStepMode(selected_,step?1:0);gate_.arm(selected_);})){
    // A single-step from a stopped VM retains the modal window; no
    // hide/show (or position change) between adjacent CPU instructions.
    if(!step)changeModal(false);
    status(step?"Waiting for next drive instruction":"Running; showing last stopped state; breakpoints armed");
    gui_.vmThread.pause(false);updateButtons();
  }
}
void Cbm1541DebuggerWindow::Impl::setPoint(bool remove) {
  unsigned addr=0;if(!selected_||!parseHex(bpAddress_->value(),0xffff,addr)){status("Enter breakpoint address 0000..FFFF");return;}
  const int type[]={4,1,2,7};int t=type[breakType_->value()>=0?breakType_->value():0];
  if(withVM([&](Ep128::CbmIEC& iec){
    iec.debugSetBreakpoint(selected_,remove?7:t,uint16_t(addr),remove?-1:3);
    if(remove)points_.erase(uint16_t(addr));else points_[uint16_t(addr)]|=t;
    renderPoints();
  }))status(remove?"Breakpoint removed":"Breakpoint set");
}
void Cbm1541DebuggerWindow::Impl::clearPoints(){
  if(!selected_)return;
  if(withVM([&](Ep128::CbmIEC& iec){
    iec.debugClear(selected_);iec.debugSetCallback(selected_,&Ep128::Cbm1541DebugGate::callback,&gate_);
    points_.clear();breakpoints_->value("");
  }))status("Breakpoints cleared");
}
void Cbm1541DebuggerWindow::Impl::editRAM(){
  unsigned addr=0,val=0;
  if(!gate_.stopped()||!parseHex(memAddress_->value(),0x7ff,addr)||!parseHex(byteValue_->value(),0xff,val)){status("Stop first; write only to RAM address 0000..07FF, byte 00..FF");return;}
  if(withVM([&](Ep128::CbmIEC& iec){if(!iec.debugWriteRAM(selected_,uint16_t(addr),uint8_t(val)))throw std::runtime_error("RAM only");render(iec,false);}))status("RAM byte written");
}
void Cbm1541DebuggerWindow::Impl::close(){
  active_=false;gate_.disarm();window_->hide();changeModal(false);
  cleanupPending_=selected_!=0;
  poll();
}
void Cbm1541DebuggerWindow::Impl::shutdown(){active_=false;gate_.disarm();if(window_)window_->hide();}
void Cbm1541DebuggerWindow::Impl::dispatch(Fl_Widget* w,void* p){
  auto& d=*static_cast<Impl*>(p);
  if(w==d.unit_ && d.unit_->value()>=0)d.select(unsigned(d.unit_->value()+8));
  else if(w==d.break_||w==d.step_)d.run(true);
  else if(w==d.resume_)d.run(false);
  else if(w==d.refresh_)d.withVM([&](Ep128::CbmIEC& iec){d.render(iec,false);});
  else if(w==d.write_)d.editRAM();
}

Cbm1541DebuggerWindow::Cbm1541DebuggerWindow(Ep128EmuGUI& g):p_(new Impl(g)){}
Cbm1541DebuggerWindow::~Cbm1541DebuggerWindow(){delete p_;}
void Cbm1541DebuggerWindow::open(){p_->open();}
void Cbm1541DebuggerWindow::poll(){p_->poll();}
void Cbm1541DebuggerWindow::shutdown(){p_->shutdown();}
bool Cbm1541DebuggerWindow::active() const{return p_->active();}
bool Cbm1541DebuggerWindow::stopped() const{return p_->stopped();}
