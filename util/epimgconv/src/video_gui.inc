// SPDX-License-Identifier: GPL-2.0-or-later
#include "video.hpp"
#include "system.hpp"
#ifdef WIN32
# include <windows.h>
#else
# include <sys/stat.h>
#endif
#include "nick_lpt_viewer.hpp"
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Value_Input.H>
#include <FL/Fl_Repeat_Button.H>
#include <cmath>
#include <sstream>
#include <iomanip>
#include <chrono>
#include <tuple>
#include <FL/Fl_Value_Slider.H>
namespace {
using Ep128ImgConv::VideoMode;
using Ep128ImgConv::ImageConvConfig;

// Keep the original input and its callback as the single source of truth.
// FLTK uses a nonzero Fl_Value_Input step to enable dragging.
struct StepArrow : Fl_Repeat_Button {
  Fl_Widget *field;
  Fl_Value_Input *number;
  double unit,low,high;
  int direction,repeats=0;
  StepArrow(Fl_Widget *w,int sign,double lo,double hi)
    : Fl_Repeat_Button(0,0,17,12,sign>0 ? "@8>" : "@2>"),
      field(w),number(dynamic_cast<Fl_Value_Input *>(w)),
      unit(number ? number->step() : 1),low(lo),high(hi),direction(sign) {
    labelsize(8);
    clear_visible_focus();
    tooltip("Hold to step faster");
    callback(stepField);
    w->parent()->add(this);
  }
  int handle(int event) override {
    if (event==FL_PUSH || event==FL_RELEASE || event==FL_HIDE) repeats=0;
    return Fl_Repeat_Button::handle(event);
  }
  static void stepField(Fl_Widget *w,void *) {
    auto &a=*static_cast<StepArrow *>(w);
    int count=a.repeats<10 ? 1 : a.repeats<25 ? 5 : 10;
    if (a.repeats<25) ++a.repeats;
    a.advance(count);
  }
  void advance(int count) {
    if (!field->active_r() || !field->visible_r()) return;
    double v=number ? number->value()
                      : std::strtod(static_cast<Fl_Input *>(field)->value(),nullptr);
    double next=std::max(low,std::min(high,v+direction*count*unit));
    if (number) {
      // Remove cumulative floating point noise without losing manual precision.
      next=std::round(next*1.0e9)/1.0e9;
      if (!number->value(next)) return;
    } else {
      auto input=static_cast<Fl_Input *>(field);
      if (next==v && *input->value()) return;
      input->value(std::to_string(int(next)).c_str());
    }
    field->do_callback();
  }
};

struct StepField {
  StepArrow *up,*down;
  int width;
  StepField(Fl_Widget *w,double lo,double hi)
    : up(new StepArrow(w,1,lo,hi)),down(new StepArrow(w,-1,lo,hi)),width(w->w()) {}
  void refresh(bool modern) {
    Fl_Widget *w=up->field;
    if (up->number) up->number->step(modern ? 0.0 : up->unit);
    // Three decimal places need the full text width at all DPI scales.
    int inputWidth=width;
    if (modern && up->unit>=0.01) inputWidth-=up->w();
    if (w->w()!=inputWidth) w->size(inputWidth,w->h());
    int mid=w->h()/2;
    for (auto arrow : {up,down}) {
      if (!modern || !w->visible()) {
        if (arrow->visible()) { arrow->deactivate(); arrow->hide(); }
        continue;
      }
      arrow->resize(w->x()+inputWidth,w->y()+(arrow==up ? 0 : mid),
                    arrow->w(),arrow==up ? mid : w->h()-mid);
      if (w->active()) arrow->activate(); else arrow->deactivate();
      arrow->show();
    }
  }
};

// FLTK can consume arrows in the embedded input or move focus in its
// parent group. Intercept only plain arrows before either has handled them.
struct ModernArrowKeys {
  Fl_Window *window,*main;
  Fl_Widget *gate;
  std::vector<StepField> *steps;
  static std::vector<ModernArrowKeys *> &owners() {
    static std::vector<ModernArrowKeys *> list;
    return list;
  }
  static Fl_Event_Dispatch previous;
  ModernArrowKeys(Fl_Window *w,Fl_Widget *enabled,Fl_Window *m=nullptr,
                  std::vector<StepField> *fields=nullptr)
    : window(w),main(m),gate(enabled),steps(fields) {
    auto &list=owners();
    list.push_back(this);
    if (list.size()==1) {
      previous=Fl::event_dispatch();
      Fl::event_dispatch(dispatch);
    }
  }
  ~ModernArrowKeys() {
    auto &list=owners();
    list.erase(std::find(list.begin(),list.end(),this));
    if (list.empty() && Fl::event_dispatch()==dispatch)
      Fl::event_dispatch(previous);
  }
  ModernArrowKeys(const ModernArrowKeys &)=delete;
  ModernArrowKeys &operator=(const ModernArrowKeys &)=delete;
  static int dispatch(int event,Fl_Window *w) {
    if (event==FL_KEYDOWN && (Fl::event_key()==FL_Up || Fl::event_key()==FL_Down)
        && !Fl::event_state(FL_SHIFT|FL_CTRL|FL_ALT|FL_META)
        && !Fl::grab() && !Fl::pushed() && (!Fl::modal() || Fl::modal()==w)) {
      Fl_Widget *focus=Fl::focus();
      if (w && focus && focus->active_r() && focus->visible_r()) {
        for (auto owner:owners()) {
          if ((w==owner->window || w==owner->main) && owner->gate->active()
              && owner->step(w,focus,Fl::event_key()==FL_Up)) return 1;
        }
      }
    }
    return previous ? previous(event,w) : Fl::handle_(event,w);
  }
  bool step(Fl_Window *w,Fl_Widget *focus,bool up) {
    if (auto choice=dynamic_cast<Fl_Choice *>(focus)) {
      if (choice->window()!=w || !choice->menu()) return false;
      const int count=choice->size()-1,delta=up ? -1 : 1;
      int i=choice->value();
      if (i<0 && up) i=count;
      for (i+=delta;i>=0 && i<count;i+=delta) {
        const Fl_Menu_Item *item=choice->menu()+i;
        if (!item->label() || !item->activevisible() || item->submenu()) continue;
        // The callback may rebuild this menu.
        choice->picked(item);
        break;
      }
      return true;
    }
    if (steps && w==window) {
      for (const auto &field:*steps) {
        auto arrow=up ? field.up : field.down;
        if (focus==arrow->field || (arrow->number && focus==&arrow->number->input)) {
          if (!arrow->active_r() || !arrow->visible_r()) return false;
          arrow->advance(1);
          return true;
        }
      }
    }
    return false;
  }
};
Fl_Event_Dispatch ModernArrowKeys::previous=nullptr;


struct LPTStrip : Fl_Button {
  struct Row { int field, first, end, mode; };
  std::vector<Row> rows;
  int height=0, fields=1, origin=0, extent=0;
  bool ready=false;
  Fl_Hold_Browser *list;
  LPTStrip() : Fl_Button(0,0,66,300) {
    tooltip("Open video mode and select LPB. Blue: pixel, green: ATTR, purple: CH.");
  }
  void draw() {
    fl_push_clip(x(),y(),w(),h());
    fl_color(FL_BACKGROUND_COLOR); fl_rectf(x(),y(),w(),h());
    fl_font(FL_HELVETICA,11);
    fl_color(FL_FOREGROUND_COLOR);
    fl_draw(ready ? "LPB" : "Plan",x()+4,y()+13);
    int dy=extent>0 ? extent : h();
    for (size_t i=0; height>0 && i<rows.size(); ++i) {
      Row r=rows[i];
      int left=x()+42+r.field*(w()-42)/fields, top=y()+origin+int(double(r.first)*dy/height);
      Fl_Color color=r.mode==4 ? FL_DARK_GREEN : (r.mode>=6 && r.mode<=10 ?
                     fl_rgb_color(140,72,194) : fl_rgb_color(30,112,185));
      fl_color(i&1 ? fl_lighter(color) : color);
      int rh=std::max(1,(int(double(r.end)*dy/height))-(int(double(r.first)*dy/height)));
      fl_rectf(left,top,(w()-42)/fields-2,rh);
      if (list->value()==int(i+1)) {
        fl_color(FL_YELLOW); fl_rect(left,top,(w()-42)/fields-2,rh);
      }
    }
    const char *names[]={"Pixel","Attr","CH"};
    for (int i=0;i<3;i++) {
      int yy=y()+h()-42+16*i;
      fl_color(i==0 ? fl_rgb_color(30,112,185) : i==1 ? FL_DARK_GREEN : fl_rgb_color(140,72,194));
      fl_rectf(x()+2,yy-9,9,9);
      fl_color(FL_FOREGROUND_COLOR); fl_draw(names[i],x()+12,yy);
    }
    fl_pop_clip();
  }
  int handle(int ev) {
    if (ev==FL_PUSH && h()>76) {
      int f=std::max(0,Fl::event_x()-x()-42)*fields/(w()-42);
      int line=int(double(Fl::event_y()-y()-origin)*height/(extent>0 ? extent : h()));
      for (size_t i=0;i<rows.size();++i)
        if (rows[i].field==f && rows[i].first<=line && line<rows[i].end) {
          list->value(int(i+1)); list->middleline(int(i+1)); break;
        }
      do_callback(); redraw(); return 1;
    }
    return Fl_Button::handle(ev);
  }
};

struct FontGrid : Fl_Group {
  Fl_Box *title,*info;
  Fl_Button *prev,*next;
  int n=0, selected=0, used=0, samples=0, lines=0;
  int columns=1, rows=1, zoom=1, freq[256]={}, variants[256]={};
  std::vector<unsigned char> pixels;
  Fl_Color inks[256];

