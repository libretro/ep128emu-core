#ifndef EP128EMU_CBM_PRINTER_WINDOW_HPP
#define EP128EMU_CBM_PRINTER_WINDOW_HPP
#include "cbm_printer_paper.hpp"
#include "cbm_printer_spool.hpp"
#include "cbm_printer_pdf.hpp"
#include <FL/Fl_Scroll.H>
#include <FL/fl_ask.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Group.H>
#include <FL/Fl.H>
#include <FL/fl_draw.H>
#include <FL/Fl_RGB_Image.H>
#include <FL/fl_utf8.h>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <vector>
struct CbmPrinterCellDraw {
  int x,y;double scale;
  CbmPrinterCellDraw(int a,int b,double s):x(a),y(b),scale(s){}
  void operator()(double a,double b,double w,double h){int l=x+int(a*scale),t=y+int(b*scale),r=x+int((a+w)*scale),d=y+int((b+h)*scale);fl_rectf(l,t,std::max(1,r-l),std::max(1,d-t));}
};
// Global edge rounding prevents one-pixel discontinuities between
// neighboring full-width CP437 cells at fractional zoom.
struct CbmPrinterJoinedCellDraw {
  double x,y,scale;
  CbmPrinterJoinedCellDraw(double a,double b,double s):x(a),y(b),scale(s){}
  void operator()(double a,double b,double w,double h){int l=int(x+a*scale),t=int(y+b*scale),r=int(x+(a+w)*scale),d=int(y+(b+h)*scale);fl_rectf(l,t,std::max(1,r-l),std::max(1,d-t));}
};
// Decorative tractor feed only. Units are the existing 1/360 inch paper
// coordinates; keep the printed content and its zoom transformation intact.
inline void cbmPrinterDrawTractorMargins(int px,int py,int pw,int ph,double scale,double paperHeight){
  if(pw<4||ph<4||scale<=0)return;
  const int strip=std::max(2,int(86*scale));
  const int hole=std::max(2,int(46*scale+0.5));
  const int inset=std::max(1,int(43*scale+0.5));
  fl_push_clip(px+1,py+1,pw-2,ph-2);
  fl_color(fl_rgb_color(243,242,235));
  fl_rectf(px+1,py+1,strip-1,ph-2);
  fl_rectf(px+pw-strip,py+1,strip-1,ph-2);
  const int perforation=std::max(2,int(83*scale));
  fl_color(fl_rgb_color(177,176,168));
  for(double y=8;y<paperHeight-8;y+=24){
    const int top=py+int(y*scale),bottom=py+int((y+12)*scale);
    fl_line(px+perforation,top,px+perforation,std::max(top,bottom));
    fl_line(px+pw-perforation,top,px+pw-perforation,std::max(top,bottom));
  }
  for(double y=90;y<paperHeight-30;y+=180){
    const int cy=py+int(y*scale);
    const int centers[]={px+inset,px+pw-inset};
    for(int i=0;i<2;++i){
      const int x=centers[i]-hole/2,top=cy-hole/2;
      fl_color(fl_rgb_color(168,168,162));fl_pie(x,top,hole,hole,0,360);
      if(hole>=4){fl_color(fl_rgb_color(220,220,220));fl_pie(x+1,top+1,hole-2,hole-2,0,360);}
    }
  }
  fl_pop_clip();
}
// Integrate the actual modeled 4.4-unit pin square over fractional screen
// pixels at every scale. Fit page and fixed zoom use identical geometry;
// do not spread ink into the entire printer cell or round pin positions.
struct CbmPrinterBitmapCoverage {
  int x,y,w,h;
  std::vector<unsigned char> rgba;
  CbmPrinterBitmapCoverage():x(0),y(0),w(0),h(0){}
  bool build(const std::vector<PrinterPreview::Mark>& marks,size_t first,size_t end,
             double scale,int pw,int ph,
             int cl=1,int ct=1,int cr=0,int cb=0){
    if(first>=end||!(scale>0&&scale<=2.0)||pw<3||ph<3)return false;
    if(!cr)cr=pw-1;if(!cb)cb=ph-1;
    cl=std::max(1,cl);ct=std::max(1,ct);cr=std::min(pw-1,cr);cb=std::min(ph-1,cb);
    rgba.clear();
    int l=cr,t=cb,r=cl,b=ct;
    for(size_t i=first;i<end;++i){const PrinterPreview::Mark& m=marks[i];
      if(!m.bitmap||m.solidRect()||m.style.color)return false;
      if(!(m.value))continue;
      const double halfW=m.dotWidth()/2,halfH=halfW;
      l=std::min(l,std::max(cl,int(std::floor((m.dotX()-halfW)*scale))));
      r=std::max(r,std::min(cr,int(std::ceil((m.dotX()+halfW)*scale))));
      t=std::min(t,std::max(ct,int(std::floor((m.dotY()-halfH)*scale))));
      b=std::max(b,std::min(cb,int(std::ceil((m.dotY()+(m.pins()-1)*m.pinStep()+halfH)*scale))));
    }
    x=l;y=t;w=std::max(0,r-l);h=std::max(0,b-t);
    if(!w||!h)return true;
    if(w>2048||h>2048)return false;
    try{rgba.assign(size_t(w)*size_t(h)*4,0);}catch(...){return false;}
    for(size_t i=first;i<end;++i){const PrinterPreview::Mark& m=marks[i];
      if(!(m.value))continue;
      const double halfW=m.dotWidth()/2,halfH=halfW;
      const double left=(m.dotX()-halfW)*scale,right=(m.dotX()+halfW)*scale;
      const int xl=std::max(x,int(std::floor(left))),xr=std::min(x+w,int(std::ceil(right)));
      for(unsigned pin=0;pin<m.pins();++pin)if(m.value&(1U<<pin)){
        const double top=(m.dotY()+pin*m.pinStep()-halfH)*scale,bottom=top+2.0*halfH*scale;
        const int yl=std::max(y,int(std::floor(top))),yr=std::min(y+h,int(std::ceil(bottom)));
        for(int yy=yl;yy<yr;++yy){const double dy=std::max(0.0,std::min(bottom,double(yy+1))-std::max(top,double(yy)));
          for(int xx=xl;xx<xr;++xx){const double dx=std::max(0.0,std::min(right,double(xx+1))-std::max(left,double(xx)));
            unsigned char& a=rgba[(size_t(yy-y)*w+size_t(xx-x))*4+3];
            a=static_cast<unsigned char>(std::min(255,int(a)+int(dx*dy*255.0+0.5)));
          }
        }
      }
    }
    return true;
  }
  void draw(int px,int py)const{if(w&&h&&!rgba.empty()){Fl_RGB_Image image(&rgba[0],w,h,4);image.draw(px+x,py+y);}}
};
class CbmPrinterPaperView : public Fl_Box {
  const PrinterPreview::Paper* paper_;
  unsigned page_;size_t markLimit_;
  void draw() {
    fl_color(fl_rgb_color(220,220,220)); fl_rectf(x(),y(),w(),h());
    const double paperHeight=paper_?paper_->pageHeight(page_):3960.0;
    double s=std::min((w()-16)/3060.0,(h()-16)/paperHeight);
    if(s<=0) return;
    int pw=int(3060*s),ph=int(paperHeight*s),px=x()+(w()-pw)/2,py=y()+(h()-ph)/2;
    fl_color(FL_WHITE);fl_rectf(px,py,pw,ph);fl_color(FL_DARK3);fl_rect(px,py,pw,ph);
    cbmPrinterDrawTractorMargins(px,py,pw,ph,s,paperHeight);
    if(!paper_)return;
    fl_push_clip(px+1,py+1,pw-2,ph-2);
    fl_color(FL_BLACK);
    const std::vector<PrinterPreview::Mark>& marks=paper_->marks;
    std::size_t lo=0,hi=std::min(marks.size(),markLimit_);
    while(lo<hi){std::size_t mid=lo+(hi-lo)/2;if(marks[mid].page<page_)lo=mid+1;else hi=mid;}
    size_t fallbackEnd=0;
    for(std::size_t i=lo;i<std::min(marks.size(),markLimit_)&&marks[i].page==page_;++i){
      const PrinterPreview::Mark& m=marks[i];
      if(m.bitmap&&!m.solidRect()&&!m.style.color&&i>=fallbackEnd){
        size_t end=i+1,limit=std::min(marks.size(),markLimit_);
        while(end<limit&&marks[end].page==page_&&marks[end].bitmap&&!marks[end].solidRect()&&!marks[end].style.color)++end;
        int cx,cy,cw,ch;
        fl_clip_box(px+1,py+1,pw-2,ph-2,cx,cy,cw,ch);
        bool ok=true;
        // Bound memory even for a long form, high zoom or a large monitor.
        for(int yy=cy;ok&&yy<cy+ch;yy+=2048){
          for(int xx=cx;ok&&xx<cx+cw;xx+=2048){
            CbmPrinterBitmapCoverage coverage;
            ok=coverage.build(marks,i,end,s,pw,ph,xx-px,yy-py,
                              std::min(xx+2048,cx+cw)-px,std::min(yy+2048,cy+ch)-py);
            if(ok)coverage.draw(px,py);
          }
        }
        if(ok){i=end-1;continue;}
        fallbackEnd=end;
      }
      int gx=px+int((90+m.textX())*s),gy=py+int(m.textY()*s);
      fl_color(fl_rgb_color(PrinterPreview::escpRibbon(m.style.color,0),PrinterPreview::escpRibbon(m.style.color,1),PrinterPreview::escpRibbon(m.style.color,2)));
      if(m.solidRect()){fl_rectf(gx,gy,std::max(1,int(m.rectW6*s/6.0+.5)),std::max(1,int(m.rectH6*s/6.0+.5)));continue;}
      if(m.bitmap){for(unsigned pin=0;pin<m.pins();++pin)if(m.value&(1U<<pin)){int d=std::max(1,int(m.dotWidth()*s+0.5));fl_rectf(px+int(m.dotX()*s)-d/2,py+int((m.dotY()+pin*m.pinStep())*s)-d/2,d,d);}continue;}
      const PrinterPreview::Style& st=m.style;
      int baseline=gy+int(st.baseline()*s);
      if(st.reverse) {fl_color(FL_BLACK);fl_rectf(gx,gy,std::max(1,int((90+m.textX()+m.advance)*s)-int((90+m.textX())*s)),std::max(1,int(45*s)));fl_color(FL_WHITE);}
      else fl_color(fl_rgb_color(PrinterPreview::escpRibbon(st.color,0),PrinterPreview::escpRibbon(st.color,1),PrinterPreview::escpRibbon(st.color,2)));
      if(PrinterPreview::cbmCell(m.value)){CbmPrinterCellDraw d(gx,gy,s);PrinterPreview::cbmCellRuns(m.value,m.advance,d);}
      else if(PrinterPreview::escpGraphicCell(m.value)){CbmPrinterJoinedCellDraw d(px+(90+m.textX())*s,py+m.textY()*s,s);PrinterPreview::textMatrixDots(m,d);}
      else if(m.value!=' '){CbmPrinterCellDraw d(gx,gy,s);PrinterPreview::textMatrixDots(m,d);}
      if(st.underline)fl_line(gx,baseline+1,px+int((90+m.textX()+m.advance)*s),baseline+1);if(st.scored()){CbmPrinterCellDraw d(gx,gy,s);PrinterPreview::escpScoreDots(m,d);}
      fl_color(FL_BLACK);
    }
    fl_pop_clip();
  }
public:
  CbmPrinterPaperView(int x,int y,int w,int h):Fl_Box(x,y,w,h),paper_(0),page_(0),markLimit_(size_t(-1)){}
  void set(const PrinterPreview::Paper* p,unsigned page,size_t limit=size_t(-1)){paper_=p;page_=page;markLimit_=limit;redraw();}
  size_t visibleMarks()const{return paper_?std::min(markLimit_,paper_->marks.size()):0;}
};
class CbmPrinterPaperScroll : public Fl_Scroll {
  CbmPrinterPaperView* view_; int zoom_; double paperHeight_;
  void layout(){if(!view_)return;scroll_to(0,0);const int pw=zoom_?int(816.0*zoom_/100)+16:w();const int ph=zoom_?int(paperHeight_*96.0/360.0*zoom_/100)+16:h();view_->resize(x()+std::max(0,(w()-pw)/2),y()+std::max(0,(h()-ph)/2),pw,ph);redraw();}
public:
  CbmPrinterPaperScroll(int x,int y,int w,int h):Fl_Scroll(x,y,w,h),view_(0),zoom_(0),paperHeight_(3960.0){type(Fl_Scroll::BOTH);view_=new CbmPrinterPaperView(x,y,w,h);end();}
  CbmPrinterPaperView* paperView() const{return view_;}
  void setPaperHeight(double h){if(h!=paperHeight_){paperHeight_=h;layout();}}
  void zoom(int n){zoom_=n;layout();}
  void resize(int x,int y,int w,int h){Fl_Scroll::resize(x,y,w,h);layout();}
};
// A traditional downward list, painted over the fixed preview. No
// Fl_Menu_Item::pulldown, separate native window, or paper layout changes.
class CbmPrinterChoiceTrigger : public Fl_Button {
  void draw(){
    const int pressed=value();
    const Fl_Boxtype b=pressed?(down_box()?down_box():fl_down(box())):box();
    draw_box(b,pressed?selection_color():color());
    const int left=x()+Fl::box_dx(b)+5, top=y()+Fl::box_dy(b);
    const int bottom=h()-Fl::box_dh(b), right=x()+w()-Fl::box_dw(b)+Fl::box_dx(b);
    // Leave a dedicated arrow gutter: long labels never overlap the glyph.
    const int edge=right-23, cx=right-12,cy=y()+h()/2;
    fl_push_clip(left,top,std::max(0,edge-left),bottom);
    fl_color(active_r()?labelcolor():fl_inactive(labelcolor()));
    fl_font(labelfont(),labelsize());
    if(label())fl_draw(label(),left,top,std::max(0,edge-left),bottom,FL_ALIGN_LEFT|FL_ALIGN_INSIDE|FL_ALIGN_CLIP);
    fl_pop_clip();
    fl_color(active_r()?labelcolor():fl_inactive(labelcolor()));
    fl_polygon(cx-5,cy-2,cx+5,cy-2,cx,cy+4);
    if(Fl::focus()==this)draw_focus();
  }
public:
  CbmPrinterChoiceTrigger(int x,int y,int w,int h):Fl_Button(x,y,w,h){}
};
class CbmPrinterInlineChoice : public Fl_Group {
  Fl_Button *trigger_;
  Fl_Group *overlay_;
  Fl_Button *items_[6];
  const char* const* names_;
  int count_,current_;
  bool expanded_;
  void (*layout_)(void*,CbmPrinterInlineChoice*);
  void *owner_;
  static void clicked(Fl_Widget*,void* p){
    CbmPrinterInlineChoice& c=*static_cast<CbmPrinterInlineChoice*>(p);
    c.expanded(!c.expanded_);
  }
  static void selected(Fl_Widget* w,void* p){
    CbmPrinterInlineChoice& c=*static_cast<CbmPrinterInlineChoice*>(p);
    for(int i=0;i<c.count_;++i)if(w==c.items_[i]){
      c.value(i);c.expanded(false);c.do_callback();break;
    }
  }
  void updateLabel(){trigger_->copy_label(names_[current_]);}
public:
  CbmPrinterInlineChoice(int x,int y,int w,int h,const char* label,const char*const* names,int n,void(*layout)(void*,CbmPrinterInlineChoice*),void* owner):
    Fl_Group(x,y,w,h,label),overlay_(0),names_(names),count_(n),current_(0),expanded_(false),layout_(layout),owner_(owner){
    align(FL_ALIGN_LEFT);begin();
    trigger_=new CbmPrinterChoiceTrigger(x,y,w,h);trigger_->callback(clicked,this);trigger_->align(FL_ALIGN_INSIDE|FL_ALIGN_LEFT);
    for(int i=0;i<6;++i)items_[i]=0;
    end();resizable(0);updateLabel();
  }
  // The window creates these two sibling groups LAST, so they paint over
  // the existing paper and receive pointer events before underlying controls.
  void createOverlay(){
    overlay_=new Fl_Group(x(),y()+h(),w(),count_*27);
    overlay_->box(FL_BORDER_BOX);overlay_->begin();
    for(int i=0;i<count_;++i){
      items_[i]=new Fl_Button(x()+1,y()+h()+i*27,w()-2,27,names_[i]);
      items_[i]->align(FL_ALIGN_INSIDE|FL_ALIGN_LEFT);
      items_[i]->box(FL_FLAT_BOX);items_[i]->callback(selected,this);
    }
    overlay_->end();overlay_->resizable(0);overlay_->hide();
  }
  int value() const{return current_;}
  void value(int v){if(v>=0&&v<count_&&v!=current_){current_=v;updateLabel();}}
  int size() const{return count_+1;}
  bool expanded() const{return expanded_;}
  void placeOverlay(){
    if(!overlay_)return;
    overlay_->resize(x(),y()+h(),w(),count_*27);
    for(int i=0;i<count_;++i){
      items_[i]->resize(x()+1,y()+h()+i*27,w()-2,27);
      items_[i]->color(i==current_?FL_SELECTION_COLOR:FL_BACKGROUND_COLOR);
      items_[i]->labelcolor(i==current_?FL_WHITE:FL_FOREGROUND_COLOR);
    }
  }
  void expanded(bool v){
    if(v==expanded_||!overlay_)return;
    expanded_=v;
    if(v){placeOverlay();overlay_->show();}else overlay_->hide();
    if(layout_)layout_(owner_,this);
  }
  bool contains(int px,int py) const{
    return px>=x()&&px<x()+w()&&py>=y()&&py<y()+h()+(expanded_?count_*27:0);
  }
  Fl_Button* trigger() const{return trigger_;}
  Fl_Button* option(int i) const{return i>=0&&i<count_?items_[i]:0;}
  Fl_Group* overlay() const{return overlay_;}
};
class CbmPrinterPreviewWindow : public Fl_Double_Window {
  CbmPrinterSpool& spool_;
  PrinterPreview::Paper paper_;
  CbmPrinterPaperView *view_;
  CbmPrinterPaperScroll* scroll_;
  CbmPrinterInlineChoice *mode_,*zoom_,*model_;
  Fl_Button *pdf_,*raw_,*newPaper_;
  typedef std::FILE* (*PdfDestination)(void*);
  typedef void (*PaperAction)(void*);
  typedef bool (*DrainAction)(void*);
  PdfDestination destination_; void* destinationOwner_; PaperAction rawAction_,newPaperAction_; DrainAction drainAction_; bool exporting_;
  Fl_Button *previous_,*next_;
  Fl_Box *status_,*pageCounter_;
  unsigned page_;
  uint64_t revision_,overflow_;
  int profile_; std::size_t recordCursor_,modeCursor_;
  bool valid_,layoutBusy_;
  bool parallel_;
  unsigned parallelInches_=11;
  // Follow the latest visible ink, not a trailing blank form created by FF.
  // Manual Previous is independent of the receiving paper position.
  bool parallelFollowLatest_=true;
  unsigned latestInkPage()const{
    const size_t n=std::min(spool_.previewLimit(),paper_.marks.size());
    return n?paper_.marks[n-1].page:visiblePages()-1;
  }
  size_t presented_;unsigned presentedPages_;
  unsigned visiblePages()const{
    if(parallel_&&spool_.parallelMechanical())return std::min(paper_.pages(),spool_.parallelVisiblePages());
    const size_t n=std::min(spool_.previewLimit(),paper_.marks.size());
    const unsigned pages=n==paper_.marks.size()?paper_.pages():n?paper_.marks[n-1].page+1:1;
    return std::min(paper_.pages(),std::max(pages,presentedPages_));
  }
  static void layoutChanged(void* p,CbmPrinterInlineChoice* changed){static_cast<CbmPrinterPreviewWindow*>(p)->layoutChoices(changed);}
  void layoutChoices(CbmPrinterInlineChoice* changed){
    if(layoutBusy_)return;
    layoutBusy_=true;
    if(changed->expanded()){
      if(changed!=mode_)mode_->expanded(false);
      if(changed!=zoom_)zoom_->expanded(false);
      if(model_&&changed!=model_)model_->expanded(false);
    }
    // Redraw the existing geometry; do not resize the scroll or status.
    redraw();layoutBusy_=false;
  }
  void closeChoices(){mode_->expanded(false);zoom_->expanded(false);if(model_)model_->expanded(false);}
public:
  int handle(int e){
    if(e==FL_HIDE||(e==FL_KEYDOWN&&Fl::event_key()==FL_Escape)){
      bool was=mode_->expanded()||zoom_->expanded()||(model_&&model_->expanded());closeChoices();if(was&&e==FL_KEYDOWN)return 1;
    }
    if(e==FL_PUSH){
      const int x=Fl::event_x(),y=Fl::event_y();
      if(mode_->expanded()&&!mode_->contains(x,y)){mode_->expanded(false);return 1;}
      if(zoom_->expanded()&&!zoom_->contains(x,y)){zoom_->expanded(false);return 1;}
      if(model_&&model_->expanded()&&!model_->contains(x,y)){model_->expanded(false);return 1;}
    }
    return Fl_Double_Window::handle(e);
  }
  void resize(int x,int y,int w,int h){
    Fl_Double_Window::resize(x,y,w,h);
    mode_->placeOverlay();zoom_->placeOverlay();if(model_)model_->placeOverlay();
  }
private:
  static void modelChanged(Fl_Widget*,void* p){static_cast<CbmPrinterPreviewWindow*>(p)->changeModel();}
  void changeModel(){
    const int requested=model_->value();
    model_->value(spool_.escpSelection());
    if(exporting_||requested==spool_.escpSelection())return;
    try{
      if(drainAction_&&!drainAction_(destinationOwner_)){status_->copy_label("Printer busy; model unchanged.");return;}
      if(requested==4)spool_.setEscpAuto();else spool_.setEscpModel(static_cast<PrinterPreview::EscpModel>(requested));refresh();
    }catch(...){status_->copy_label("Printer model unchanged; raw bytes retained.");}
  }
  static void changed(Fl_Widget*,void* p){static_cast<CbmPrinterPreviewWindow*>(p)->changeMode();}
  void changeMode(){
    if(parallel_){
      const unsigned inches=mode_->value()==1?12:11;
      if(exporting_||inches==parallelInches_){mode_->value(parallelInches_==12?1:0);return;}
      try{
        if(drainAction_&&!drainAction_(destinationOwner_)){mode_->value(parallelInches_==12?1:0);status_->copy_label("Printer busy; paper length unchanged.");return;}
        parallelInches_=inches;spool_.setParallelPaperLength(inches);valid_=false;refresh();
      }catch(...){status_->copy_label("Paper length unavailable; raw bytes retained.");}
      return;
    }
    const int requested=mode_->value();mode_->value(spool_.mode());
    if(exporting_||requested==spool_.mode())return;
    try{
      if(drainAction_&&!drainAction_(destinationOwner_)){status_->copy_label("Printer busy; input mode unchanged.");return;}
      refresh();
      if(!valid_||paper_.incomplete()){status_->copy_label("Finish the pending printer command before changing input mode.");return;}
      spool_.selectMode(requested);refresh();
    }catch(...){status_->copy_label("Input mode unchanged; raw bytes retained.");}
  }
  static void prev(Fl_Widget*,void* p){CbmPrinterPreviewWindow& w=*static_cast<CbmPrinterPreviewWindow*>(p);if(w.page_){--w.page_;if(w.parallel_){w.parallelFollowLatest_=false;w.scroll_->scroll_to(0,0);}}w.updateControls();}
  static void next(Fl_Widget*,void* p){CbmPrinterPreviewWindow& w=*static_cast<CbmPrinterPreviewWindow*>(p);if(w.page_+1<w.presentedPages_){++w.page_;if(w.parallel_){w.parallelFollowLatest_=w.page_>=w.latestInkPage();w.scroll_->scroll_to(0,0);}}w.updateControls();}
  static void zoomChanged(Fl_Widget*,void* p){CbmPrinterPreviewWindow& w=*static_cast<CbmPrinterPreviewWindow*>(p);const int values[]={0,100,150,200,300,400};int n=w.zoom_->value();if(n>=0&&n<6)w.scroll_->zoom(values[n]);}
  static void exportPdf(Fl_Widget*,void* p){static_cast<CbmPrinterPreviewWindow*>(p)->savePdf();}
  static void exportRaw(Fl_Widget*,void* p){CbmPrinterPreviewWindow& w=*static_cast<CbmPrinterPreviewWindow*>(p);w.runAction(w.rawAction_);}
  static void clearPaper(Fl_Widget*,void* p){CbmPrinterPreviewWindow& w=*static_cast<CbmPrinterPreviewWindow*>(p);w.runAction(w.newPaperAction_);}
  void runAction(PaperAction action){
    if(exporting_||!action)return;
    exporting_=true;
    try{action(destinationOwner_);refresh();}catch(...){exporting_=false;fl_alert("Printer action failed.");return;}
    exporting_=false;
  }
  void savePdf(){
    if(exporting_||!destination_)return;
    try{if(parallel_&&drainAction_&&!drainAction_(destinationOwner_)){status_->copy_label("Printer busy; retry PDF export.");return;}}catch(...){status_->copy_label("Printer data retained; retry PDF export.");return;}
    refresh();if(!valid_||paper_.raw.empty())return;
    exporting_=true;std::FILE* f=0;
    try {
      if((!paper_.issues.empty()||paper_.stopped()||paper_.incomplete()||spool_.overflow())&&fl_choice("Some print data is unsupported, incomplete or rejected. Export the current interpreted document anyway?","Cancel","Export PDF",0)!=1){exporting_=false;return;}
      // Export the full received document, independent of presentation delay, even if
      // the guest continues printing while the existing native chooser is open.
      PrinterPreview::Paper snapshot=paper_;snapshot.finishPreviewLine();
      f=destination_(destinationOwner_);if(f){PrinterPreview::PdfWriter(f).write(snapshot);int rc=std::fclose(f);f=0;if(rc)throw std::runtime_error("PDF close failed");}
    }catch(const std::exception& e){if(f)std::fclose(f);fl_alert("%s. Raw print data retained.",e.what());}catch(...){if(f)std::fclose(f);fl_alert("PDF export failed. Raw print data retained.");}
    exporting_=false;
  }
  void updateControls(){
    presented_=spool_.previewLimit();presentedPages_=visiblePages();
    char pageLabel[48];std::snprintf(pageLabel,sizeof(pageLabel),"Page %u / %u",page_+1,presentedPages_);pageCounter_->copy_label(pageLabel);
    const char* autoStatus="";
    if(parallel_&&spool_.escpAuto()){
      using namespace PrinterPreview;
      autoStatus=spool_.overflow()?" | Auto: lost data (mixed)":spool_.escpAutoConflict()?" | Auto: conflicting (mixed)":spool_.escpModel()==ESCP_EP80?" | Auto: EP80+":spool_.escpModel()==ESCP_LQ24?" | Auto: LQ":spool_.escpModel()==ESCP_FX9?" | Auto: FX":" | Auto: uncertain (mixed)";
    }
    char buf[256];std::snprintf(buf,sizeof(buf),"%lu bytes | %lu unsupported | %llu rejected%s%s%s%s%s",(unsigned long)spool_.bytes().size(),(unsigned long)paper_.issues.size(),(unsigned long long)spool_.overflow(),paper_.stopped()?" | stopped at unknown ESC":"",paper_.incomplete()?" | incomplete command":"",presented_<paper_.marks.size()?" | printing...":"",autoStatus,paper_.pendingAlignedLine()?" | line buffered":"");status_->copy_label(buf);
    if(page_)previous_->activate();else previous_->deactivate();if(page_+1<presentedPages_)next_->activate();else next_->deactivate();scroll_->setPaperHeight(paper_.pageHeight(page_));view_->set(&paper_,page_,presented_);if(valid_&&!paper_.raw.empty()&&destination_)pdf_->activate();else pdf_->deactivate();
    if(!spool_.bytes().empty()&&rawAction_)raw_->activate();else raw_->deactivate();
    if((!spool_.records().empty()||spool_.overflow())&&newPaperAction_)newPaper_->activate();else newPaper_->deactivate();
  }
public:
  explicit CbmPrinterPreviewWindow(CbmPrinterSpool& spool,PdfDestination destination=0,void* owner=0,PaperAction raw=0,PaperAction newPaper=0,DrainAction drain=0,bool parallel=false):Fl_Double_Window(690,parallel?923:890,parallel?"Enterprise PRINTER - Printer Preview":"CBM-MFT - Seikosha SP-180VC preview"),spool_(spool),paper_(PrinterPreview::ASCII,false,false),model_(0),destination_(destination),destinationOwner_(owner),rawAction_(raw),newPaperAction_(newPaper),drainAction_(drain),exporting_(false),page_(0),revision_(0),overflow_(0),profile_(0),recordCursor_(0),modeCursor_(0),valid_(false),layoutBusy_(false),parallel_(parallel),presented_(size_t(-1)),presentedPages_(1){
    static const char* const modes[]={"ASCII (CR only)","ASCII (CR + LF)","CBM graphic (SA 0)","CBM business (SA 7)","CBM addressed (SET 202)","Auto (ASCII / CBM)"};static const char* const lengths[]={"11 inch (Letter)","12 inch (continuous)"};mode_=new CbmPrinterInlineChoice(108,parallel_?43:10,250,27,parallel_?"Paper length:":"Input mode:",parallel_?lengths:modes,parallel_?2:6,layoutChanged,this);mode_->value(parallel_?0:spool_.mode());mode_->callback(changed,this);
    if(parallel_){
      static const char* const models[]={"ESC/P compatible (mixed)","Epson FX (9-pin)","Epson LQ (24-pin)","Enterprise EP80+ (9-pin)","Auto (recommended)"};
      model_=new CbmPrinterInlineChoice(108,10,250,27,"Printer model:",models,5,layoutChanged,this);
      model_->value(spool_.escpSelection());model_->callback(modelChanged,this);
      model_->tooltip("Auto recognizes distinct supported commands; ambiguous jobs stay in mixed mode. Select a printer manually anytime. Changing model reinterprets retained RAW data. Text fonts are reconstructed.");
      model_->trigger()->tooltip(model_->tooltip());
    }
    const int extra=parallel_?33:0;
    previous_=new Fl_Button(373,10+extra,80,27,"Previous");previous_->callback(prev,this);
    pageCounter_=new Fl_Box(457,10+extra,114,27,"Page 1 / 1");
    pageCounter_->box(FL_THIN_DOWN_BOX);pageCounter_->align(FL_ALIGN_CENTER|FL_ALIGN_INSIDE|FL_ALIGN_CLIP);
    pageCounter_->labelfont(FL_HELVETICA_BOLD);pageCounter_->labelsize(14);
    pageCounter_->tooltip("Current preview page / available pages");
    next_=new Fl_Button(575,10+extra,57,27,"Next");next_->callback(next,this);
    status_=new Fl_Box(10,78+extra,670,24);status_->align(FL_ALIGN_LEFT|FL_ALIGN_INSIDE);status_->labelsize(11);
    static const char* const zooms[]={"Fit page","100%","150%","200%","300%","400%"};zoom_=new CbmPrinterInlineChoice(108,43+extra,160,27,"Zoom:",zooms,6,layoutChanged,this);zoom_->value(0);zoom_->callback(zoomChanged,this);
    pdf_=new Fl_Button(388,43+extra,108,27,"Save PDF...");pdf_->callback(exportPdf,this);pdf_->deactivate();
    raw_=new Fl_Button(278,43+extra,100,27,"Save RAW...");raw_->callback(exportRaw,this);raw_->deactivate();
    newPaper_=new Fl_Button(506,43+extra,112,27,"New paper");newPaper_->callback(clearPaper,this);newPaper_->deactivate();
    scroll_=new CbmPrinterPaperScroll(10,107+extra,670,773);view_=scroll_->paperView();mode_->createOverlay();zoom_->createOverlay();if(model_)model_->createOverlay();resizable(scroll_);size_range(635,500);end();
  }
  void refresh(){
    if(parallel_)parallelInches_=spool_.parallelPaperLength();
    if(model_)model_->value(spool_.escpSelection());
    mode_->value(parallel_?(parallelInches_==12?1:0):spool_.mode());
    const std::string& raw=spool_.bytes();const std::vector<uint16_t>& records=spool_.records();
    const std::vector<CbmPrinterSpool::ModeEvent>& events=spool_.modeEvents();
    bool reset=!valid_||revision_!=spool_.revision()||recordCursor_>records.size()||modeCursor_>events.size()||paper_.raw.size()>raw.size();
    if(!reset&&recordCursor_==records.size()&&modeCursor_==events.size()&&overflow_==spool_.overflow()&&presented_==spool_.previewLimit()&&presentedPages_==visiblePages())return;
    const bool follow=page_+1==presentedPages_;
    const unsigned oldPage=page_;
    try{
      if(reset){if(valid_&&revision_!=spool_.revision())scroll_->scroll_to(0,0);profile_=spool_.initialMode();paper_=PrinterPreview::Paper(profile_>=2&&profile_<=4?PrinterPreview::CBM:PrinterPreview::ASCII,profile_==1,profile_==3);if(profile_>=5)paper_.selectMode(profile_);if(parallel_){paper_.setEscpModel(spool_.escpModel());paper_.setEscpPaperLength(parallelInches_);}page_=0;presentedPages_=1;recordCursor_=modeCursor_=0;}
      while(recordCursor_<records.size()||modeCursor_<events.size()){
        if(modeCursor_<events.size()&&events[modeCursor_].recordOffset==recordCursor_){
          const int nextMode=events[modeCursor_].mode;paper_.selectMode(nextMode);profile_=nextMode;++modeCursor_;continue;
        }
        if(recordCursor_>=records.size())throw std::runtime_error("Invalid printer mode history");
        if(profile_<2||profile_>=4)paper_.addressed(records[recordCursor_]);
        else paper_.feedManualRecord(records[recordCursor_]);
        ++recordCursor_;
      }
      revision_=spool_.revision();overflow_=spool_.overflow();valid_=true;mode_->value(parallel_?(parallelInches_==12?1:0):spool_.mode());
      const unsigned pages=visiblePages();
      if(parallel_){
        // Reopening reconstructs the whole retained stream; select its newest
        // visible ink. A trailing blank physical page is still navigable.
        if(reset){parallelFollowLatest_=true;page_=latestInkPage();}
        else if(parallelFollowLatest_){
          const unsigned latest=latestInkPage();
          // Keep an explicitly selected blank next sheet until it receives ink.
          if(latest>=page_||page_>=pages)page_=latest;
        }
        if(page_>=pages)page_=pages-1;
      }else if(!reset&&follow)page_=pages-1;else if(page_>=pages)page_=pages-1;
      if(parallel_&&page_!=oldPage)scroll_->scroll_to(0,0);
      updateControls();
    }catch(...){valid_=false;pdf_->deactivate();view_->set(0,0);pageCounter_->copy_label("Page - / -");status_->copy_label("Preview unavailable; raw bytes retained. Reopen to retry.");}
  }
};
#endif