  FontGrid() : Fl_Group(305,85,272,340) {
    box(FL_FLAT_BOX);
    title=new Fl_Box(x(),y(),w(),24,"Convert in Character mode to see tiles.");
    title->align(FL_ALIGN_INSIDE|FL_ALIGN_LEFT);
    info=new Fl_Box(x(),y()+310,w(),28);
    info->align(FL_ALIGN_INSIDE|FL_ALIGN_LEFT);
    title->labelsize(13); info->labelsize(13);
    prev=new Fl_Button(x()+218,y(),25,24,"@<");
    next=new Fl_Button(x()+247,y(),25,24,"@>");
    for (auto button:{prev,next}) {
      button->hide();
      button->callback([](Fl_Widget *w,void *data) {
        auto &g=*static_cast<FontGrid *>(data);
        g.turn(w==g.prev ? -1 : 1);
      },this);
    }
    prev->tooltip("Previous characters");
    next->tooltip("Next characters");
    end();
    tooltip("Stored pixels, most frequent colours. Click for usage and colour variants.");
    for (int i=0;i<256;++i) {
      int r,g,b;
      Ep128ImgConv::convertEPColorToRGB(i,r,g,b);
      inks[i]=fl_rgb_color((r*255+3)/7,(g*255+3)/7,b*85);
    }
  }
  int pageSize() const { return columns*rows; }
  int first() const { return selected/pageSize()*pageSize(); }
  void describe() {
    std::ostringstream s;
    if (n) {
      s<<"Code "<<selected<<"   /   "<<freq[selected]<<(freq[selected]==1 ? " cell" : " cells");
      if (variants[selected]>1) s<<"   /   "<<variants[selected]<<" variants";
    }
    if (pageSize()<n) s<<"   /   "<<zoom<<"x";
    info->copy_label(s.str().c_str());
    if (pageSize()<n) {
      prev->show(); next->show();
      if (first()) prev->activate(); else prev->deactivate();
      if (first()+pageSize()<n) next->activate(); else next->deactivate();
    } else { prev->hide(); next->hide(); }
    redraw();
  }
  void turn(int direction) {
    int start=first()+direction*pageSize();
    if (start<0 || start>=n) return;
    selected=start;
    describe();
  }
  void set(const Ep128ImgConv::ImageData *img,VideoMode v,int height) {
    n=used=0;
    if (!v.ch || !img || img->screen.empty()) {
      title->copy_label("Convert in Character mode to see tiles.");
      describe();
      return;
    }
    n=v.count; samples=v.samples(); lines=height;
    if (selected>=n) selected=0;
    // Use logical units throughout. FLTK applies the monitor scale to
    // every filled pixel rectangle. Keep at least 2x when a row fits.
    zoom=lines*2+1<=274 ? 2 : 1;
    columns=32;
    while (w()/columns<=samples*zoom) columns/=2;
    for (int c=2;c<=32;c*=2) {
      int z=std::min((w()/c-1)/samples,(274/(n/c)-1)/lines);
      if (z>zoom || (z==zoom && c<columns)) { zoom=z; columns=c; }
    }
    rows=std::min(n/columns,274/(lines*zoom+1));
    int cols=(*img)[8], size=samples*lines;
    pixels.resize(n*size);
    std::vector<int> locations[256];
    for (size_t i=0;i<img->screen.size();++i)
      locations[img->screen[i]&(n-1)].push_back(int(i));
    // Compare visible inks only. Unused palette slots and ALTIND codes
    // can differ without changing a single displayed pixel.
    const bool uniform=!(*img)[4] && !v.pairs() && !v.groups();
    std::vector<unsigned char> tile(size);
    for (int g=0;g<n;g++) {
      freq[g]=int(locations[g].size());
      variants[g]=0;
      if (!freq[g]) continue;
      ++used;
      std::map<std::vector<unsigned char>,int> counts;
      const unsigned char *winner=tile.data();
      int best=0;
      for (int i:locations[g]) {
        int left=i%cols*samples, top=i/cols*lines;
        for (int y=0;y<lines;y++) for (int x=0;x<samples;x++)
          tile[y*samples+x]=img->getPixelColor(left+x,top+y);
        if (uniform || freq[g]==1) break;
        auto it=counts.lower_bound(tile);
        if (it==counts.end() || it->first!=tile)
          it=counts.emplace_hint(it,tile,0);
        if (++it->second>best) {
          best=it->second;
          winner=it->first.data();
        }
      }
      std::copy_n(winner,size,pixels.begin()+g*size);
      variants[g]=std::max(1,int(counts.size()));
    }
    std::ostringstream s;
    s<<"CH"<<n<<"   "<<samples<<" x "<<lines<<" px   "<<used<<" used";
    if (pageSize()>=n) s<<"   /   "<<zoom<<"x";
    title->copy_label(s.str().c_str());
    describe();
  }
  void draw() {
    Fl_Group::draw();
    if (!n) return;
    int dx=w()/columns, dy=274/rows;
    int width=samples*zoom, height=lines*zoom;
    for (int i=0;i<pageSize() && first()+i<n;i++) {
      int g=first()+i;
      int xx=x()+dx*(i%columns)+(dx-width)/2;
      int yy=y()+28+dy*(i/columns)+(dy-height)/2;
      if (freq[g]) {
        const auto *p=pixels.data()+g*samples*lines;
        for (int j=0;j<lines;j++) for (int k=0;k<samples;k++) {
          fl_color(inks[*p++]);
          fl_rectf(xx+k*zoom,yy+j*zoom,zoom,zoom);
        }
      } else { fl_color(FL_DARK2); fl_rect(xx,yy,width,height); }
      if (g==selected) {
        fl_color(FL_SELECTION_COLOR);
        fl_rect(xx-(dx>width+1),yy-(dy>height+1),
                width+1+(dx>width+1),height+1+(dy>height+1));
      }
    }
  }
  int handle(int ev) {
    if (n && ev==FL_MOUSEWHEEL && pageSize()<n && Fl::event_dy()) {
      turn(Fl::event_dy()<0 ? -1 : 1);
      return 1;
    }
    if (ev==FL_PUSH && n) {
      int xx=Fl::event_x()-x(), yy=Fl::event_y()-y()-28;
      if (xx>=0 && xx<w() && yy>=0 && yy<274) {
        int column=xx/(w()/columns), row=yy/(274/rows);
        int g=first()+row*columns+column;
        if (column<columns && row<rows && g<n) { selected=g; describe(); }
        return 1;
      }
    }
    return Fl_Group::handle(ev);
  }
};

struct VideoPanel : Fl_Group {
  ImageConvConfig previewSettings;
  bool liveConversion=false, automaticPreview=false;
  Fl_Box *effectiveRows=nullptr;
  bool superseded(const ImageConvConfig &current) const {
    return liveConversion && previewSettings.revision!=current.revision;
  }
  std::chrono::steady_clock::time_point nextProgress;
  std::shared_ptr<Ep128ImgConv::ModernPreviewCache> cache;
  // Retain one opposite-field CH result for A/B comparisons. Store the
  // report with the actual image; the RGB preview is rebuilt on demand.
  struct Result {
    Ep128ImgConv::ImageConvSettings settings{};
    Ep128ImgConv::ConversionReport report;
    bool matches(const ImageConvConfig &c) const {
      auto key=[](const Ep128ImgConv::ImageConvSettings &c) {
        return std::tie(c.outputFormat,c.conversionType,c.width,c.height,
          c.borderColor,c.paletteResolution,c.conversionQuality,c.colorErrorScale,
          c.ditherType,c.ditherDiffusion,c.scaleMode,c.scaleX,c.scaleY,c.offsetX,c.offsetY,
          c.yMin,c.yMax,c.colorSaturationMult,c.gammaCorrection,c.fixBias,c.noInterpolation,
          c.halfWidth,c.halfHeight,c.skipBiasColors,c.bayerSize,c.characterHeight,c.characterReserve,
          c.modernFilter,c.modernFit,c.modernPalette,c.modernStep,c.modernBudget,c.modernRanges);
      };
      return key(settings)==key(c) &&
          std::equal(settings.paletteColors,settings.paletteColors+8,c.paletteColors);
    }
  } activeResult, alternateResult, manualSettings;
  std::unique_ptr<Ep128ImgConv::CharacterSource> imported;
  std::string importPath;
  Result importSettings;
  bool useImport(const ImageConvConfig &c) {
    if(!imported || !c.modern)return false;
    importSettings.settings.outputFormat=c.outputFormat;
    return importSettings.matches(c);
  }
  Ep128ImgConv::CharacterSheet baseline,manual;
  bool manualDirty=false;
  bool hasManual(const ImageConvConfig &c) {
    if(!c.modern || manual.map.empty())return false;
    manualSettings.settings.outputFormat=c.outputFormat;
    return manualSettings.matches(c);
  }
  std::unique_ptr<Ep128ImgConv::ImageData> alternate;
  void invalidate() {
    cache.reset();
    alternate.reset();
    activeResult.settings.modern=false;
  }
  // Detect edits by other programs even when the path stays the same.
  // Pasted images are held by FLTK until imageSourceChanged().
  uint64_t sourceSize=0, sourceTime=0;
  bool checkSource(const std::string &path) {
    uint64_t bytes, stamp;
#ifdef WIN32
    std::vector<wchar_t> name(path.size()+1);
    Ep128Emu::convertUTF8(name.data(),path.c_str(),name.size());
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!GetFileAttributesExW(name.data(),GetFileExInfoStandard,&info)) return false;
    bytes=(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
    stamp=(uint64_t(info.ftLastWriteTime.dwHighDateTime)<<32)|info.ftLastWriteTime.dwLowDateTime;
#else
    struct stat info;
    if (stat(path.c_str(),&info)!=0) return false;
    bytes=info.st_size;
    stamp=uint64_t(info.st_mtime)*1000000000;
# if defined(__APPLE__)
    stamp+=info.st_mtimespec.tv_nsec;
# elif defined(__linux__) || defined(__FreeBSD__)
    stamp+=info.st_mtim.tv_nsec;
# endif
#endif
    if (sourceSize!=bytes || sourceTime!=stamp) invalidate();
    sourceSize=bytes; sourceTime=stamp;
    return true;
  }
  Fl_Check_Button *skip;
  Fl_Choice *matrix;
  Fl_Value_Slider *strength,*adjust[5];
  struct FieldControls {
    Fl_Value_Slider *odd;
    Fl_Check_Button *lock;
    void create(bool compact,Fl_Callback *cb,void *owner) {
      lock=compact ? new Fl_Check_Button(220,116,72,25,"Lock")
                   : new Fl_Check_Button(217,326,68,23,"Lock");
      lock->tooltip("Link both fields temporarily. Unlock to restore the previous odd weight. "
                    "Available for interlaced EP Pixel 2/4/16 and 8x1 Attribute.");
      lock->callback(cb,owner);
      odd=compact ? new Fl_Value_Slider(390,116,175,25,"Odd scale")
                  : new Fl_Value_Slider(25,350,255,24,"Odd colour error scale");
      odd->align(compact ? FL_ALIGN_LEFT : FL_ALIGN_TOP_LEFT);
      odd->type(FL_HOR_NICE_SLIDER);
      odd->bounds(0.05,1); odd->step(0.01);
      odd->tooltip("Chroma error weight for odd lines, starting at line 1. "
                   "Lower values favour brightness over colour. Try 1.00 even and 0.25 odd. "
                   "Both fields share FIXBIAS.");
      odd->callback(cb,owner);
    }
    void refresh(const ImageConvConfig &c,bool fields) {
      bool linked=!fields || c.oddColorErrorScale<0.05;
      lock->value(linked);
      if (fields) lock->activate(); else lock->deactivate();
      odd->value(linked ? c.colorErrorScale : c.oddColorErrorScale);
      if (linked) odd->deactivate(); else odd->activate();
    }
  } tuneFields,videoFields;
  const char *keys[5]={"yMin","yMax","gammaCorrection","colorSaturationMult","colorErrorScale"};
  Fl_Group *tune;
  FontGrid *grid;
  // Session-only snapshots. Save before updateConfigWindow normalizes the
  // next mode, so restrictions there cannot erase the previous selection.
  struct Settings {
    int mode=-1, output=0, lines=0;
    bool horizontal=false, vertical=false, skip=false;
    void save(const ImageConvConfig &c) {
      VideoMode v(c.conversionType);
      mode=v.id; output=c.outputFormat;
      lines=v.ch ? c.characterHeight : c.blockHeight;
      horizontal=c.halfWidth; vertical=c.halfHeight; skip=c.skipBiasColors;
    }
    void restore(ImageConvConfig &c) const {
      VideoMode v(mode);
      c.conversionType=mode; c.outputFormat=output;
      if (v.ch) c.characterHeight=lines;
      if (v.block || v.base==6) c.blockHeight=lines;
      c.halfWidth=horizontal; c.halfHeight=vertical; c.skipBiasColors=skip;
    }
  };
  struct Machine {
    Settings modes[3];
    int last=0, palette=-1;
    void save(const ImageConvConfig &c) {
      VideoMode v(c.conversionType);
      last=v.ch ? 2 : (v.block || v.base==6 ? 1 : 0);
      modes[last].save(c);
      palette=c.modernPalette;
    }
    void restore(ImageConvConfig &c,bool tvc) const {
      c.modernPalette=tvc ? 0 : palette;
      if (modes[last].mode>=0) modes[last].restore(c);
      else {
        c.conversionType=tvc ? 8 : 2;
        c.outputFormat=tvc ? 11 : 0;
        c.halfWidth=c.halfHeight=false;
      }
    }
  };
  struct History {
    Machine machine[2];
    // A linked preset stores zero. Keep the independent weight only
    // for comparisons in this session, never across preset loads.
    double previousOdd=0;
    bool lockOutputRatio=true;
    // All Modern families share the user's last explicit choice. Only
    // remember an ordered method while ATTR temporarily uses Stucki.
    int deferredDither=-1;
    void resolveDither(ImageConvConfig &c,const VideoMode &mode) {
      const int stucki=2;
      if (c.ditherType!=stucki) deferredDither=-1;
      if (mode.block || mode.base==6) {
        if (c.ditherType>=4) {
          deferredDither=c.ditherType;
          c.ditherType=stucki;
        }
      } else if (deferredDither>=0) {
        c.ditherType=deferredDither;
        deferredDither=-1;
      }
    }
    int lastModern=-1, lastClassic=2;
    void save(const ImageConvConfig &c) {
      lastModern=VideoMode(c.conversionType).tvc;
      machine[lastModern].save(c);
    }
  } history;
  double sourceAspect=0;
  int pixelRepeat=1;
  // Anchor the physical display ratio in columns and lines per field.
  // Never feed a rounded result back into the next proportional edit.
  int ratioWidth=0,ratioHeight=0;
  static int heightStep(const ImageConvConfig &c) {
    return c.outputFormat>=7 && c.outputFormat<=9 ? 9 :
           VideoMode(c.conversionType).fieldAlignment(c);
  }
  void rememberRatio(const ImageConvConfig &c) {
    ratioWidth=c.width;
    ratioHeight=c.height-c.height%heightStep(c);
  }
  void resizeOutput(ImageConvConfig &c,bool widthChanged,int value) const {
    c[widthChanged ? "width" : "height"]=value;
    if (c.width<=0 || c.height<=0 || ratioWidth<=0 || ratioHeight<=0) return;
    const int dy=heightStep(c);
    if (widthChanged) {
      int divisor=ratioWidth*dy;
      int units=(c.width*ratioHeight+divisor/2)/divisor;
      c["height"]=std::max(1,std::min(16384/dy,units))*dy;
    } else {
      VideoMode mode(c.conversionType);
      int dx=mode.block && mode.base==9 ? 2 : 1;
      int h=c.height-c.height%dy;
      if (!h) return;
      int divisor=ratioHeight*dx;
      int units=(h*ratioWidth+divisor/2)/divisor;
      c["width"]=std::max(1,std::min(255/dx,units))*dx;
    }
  }
  std::string encodedSize, resultStatus;
  std::vector<unsigned char> sfx;
  bool pendingSFX=false;
  std::chrono::steady_clock::time_point sfxDeadline;
  void queueSFX(const ImageConvConfig &c) {
    sfx.clear();
    pendingSFX=c.modern && c.outputFormat==18;
    sfxDeadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(220);
  }
  void setSFXStatus(const std::string &text) {
    size_t first=resultStatus.find('\n');
    if (first==std::string::npos) return;
    size_t end=resultStatus.find('\n',++first);
    resultStatus.replace(first,end-first,"SFX "+text);
  }
  // Share the writer's actual display list, including sync LPBs and padding.
  std::vector<unsigned char> programSize(const Ep128ImgConv::ImageData &img,
                                         const ImageConvConfig &c) {
    int total=0;
    auto lpt=Ep128ImgConv::programLPT(img,&total);
    int loader=Ep128ImgConv::programStart()-256;
    std::ostringstream s;
    s<<"Program "<<total<<" B";
    if (c.outputFormat==18 || (!c.noCompress && total>0xBF10)) s<<" before compression";
    s<<" = Picture data "<<total-loader-16<<" B + Loader "<<loader<<" B + Header 16 B";
    encodedSize=s.str();
    return lpt;
  }
  Fl_Choice *target,*family,*colors,*count,*bitmap;
  std::vector<StepField> steps;
  ModernArrowKeys arrowKeys;
  Fl_Int_Input *height,*reserve;
  Fl_Button *autoSize=nullptr,*autoHeight;
  Fl_Check_Button *horizontal,*vertical,*interlace;
  Fl_Box *memory,*summary,*trimWarning,*current=nullptr;
  Fl_Hold_Browser *list;
  LPTStrip *strip;
  int outputs[19]={};
  VideoPanel(Fl_Window *options, Fl_Window *main, Fl_Callback *cb, void *owner)
    : Fl_Group(10,70,580,370,"Video mode"),arrowKeys(options,this,main,&steps) {
    family=new Fl_Choice(125,82,175,25,"Mode");
    colors=new Fl_Choice(390,82,175,25,"Colours");
    count=new Fl_Choice(125,116,175,25,"Font");
    count->add("CH64|CH128|CH256");
    height=new Fl_Int_Input(390,116,85,25,"Height");
    height->when(FL_WHEN_RELEASE | FL_WHEN_ENTER_KEY);
    horizontal=new Fl_Check_Button(24,151,190,25,"Half horizontal");
    vertical=new Fl_Check_Button(220,151,170,25,"Half vertical");
    interlace=new Fl_Check_Button(400,151,140,25,"Interlace");
    bitmap=new Fl_Choice(390,82,175,25,"Bitmap");
    bitmap->add("TVC 4 colours|TVC 16 colours");
    bitmap->tooltip("TVC pixel mode. Each 8 x N block still uses at most two colours.");
    memory=new Fl_Box(24,179,550,78);
    memory->align(FL_ALIGN_INSIDE|FL_ALIGN_LEFT|FL_ALIGN_WRAP);
    list=new Fl_Hold_Browser(24,275,550,150,"Field / scanlines / mode / flags / program LD1 LD2 / palette");
    list->align(FL_ALIGN_TOP_LEFT); list->textfont(FL_COURIER); list->textsize(12);
    skip=new Fl_Check_Button(24,116,195,25,"Skip FIXBIAS colours");
    skip->tooltip("Keep 16-colour layout and use only programmable indices 0 to 7.");
    autoHeight=new Fl_Button(485,116,80,25,"Auto");
    autoHeight->callback(cb,owner);
    trimWarning=new Fl_Box(24,235,550,20);
    trimWarning->align(FL_ALIGN_INSIDE|FL_ALIGN_LEFT);
    trimWarning->labelcolor(fl_rgb_color(196,32,32));
    trimWarning->hide();
    videoFields.create(true,cb,owner);
    reserve=new Fl_Int_Input(125,151,85,25,"Reserve");
    reserve->when(FL_WHEN_RELEASE | FL_WHEN_ENTER_KEY);
    reserve->tooltip("Leave up to a quarter of the font free for manual edits. "
                     "Free slots rotate across ALTIND groups and 64-character blocks. Font size stays unchanged.");
    reserve->callback(cb,owner);
    end(); hide();
    tune=new Fl_Group(10,70,580,370,"Tune");
    const char *names[]={"Black level","White level","Gamma","Saturation","Colour error scale"};
    double low[]={-0.5,0,0.25,0,0.05}, high[]={1,2,4,8,1};
    for (int i=0;i<5;i++) {
      auto a=adjust[i]=new Fl_Value_Slider(25,105+49*i,255,24,names[i]);
      a->align(FL_ALIGN_TOP_LEFT); a->type(FL_HOR_NICE_SLIDER);
      a->bounds(low[i],high[i]); a->step(0.01); a->callback(cb,owner);
    }
    adjust[4]->tooltip("Chroma error weight for both fields, or for even lines when unlocked.");
    tuneFields.create(false,cb,owner);
    strength=new Fl_Value_Slider(25,399,255,24,"Dither strength (%)");
    strength->align(FL_ALIGN_TOP_LEFT);
    strength->type(FL_HOR_NICE_SLIDER);
    strength->bounds(0,100); strength->step(1);
    strength->tooltip("Shared with Diffusion on General. Zero disables dithering.");
    strength->callback(cb,owner);
    grid=new FontGrid;
    tune->end(); tune->hide();
    Fl_Group *prior=Fl_Group::current();
    options->begin();
    target=new Fl_Choice(172,12,120,25); target->add("Enterprise|TVC");
    summary=new Fl_Box(298,12,292,25); summary->labelsize(12);
    options->end();
    main->begin(); strip=new LPTStrip; strip->list=list; main->end();
    Fl_Group::current(prior);
    Fl_Widget *items[]={target,family,colors,count,height,horizontal,vertical,interlace,bitmap,strip,list,skip};
    for (Fl_Widget *w:items) w->callback(cb,owner);
    horizontal->tooltip("EP PIXEL only: use one byte per slot (LPIXEL)");
    vertical->tooltip("EP PIXEL only: repeat each stored line twice");
    interlace->tooltip("Output height is per field. Character height counts both fields together.");
  }
  // CH menu order differs from saved and CLI mode numbers. Swapping
  // the last two entries maps in both directions.
  static int characterIndex(int i) {
    return i==4 ? 5 : i==5 ? 4 : i;
  }
  void change(Fl_Widget *w,ImageConvConfig &c) {
    VideoMode old(c.conversionType);
    if (w==tuneFields.lock || w==videoFields.lock) {
      if (!old.fieldScales(c)) return;
      if (static_cast<Fl_Check_Button *>(w)->value()) {
        if (c.oddColorErrorScale>=0.05) history.previousOdd=c.oddColorErrorScale;
        c["oddColorErrorScale"]=0.0;
      } else {
        c["oddColorErrorScale"]=history.previousOdd>=0.05
                              ? history.previousOdd : c.colorErrorScale;
      }
      return;
    }
    if (w==tuneFields.odd || w==videoFields.odd) {
      if (old.fieldScales(c) && c.oddColorErrorScale>=0.05)
        c["oddColorErrorScale"]=static_cast<Fl_Value_Slider *>(w)->value();
      return;
    }
    if (w==skip) { c["skipBiasColors"]=bool(skip->value()); return; }
    for (int i=0;i<5;i++)
      if (w==adjust[i]) { c[keys[i]]=adjust[i]->value(); return; }
    if (w==autoHeight) {
      int cell=old.smallestFont(c,sourceAspect).height;
      if (cell && cell!=c.characterHeight) c["characterHeight"]=cell;
      return;
    }
    if (w==reserve) {
      if (!old.ch) return;
      char *end=nullptr;
      long n=std::strtol(reserve->value(),&end,10);
      if (*reserve->value() && !*end)
        c["characterReserve"]=int(std::max(0L,std::min(long(old.reserveLimit()),n)));
      return;
    }
    if (w==height) {
      const char *text=height->value();
      char *end=nullptr;
      long value=std::strtol(text,&end,10);
      if (!*text || *end) return;
      int lines=int(std::max(1L,std::min(256L,value)));
      if (old.ch) c["characterHeight"]=lines;
      else if (old.base==6 || old.block) {
        c["blockHeight"]=lines;
        if (!old.tvc) c["conversionType"]=(lines==1 ? 6 : 26)+(old.fields ? 10 : 0);
      }
      return;
    }
    if (w==target || w==family) {
      history.save(c);
      if (w==target) {
        bool tvc=target->value()!=0;
        history.machine[tvc].restore(c,tvc);
        c.markChanged();
        return;
      }
      int f=family->value();
      if (f<0 || f>(old.tvc ? 1 : 2)) return;
      const Settings &saved=history.machine[old.tvc].modes[f];
      if (saved.mode>=0) {
        saved.restore(c);
        c.markChanged();
        return;
      }
    }
    {
      int f=family->value(), k=w==family ? 0 : colors->value();
      int base=k;
      if (old.tvc) base=f ? 28+bitmap->value() : 7+k;
      else if (f==1) {
        // Old 6/16 presets always mean 8x1, even if a block height was saved.
        int lines=w==family ? c.blockHeight : old.unit(c);
        base=lines==1 ? 6 : 26;
      } else if (f==2) base=40+20*count->value()+characterIndex(k);
      c.conversionType=base+(interlace->value() ? 10 : 0);
      c.halfWidth=horizontal->value()!=0;
      c.halfHeight=vertical->value()!=0;
    }
    c.markChanged();
  }
  void refresh(ImageConvConfig &c, const Ep128ImgConv::ImageData *img,
               Fl_Choice *out, Fl_Choice *dither) {
    VideoMode v(c.conversionType);
    if (c.modern) tune->activate(); else tune->deactivate();
    double values[]={c.yMin,c.yMax,c.gammaCorrection,c.colorSaturationMult,c.colorErrorScale};
    for (int i=0;i<5;i++) adjust[i]->value(values[i]);
    bool fields=v.fieldScales(c);
    tuneFields.refresh(c,fields);
    videoFields.refresh(c,fields);
    if (c.modern && !v.ch) {
      videoFields.odd->show(); videoFields.lock->show();
    } else {
      videoFields.odd->hide(); videoFields.lock->hide();
    }
    if (img || !c.modern || !v.ch)
      grid->set(c.modern ? img : nullptr,v,img ? img->cellHeight : 1);
    skip->position(v.ch ? 219 : 24,v.ch ? 151 : 116);
    skip->size(v.ch ? 178 : 195,25);
    if (v.ch && c.modern) {
      c.characterReserve=std::min(c.characterReserve,v.reserveLimit());
      reserve->value(std::to_string(c.characterReserve).c_str());
      reserve->show();
    } else reserve->hide();
    skip->value(c.skipBiasColors && v.canSkipBias());
    if (c.modern && v.canSkipBias()) skip->show(); else skip->hide();
    target->value(v.tvc);
    if (c.modern) { target->show(); summary->show(); activate(); }
    else { target->hide(); summary->hide(); deactivate(); }
    if (c.modern && !v.tvc) { strip->show(); list->show(); }
    else { strip->hide(); list->hide(); }
    family->clear();
    bool attr=v.base==6 || v.block;
    videoFields.lock->position(attr ? 195 : 220,116);
    family->add(v.tvc ? "Pixel|Attribute" : "Pixel|Attribute|Character");
    family->value(v.ch ? 2 : attr ? 1 : 0);
    colors->clear();
    colors->add(v.tvc ? "2|4|16" : v.ch ? "2|4 native|4 (2 x 2)|8 (4 x 2)|8 (2 x 4)|16" :
                "2|4|16 A|16 B|16 C|256");
    colors->value(attr ? 0 : v.tvc ? v.base-7 : v.ch ? characterIndex(v.base) : v.base);
    if (attr) colors->hide(); else colors->show();
    if (v.tvc && attr) bitmap->show(); else bitmap->hide();
    bitmap->value(v.tvc && v.base==9 ? 1 : 0);
    count->value(v.ch ? v.family-2 : 0);
    if (v.ch) count->show(); else count->hide();
    if (v.ch && c.modern) {
      auto best=v.smallestFont(c,sourceAspect);
      autoHeight->show();
      std::ostringstream hint;
      if (best.height) {
        hint<<"Minimum video data: "<<best.bytes()<<" B at "<<best.height
            <<(best.height==1 ? " line" : " lines")<<" per character.\n"
            <<"Map "<<best.map<<" B, font "<<best.font<<" B, LPT "
            <<best.lpt+best.extra<<" B";
        if (best.pad) hint<<", padding "<<best.pad<<" B";
      } else hint<<"No layout fits. Check output dimensions and memory limits.";
      autoHeight->copy_tooltip(hint.str().c_str());
      if (best.height) autoHeight->activate();
      else autoHeight->deactivate();
    } else autoHeight->hide();
    if (v.ch || attr) {
      height->Fl_Widget::position(v.ch ? 390 : 125,116);
      height->value(std::to_string(v.unit(c)).c_str());
      height->tooltip(v.ch ? "Character height in lines (1-256)" :
                      "Two colours per 8 x N block. Height in lines (1-256).");
      height->show();
    } else height->hide();
    horizontal->value(c.halfWidth); vertical->value(c.halfHeight);
    interlace->value(v.fields);
    if (v.pixel) { horizontal->show(); vertical->show(); }
    else { horizontal->hide(); vertical->hide(); }
    out->clear();
    int n=0;
    // Keep saved IDs stable while grouping the two program formats.
    for (int slot=0;slot<19;slot++) {
      int i=slot==0 ? 0 : slot==1 ? 18 : slot-1;
      // The GUI offers RAW + LPT only. The CLI also accepts legacy -outfmt 6.
      if (c.modern ? (i==10 || !v.accepts(c,i)) : i>=17) continue;
      out->add(ImageConvConfig::getOutputFormatName(i));
      outputs[n]=i;
      if (i==c.outputFormat) out->value(n);
      ++n;
    }
    dither->clear();
    for (int i=0;ImageConvConfig::getDitherName(i);++i) {
      if (c.modern && (v.block || v.base==6) && i>=4) break;
      dither->add(ImageConvConfig::getDitherName(i));
    }
    dither->value(c.ditherType);
    encodedSize.clear();
    if (img && !c.modern && !c.outputFormat) {
      try { programSize(*img,c); }
      catch (const std::exception &e) { encodedSize=e.what(); }
    }
    if (c.modern) describe(c,v,img);
  }
  void describe(const ImageConvConfig &c, VideoMode v, const Ep128ImgConv::ImageData *img) {
    list->clear(); strip->rows.clear(); strip->redraw();
    int fields=v.fields ? 2 : 1;
    int h=img ? (*img)[6]+256*(*img)[7] : c.height;
    int cols=img ? (*img)[8] : c.width;
    int step=v.unit(c);
    if (!img && sourceAspect>0 && ((cols<=0)!=(h<=0))) {
      VideoMode::fit(cols,h,sourceAspect);
      int align=v.fieldAlignment(c);
      if (c.height<=0) h-=h%align;
      if (v.block && v.base==9 && c.width<=0) cols-=cols&1;
    }
    int requested=c.height;
    bool cells=v.ch || v.block;
    if (cells && c.width<=0 && requested>0 && sourceAspect>0) {
      int width=c.width;
      VideoMode::fit(width,requested,sourceAspect);
    }
    std::string warning;
    if (cells && requested>0) {
      int used=requested-requested%v.fieldAlignment(c);
      if (used!=requested) {
        if (!img) h=used;
        if (!used) warning="No complete cell fits. Choose a smaller cell height.";
        else warning="Using "+std::to_string(used)+" of "+std::to_string(requested)
            +(fields==2 ? " lines per field" : " lines")+" (bottom cropped)";
      }
    }
    memory->size(550,warning.empty() ? 78 : 56);
    if (warning.empty()) trimWarning->hide();
    else { trimWarning->copy_label(warning.c_str()); trimWarning->show(); }
    strip->height=h; strip->fields=fields; strip->ready=false;
    if (!warning.empty() && h==0) {
      memory->copy_label("Cell taller than output");
      summary->copy_label("No complete cell"); return;
    }
    if (v.block && v.base==9 && (cols&1) && cols>0) {
      memory->copy_label("TVC 16-colour blocks require an even width");
      summary->copy_label("Choose an even width"); return;
    }
    if (cols>255 || h>6144) {
      memory->copy_label("Output dimensions out of range");
      summary->copy_label("Check image size"); return;
    }
    if (cols<1 || h<1 || (h*fields)%step || (!v.tvc && cols>46 && (VideoMode::program(c.outputFormat) || c.outputFormat==17))) {
      std::string why="LPT width exceeds 46";
      if (cols<1 || h<1) why="Automatic dimensions pending";
      else if ((h*fields)%step) {
        int align=v.fieldAlignment(c);
        int limit=VideoMode::program(c.outputFormat) ? 288 : 6144;
        int closest=std::max(1,std::min(limit/align,(h+align/2)/align))*align;
        why="Output H must be a multiple of "+std::to_string(align);
        summary->copy_label(why.c_str());
        why+=". Try H = "+std::to_string(closest)+(v.fields ? " per field." : ".");
        memory->copy_label(why.c_str()); return;
      }
      memory->copy_label(why.c_str()); summary->copy_label(why.c_str()); return;
    }
    int rows=h*fields, stride=cols*((v.pixel && c.halfWidth) || v.ch || v.base==6 ? 1 : 2);
    int start=VideoMode::program(c.outputFormat) ? Ep128ImgConv::programStart() : 0;
    VideoMode::CharacterLayout ch={};
    if (v.ch) ch=v.layout(cols,h,step,start);
    int body=v.ch ? ch.map : stride*rows/(v.pixel && c.halfHeight ? 2 : 1);
    int aux=v.ch ? ch.font : v.base==6 ? cols*rows/step : 0;
    int mode=v.ch ? (v.count==64 ? 10 : v.count==128 ? 8 : 6) :
             v.base==6 ? 4 : c.halfWidth ? 14 : 2;
    std::vector<unsigned char> data;
    if (!v.tvc && img && cols<=46) {
      if (VideoMode::program(c.outputFormat)) {
        try {
          auto all=programSize(*img,c);
          for (size_t i=0;i<all.size();i+=16)
            if (all[i+4] || all[i+5])
              data.insert(data.end(),all.begin()+i,all.begin()+i+16);
        } catch (const std::exception &e) {
          encodedSize=e.what();
          memory->copy_label(e.what()); summary->copy_label("EP Program exceeds limits");
          return;
        }
      } else if (c.outputFormat==17) {
        auto files=Ep128ImgConv::makeModernBundle("preview",*img);
        size_t bytes=0;
        std::ostringstream parts;
        for (auto &file:files) {
          size_t n=file.data.size();
          parts<<(bytes ? " + " : "")<<(file.path=="preview.bin" ? (v.ch ? "Map" : "Bitmap") :
                 file.path=="preview.lpt" ? "LPT" : file.path=="preview.fnt" ? "Font" :
                 file.path=="preview.atr" ? "Attributes" : "FIXBIAS")<<" "<<n<<" B";
          bytes+=n;
          if (file.path=="preview.lpt") data.swap(file.data);
        }
        encodedSize="Raw "+std::to_string(bytes)+" B = "+parts.str();
      }
      strip->ready=!data.empty();
    }
    int plan=c.modernPalette<0 ? c.paletteResolution : c.modernPalette;
    int run=c.halfHeight ? 2 :
            !plan || v.base==5 ? 256 : plan==1 ? std::min(256,c.modernStep) : 1;
    size_t pos=0;
    for (int f=0;!v.tvc && f<fields;++f) {
      int index=0;
      for (int y=0;y<h;) {
        int length=v.ch || (v.block && step>1) ? VideoMode::blockLines(step,fields,f,index++) :
                   std::min(h-y,run);
        std::ostringstream detail;
        if (pos+16<=data.size()) {
          uint8_t bytes[16];
          std::copy(data.begin()+pos,data.begin()+pos+16,bytes);
          auto lp=Ep128Emu::decodeNickLPTEntry(uint16_t(pos),bytes);
          pos+=16; length=lp.lines; mode=lp.modeByte&14;
          detail<<" V"<<lp.vres<<" LM"<<int(lp.leftMargin)<<" RM"<<int(lp.rightMargin)
                <<" ALT"<<lp.altInd0<<lp.altInd1<<" "<<std::hex<<std::setfill('0');
          if (VideoMode::program(c.outputFormat))
            detail<<std::setw(4)<<lp.ld1<<" "<<std::setw(4)<<lp.ld2<<" ";
          for (int k=0;k<8;++k) detail<<std::setw(2)<<int(lp.palette[k])<<" ";
        }
        strip->rows.push_back({f,y,y+length,mode});
        std::ostringstream desc;
        desc<<f<<" "<<y<<"-"<<y+length-1<<" "<<Ep128Emu::nickLPTVideoModeName(mode>>1)
            <<detail.str();
        list->add(desc.str().c_str()); y+=length;
      }
    }
    int lpt=int(strip->rows.size())*16;
    int extra=VideoMode::program(c.outputFormat) ? fields*(h<288 ? 96 : 80) : 0;
    if (v.ch && strip->ready && data.size()==size_t(ch.lpt)) {
      body=0;
      // The even and odd LPBs share their map except for one-line cells.
      size_t size=step==1 ? data.size() : data.size()/fields;
      for(size_t i=0;i<size;i+=16)body+=(data[i+3]&63)-data[i+2];
      ch.map=body;
      if(start)ch.pad=(-(start+body+ch.lpt+ch.extra))&(v.count-1);
    }
    int pad=ch.pad;
    int total=v.ch ? ch.bytes() : body+aux+lpt+extra;
    std::ostringstream detail,top;
    bool estimate=!strip->ready && !v.tvc && !v.ch && !v.block && !c.halfHeight && plan!=0;
    int samples=v.pixelsPerColumn(c.halfWidth);
    top<<cols*samples<<" x "<<(c.halfHeight ? rows/2 : rows)<<" px   "<<(estimate ? "~" : "")<<total<<" B";
    detail<<(v.ch ? "Map " : "Bitmap ")<<body<<" B";
    if (aux) detail<<(v.ch ? "   Font " : "   Attributes ")<<aux<<" B";
    if (!v.tvc) detail<<"   LPBs "<<strip->rows.size()<<" x 16 B   Other LPT "<<extra<<" B";
    detail<<"\n"<<(strip->ready ? "Encoded" : estimate ? "Estimated" : "Planned")
          <<" data "<<total<<" B";
    if (start) {
      detail<<"   Padding "<<pad<<" B   Loader "<<start-256<<" B";
      int room=0xFD30-(start-240)-total;
      detail<<"\nProgram budget: "<<(room<0 ? "over by " : "free ")<<std::abs(room)<<" B";
    } else if (v.ch) detail<<"   Font alignment "<<v.count<<" B";
    if (!v.tvc && total>65536) detail<<"   Exceeds VRAM!";
    if (!v.tvc && VideoMode::program(c.outputFormat) && h>288) detail<<"   Max. 288 lines per field";
    if (v.tvc) detail<<"\nTVC bitmap, 16 KiB per video page";
    memory->copy_label(detail.str().c_str()); summary->copy_label(top.str().c_str());
  }
};
}
