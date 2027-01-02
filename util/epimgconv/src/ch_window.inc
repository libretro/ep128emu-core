// SPDX-License-Identifier: GPL-2.0-or-later
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Image.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Radio_Round_Button.H>
#include <FL/Fl_Return_Button.H>
#include <memory>
#include <cstdio>

namespace {
using Ep128ImgConv::CharacterSheet;
using Ep128ImgConv::CharacterDocument;

struct CharacterWindow : Fl_Double_Window {
  enum { stripSize=32, stripPitch=52, stripHeight=2*stripPitch+stripSize+4,
         pairWidth=52, pairHeight=40 };
  // All glyphs in a document share the same NICK pixel geometry.
  // Cache rounded pixel boundaries for each preview size, including exact
  // integer zooms. Reserve at least one column per source pixel.
  struct ThumbnailLayout {
    int x[9],y[pairHeight+1],source[pairHeight+1],rows;
    ThumbnailLayout(const CharacterDocument &doc,int aspect,int width,int height){
      int unit=aspect*doc.w;
      int pw=std::min(width,std::max(doc.w,(height*unit+doc.h/2)/doc.h));
      int ph=std::min(height,(width*doc.h+unit/2)/unit);
      for(int k=0;k<=doc.w;k++)
        x[k]=(width-pw)/2+(k*pw+doc.w/2)/doc.w;
      rows=std::min(doc.h,ph);
      for(int r=0;r<=rows;r++){
        y[r]=(height-ph)/2+(r*ph+rows/2)/rows;
        source[r]=r*doc.h/rows;
      }
    }
  };
  CharacterDocument d;
  const ThumbnailLayout stripLayout,pairLayout;
  const CharacterSheet &original;
  CharacterSheet before;
  std::vector<CharacterSheet> undo,redo;
  std::vector<int> count,order;
  std::vector<unsigned char> clip;
  std::vector<double> errors;
  std::vector<bool> changed;
  Fl_Color rgb[256];
  uchar greys[16];
  int cell=0,anchor=0,brush=0,left=1,right=0,clipW=0,clipH=0;
  int hover=-1,context=0;
  bool shiftHeld=false;
  int zoom=0,panX=0,panY=0,page=0,scroll=0;
  int drag=0,mx=0,my=0,paintInk=0,lastX=-1,lastY=-1;
  bool accepted=false,planning=false;
  std::string info;
  Fl_Button *help,*choose,*cancel,*rowInks,*paint,*grid,*usage,*heat,*back,*forward,*unique,*release,*preview;
  Fl_Button *yes,*no,*apply,*reset,*prev,*next;
  Fl_Choice *filter;
  ModernArrowKeys keys{this,this};
  int side() const {return w()-262;}
  int bottom() const {return h()-229;}
  // FLTK uses logical coordinates. Round the boundaries once, with
  // the inverse rounding for pointer hits and nearest-neighbour sampling.
  struct Axis {
    int samples,cell,size,origin;
    int edge(int i) const {
      return int((static_cast<long long>(i)*size+samples-1)/samples);
    }
    int sample(int pos) const {return int(static_cast<long long>(pos)*samples/size);}
    int grid(int i) const {return origin+edge(i*cell);}
    int span(int i) const {return grid(i+1)-grid(i);}
    int hit(int pos) const {
      return pos<origin || pos>=origin+size ? -1 : sample(pos-origin)/cell;
    }
  };
  double fitScale() const {
    // Preserve at least one logical pixel per scanline for editing.
    return std::max(d.mode.fields?1.:.5,std::min(48.,std::min(
        double(side()-20)/(16*d.cols),
        double(bottom()-55)/(d.rows*d.h*(d.mode.fields?1:2)))));
  }
  Axis axis(bool horizontal) const {
    int available=horizontal?side()-20:bottom()-55;
    int units=horizontal?16*d.cols:d.rows*d.h*(d.mode.fields?1:2);
    int size=zoom?zoom*units:int(units*fitScale()+.5);
    int start=(horizontal?10:45)+std::max(0,(available-size)/2);
    return {horizontal?d.cols*d.w:d.rows*d.h,horizontal?d.w:d.h,
            size,start-(horizontal?panX:panY)};
  }
  int sx() const {return side()+12;}
  int sy() const {return 102;}
  int aspect() const {return (8/d.w)*(d.mode.fields?2:1);}
  int gridHeight() const {return bottom()-sy()-118-(d.selector()?84:0);}
  int scale() const {return std::max(3,std::min(224/(aspect()*d.w),gridHeight()/d.h));}
  int lines() const {return std::min(d.h,gridHeight()/scale());}
  int pairTop() const {return bottom()-181;}
  int codeFor(int glyph) const {return glyph|(brush&d.selector()&~(d.n-1));}
  void cycleColour(){
    std::array<int,4> codes;
    int n=d.variants(brush,context/d.cols,codes);
    for(int i=0;n>1 && i<n;i++)if(codes[i]==brush){
      brush=codes[(i+1)%n];
      setPaint(true);
      break;
    }
  }
  void track(int index){
    if(index==hover)return;
    hover=index;
    if(index>=0)context=index;
    redraw();
  }
  int pageSize() const {return (w()-20)/38*3;}
  int col() const {return cell%d.cols;}
  int row() const {return cell/d.cols;}
  int current() const {return d.sheet.map[cell];}
  static void state(Fl_Widget *a,bool enabled) {if(enabled)a->activate();else a->deactivate();}
  enum Kind { Command, Option, Mode };
  Fl_Button *button(int x,int width,const char *label,const char *tip,Kind kind=Command) {
    Fl_Button *b;
    if(kind==Command)b=new Fl_Button(x,8,width,27,label);
    else if(kind==Mode)b=new Fl_Radio_Round_Button(x,8,width,27,label);
    else b=new Fl_Check_Button(x,8,width,27,label);
    b->labelsize(13);
    b->tooltip(tip);b->callback(action,this);return b;
  }
  CharacterWindow(const Ep128ImgConv::ImageData &im,const ImageConvConfig &cfg,
                  const CharacterSheet &base)
    : Fl_Double_Window(1040,750,"Character & map editor"),d(im,cfg),
      stripLayout(d,aspect(),stripSize,stripSize),pairLayout(d,aspect(),pairWidth,pairHeight),
      original(base) {
    size_range(950,620);
    for(int k=0;k<256;k++){
      int r,g,b;Ep128ImgConv::convertEPColorToRGB(k,r,g,b);
      rgb[k]=fl_rgb_color((r*255+3)/7,(g*255+3)/7,(b*255+1)/3);
    }
    // Reserve black for padding. Keep at least 20% grey in dense ramps.
    for(int k=0;k<16;k++){
      int i=std::min(k,d.inks-1);
      greys[k]=uchar(d.inks<=4 ? (255*(i+1)+d.inks/2)/d.inks
                               : 51+(204*i+(d.inks-1)/2)/(d.inks-1));
    }
    brush=current();
    choose=button(10,66,"Select","Click the map to edit a character. Drag to select a rectangle.",Mode);
    paint=button(76,62,"Paint","Click or drag on the map to place the chosen glyph.",Mode);
    choose->value(1);
    grid=button(151,52,"Grid","Show cell boundaries",Option);
    usage=button(207,62,"Usage","Highlight every occurrence of this physical glyph",Option);
    heat=button(273,55,"Error","Show cell error against the resampled source",Option);
    preview=button(332,74,"Preview","Hide map overlays",Option);
    unique=button(420,115,"Make unique","Edit only the selected cell. If the font is full, review a replacement first.");
    release=button(539,88,"Free slot","Preview replacing the least costly compatible glyph");
    reset=button(631,78,"Original","Restore the original map and font. Undo is available.");
    back=button(724,59,"Undo","Ctrl+Z");
    forward=button(787,59,"Redo","Ctrl+Y");
    help=button(865,78,"Help","F1: show editing instructions on the map",Option);
    apply=button(w()-177,79,"Apply","Close the editor and preview your changes. Use Save Result to save them.");
    cancel=button(w()-94,84,"Cancel","Leave the converter unchanged");
    apply->position(w()-177,h()-34);cancel->position(w()-94,h()-34);
    yes=button(420,146,"Accept change","Commit the highlighted replacements");
    no=button(570,108,"Discard","Cancel this proposal");
    yes->hide();no->hide();
    filter=new Fl_Choice(12,bottom()+8,155,25);
    filter->add("All glyphs|Used|Free|By frequency");filter->value(0);filter->callback(action,this);
    prev=button(174,38,"<","Previous codes");
    next=button(216,38,">","Next codes");
    rowInks=button(263,100,"Row inks","Show glyphs in the palette of the last map row under the pointer",Option);
    rowInks->position(263,bottom()+8);
    auto area=new Fl_Box(940,60,10,60);area->hide();
    end();resizable(area);set_modal();
    prev->position(174,bottom()+8);next->position(216,bottom()+8);
    callback(closeWindow,this);
    if(Fl::h()<790)size(w(),std::max(620,Fl::h()-45));
    rebuild();
  }
  void resize(int X,int Y,int W,int H) override {
    bool resized=W!=w() || H!=h();
    Fl_Double_Window::resize(X,Y,W,H);
    if(!resized || !children())return;
    apply->resize(w()-177,h()-34,79,27);
    cancel->resize(w()-94,h()-34,84,27);
    updatePage();
    rowInks->resize(263,bottom()+8,100,25);
    filter->resize(12,bottom()+8,155,25);
    prev->resize(174,bottom()+8,38,25);next->resize(216,bottom()+8,38,25);
    scroll=std::min(scroll,std::max(0,d.h-lines()));
    if(zoom && zoom<=fitScale())zoom=0;
    hover=-1;clampPan();redraw();
  }
  void clampPan(){
    panX=std::max(0,std::min(panX,axis(true).size-side()+20));
    panY=std::max(0,std::min(panY,axis(false).size-bottom()+55));
  }
  bool confirmLoss(bool restore) {
    // Cancel returns to the sheet at entry, Original to the conversion.
    // These can differ after an earlier Apply.
    if(restore ? original==d.sheet :
       (d.sheet.map==d.im.screen && d.sheet.font==d.im.glyphs))return true;
    Fl_Double_Window question(390,128,restore?"Restore original?":"Discard edits?");
    question.color(color());
    Fl_Box message(12,10,366,68,restore ?
      "Replace the current map and font with the original?\nYou can undo this while the editor stays open." :
      "Discard the changes made since opening the editor?\nClosing will also clear the undo history.");
    message.align(FL_ALIGN_CENTER|FL_ALIGN_INSIDE|FL_ALIGN_WRAP);
    Fl_Button discard(14,86,158,30,restore?"Restore original":"Discard changes");
    Fl_Return_Button keep(185,86,191,30,"Keep editing");
    bool confirmed=false;
    discard.callback([](Fl_Widget *w,void *data){
      *static_cast<bool *>(data)=true;
      w->window()->hide();
    },&confirmed);
    keep.callback([](Fl_Widget *w,void *){w->window()->hide();});
    question.end();
    question.set_modal();
    question.position(x()+(w()-question.w())/2,y()+(h()-question.h())/2);
    question.show();
    keep.take_focus();
    while(question.shown())Fl::wait();
    shiftHeld=false;
    return confirmed;
  }
  static void closeWindow(Fl_Widget *,void *data){
    auto &a=*static_cast<CharacterWindow*>(data);
    if(a.planning){a.reject();return;}
    if(a.drag>=3)a.commit();
    a.drag=0;
    if(a.confirmLoss(false))a.hide();
  }
  bool hasSpare() const {
    for(int k:d.codes)if(!count[d.glyph(k)] && d.group(k)==d.group(current()))return true;
    return false;
  }
  void updatePage(){
    page=std::min(page,std::max(0,(int(order.size())-1)/pageSize()));
    state(prev,page>0);state(next,(page+1)*pageSize()<int(order.size()));
  }
  void setPaint(bool active){
    paint->value(active);choose->value(!active);
    state(unique,!active && count[d.glyph(current())]>1);
    state(release,!active && !hasSpare());
    if(!planning)info.clear();
    redraw();
  }
  void rebuild(){
    count=d.usage();order.clear();
    for(int c=0;c<d.n;c++){
      int n=count[d.glyph(c)];
      if((filter->value()==1 && !n)||(filter->value()==2 && n))continue;
      order.push_back(c);
    }
    if(filter->value()==3)std::stable_sort(order.begin(),order.end(),[&](int a,int b){
      return count[d.glyph(a)]>count[d.glyph(b)];
    });
    updatePage();
    state(back,!undo.empty()&&!planning);state(forward,!redo.empty()&&!planning);
    state(unique,!paint->value() && count[d.glyph(current())]>1);
    state(release,!paint->value() && !hasSpare());
    state(reset,!(original==d.sheet));
    state(apply,!planning);
    redraw();
  }
  void select(int i,bool extend=false){
    context=cell=i;if(!extend)anchor=i;
    brush=current();paint->value(0);choose->value(1);info.clear();
    auto it=std::find(order.begin(),order.end(),d.glyph(brush));
    if(it!=order.end())page=int(it-order.begin())/pageSize();
    updatePage();
    state(unique,count[d.glyph(current())]>1);
    state(release,!hasSpare());
    redraw();
  }
  void beginEdit(){before=d.sheet;info.clear();}
  void commit(){
    if(!(before==d.sheet)){
      if(before.font!=d.sheet.font)invalidateFont();else invalidateMap();
      if(undo.size()>=64)undo.erase(undo.begin());
      undo.push_back(std::move(before));redo.clear();
    }
    rebuild();
  }
  void history(bool reverse){
    auto &from=reverse?undo:redo,&to=reverse?redo:undo;
    if(from.empty())return;
    to.push_back(std::move(d.sheet));d.sheet=std::move(from.back());from.pop_back();
    // Keep the paint stamp. Select edits the cell's actual glyph, which
    // can change when undoing Make unique or a map replacement.
    if(!paint->value())brush=current();
    info.clear();invalidateFont();rebuild();
  }
  void proposal(bool on){
    planning=on;
    for(auto b:{choose,paint,preview,heat,help})state(b,!on);
    for(auto b:{unique,release,reset}){if(on)b->hide();else b->show();}
    if(on){yes->show();no->show();preview->value(0);}
    else {yes->hide();no->hide();info.clear();}
  }
  void propose(bool isolate=false){
    cursor(FL_CURSOR_WAIT);
    auto plan=d.release(current());
    cursor(FL_CURSOR_DEFAULT);
    if(plan.victim<0){info="No compatible glyph can be released.";redraw();return;}
    beginEdit();proposal(true);changed.assign(d.sheet.map.size(),false);
    double sum=0;
    for(int i=0;i<d.cols*d.rows;i++)sum+=d.error(i,d.sheet.map[i]);
    for(auto a:plan.changes){d.sheet.map[a.first]=a.second;changed[a.first]=true;}
    double n=double(d.cols)*d.rows*d.w*d.h;
    char text[164];
    std::snprintf(text,sizeof(text),"Free $%02X    %d cells marked in orange    RMS %.5f -> %.5f",
      plan.victim,int(plan.changes.size()),std::sqrt(sum/n),std::sqrt(std::max(0.,sum+plan.delta)/n));
    if(isolate){
      if(!d.isolate(cell)){reject();return;}
      brush=current();
      info=std::string("Make unique: ")+text;
    }else info=text;
    invalidateFont();rebuild();
  }
  void reject(){
    d.sheet=std::move(before);brush=current();proposal(false);invalidateFont();rebuild();
  }
  static void action(Fl_Widget *w,void *data){
    auto &a=*static_cast<CharacterWindow*>(data);
    if(w==a.help){a.hover=-1;a.redraw();return;}
    a.help->value(0);
    if(w==a.yes){a.proposal(false);a.commit();}
    else if(w==a.no)a.reject();
    else if(w==a.back || w==a.forward)a.history(w==a.back);
    else if(w==a.unique){
      if(a.d.spare(a.current())<0)a.propose(true);
      else {a.beginEdit();a.d.isolate(a.cell);a.brush=a.current();a.commit();}
    }else if(w==a.release)a.propose();
    else if(w==a.reset){
      if(a.confirmLoss(true)){a.beginEdit();a.d.sheet=a.original;a.commit();a.select(a.cell);}
    }
    else if(w==a.apply){a.accepted=true;a.hide();}
    else if(w==a.filter || w==a.prev || w==a.next){
      a.page=w==a.filter?0:a.page+(w==a.next?1:-1);a.updatePage();a.redraw();
    }else if(w==a.choose || w==a.paint){
      if(w==a.choose)a.select(a.cell);
      a.setPaint(w==a.paint);
    }else if(w==a.rowInks || w==a.grid || w==a.usage || w==a.heat || w==a.preview)a.redraw();
    else if(w==a.cancel)closeWindow(w,&a);
  }
  void text(int x,int y,const char *s,Fl_Color ink=FL_FOREGROUND_COLOR){
    fl_color(ink);fl_draw(s,x,y);
  }
  // Keep the two rings outside the preview, including its outermost pixels.
  static Fl_Color selectionBlue(){return fl_rgb_color(5,43,82);}
  static Fl_Color selectionCyan(){return fl_rgb_color(89,239,255);}
  void previewFrame(int x,int y,int width,int height){
    auto ring=[&](int inset,int thickness,Fl_Color colour){
      int l=x-inset,t=y-inset,w=width+2*inset,h=height+2*inset;
      fl_color(colour);
      fl_rectf(l,t,w,thickness);fl_rectf(l,t+h-thickness,w,thickness);
      fl_rectf(l,t+thickness,thickness,h-2*thickness);
      fl_rectf(l+w-thickness,t+thickness,thickness,h-2*thickness);
    };
    ring(3,2,selectionBlue());
    ring(1,1,selectionCyan());
  }
  void outlinedText(int x,int y,const char *label,Fl_Color fg,Fl_Color outline){
    fl_color(outline);
    fl_draw(label,x-1,y);fl_draw(label,x+1,y);
    fl_draw(label,x,y-1);fl_draw(label,x,y+1);
    text(x,y,label,fg);
  }
  void selectedCode(int centre,int y,const char *label){
    fl_font(FL_HELVETICA_BOLD,14);
    outlinedText(centre-int(fl_width(label)*.5+.5),y,label,selectionBlue(),FL_WHITE);
    fl_font(FL_HELVETICA,13);
  }
  // Keep the map and the glyph strip separate. Moving the pointer or a
  // window must not decode the character set and redraw every NICK pixel.
  struct Bitmap {
    std::vector<unsigned char> data;
    std::unique_ptr<Fl_RGB_Image> image;
    int width=0,height=0;
    void clear(){image.reset();}
    void allocate(int w,int h){
      clear();width=w;height=h;
      data.resize(size_t(w)*h*3);
    }
    void fill(int x,int y,int w,int h,Fl_Color colour){
      uchar r,g,b;Fl::get_color(colour,r,g,b);
      for(int j=y;j<y+h;j++){
        uchar *p=data.data()+3*(size_t(j)*width+x);
        for(int i=0;i<w;i++){*p++=r;*p++=g;*p++=b;}
      }
    }
    void draw(int x,int y){
      if(!image)image.reset(new Fl_RGB_Image(data.data(),width,height));
#if FL_API_VERSION >= 10400
      auto scaling=Fl_Image::scaling_algorithm();
      Fl_Image::scaling_algorithm(FL_RGB_SCALING_NEAREST);
#endif
      image->draw(x,y);
#if FL_API_VERSION >= 10400
      Fl_Image::scaling_algorithm(scaling);
#endif
    }
  } mapImage,stripImage;
  int mapLeft=0,mapTop=0,mapWidth=0,mapHeight=0;
  int stripPage=-1,stripRow=-1,stripGroup=-1;
  std::vector<int> stripOrder;
  void invalidateMap(){mapImage.clear();errors.clear();}
  void invalidateFont(){invalidateMap();stripImage.clear();}
  void drawRaster(const Axis &X,const Axis &Y){
    int width=std::min(X.size-panX,side()-20);
    int height=std::min(Y.size-panY,bottom()-55);
    if(!mapImage.image || mapWidth!=X.size || mapHeight!=Y.size ||
       mapLeft!=panX || mapTop!=panY ||
       width>mapImage.width || height>mapImage.height){
      mapWidth=X.size;mapHeight=Y.size;mapLeft=panX;mapTop=panY;
      int W=std::min(X.size-panX,width+96),H=std::min(Y.size-panY,height+96);
      mapImage.allocate(W,H);
      // Reuse horizontal sample boundaries on all scanlines.
      int first=X.sample(panX),last=X.sample(panX+W-1);
      std::vector<int> ends(last-first+1);
      for(int c=first;c<=last;c++)ends[c-first]=std::min(W,X.edge(c+1)-panX);
      for(int y=0;y<H;){
        int line=Y.sample(y+panY),j=line%d.h*d.w;
        int n=std::min(H,Y.edge(line+1)-panY)-y;
        int x=0;
        for(int c=first;c<=last;c++){
          int i=line/d.h*d.cols+c/d.w;
          int end=ends[c-first];
          mapImage.fill(x,y,end-x,n,rgb[d.ink(i,d.sheet.map[i],j+c%d.w)]);
          x=end;
        }
        y+=n;
      }
    }
    mapImage.draw(X.origin+panX,Y.origin+panY);
  }
  // Match FL_COMMAND in handle() on each platform.
  int helpKey(int x,int y,const char *label){
    fl_font(FL_HELVETICA_BOLD,12);
    int width=int(fl_width(label)+.5)+14;
    fl_draw_box(FL_THIN_UP_BOX,x,y-14,width,19,FL_BACKGROUND_COLOR);
    text(x+7,y,label);
    fl_font(FL_HELVETICA,13);
    return x+width+6;
  }
  void drawHelp(){
    const int width=side()-20,height=bottom()-55,x=25;
    fl_push_clip(10,45,width,height);
    fl_draw_box(FL_DOWN_BOX,8,43,side()-16,bottom()-51,FL_BACKGROUND2_COLOR);

    // Three headings and thirteen lines fit the minimum 950 x 620 window.
    const int desc=x+141;
    const int line=std::min(23,(height-66)/15);
    const int gap=std::min(22,(height-15*line-50)/2);
    int y=66;
    auto heading=[&](const char *name){
      fl_font(FL_HELVETICA_BOLD,14);
      text(x,y,name);
      fl_color(FL_DARK3);
      fl_line(x+int(fl_width(name))+12,y-5,side()-x,y-5);
      y+=line+4;
    };
    auto entry=[&](const char *name,const char *description){
      if(name){
        fl_font(FL_HELVETICA_BOLD,13);
        text(x,y,name);
      }
      fl_font(FL_HELVETICA,13);
      if(fl_width(description)>side()-x-desc)fl_font(FL_HELVETICA,12);
      text(desc,y,description);
      y+=line;
    };

    heading("Glyph editing");
    entry("Select","Select a map cell to edit its glyph. Changes apply to every occurrence.");
    entry("Usage","Highlights every cell that shares the glyph, including colour variants.");
    entry("Make unique","Copies the glyph to a free slot for the selected cell. If no suitable slot is free,");
    entry(nullptr,"orange outlines identify the cells affected by the proposed replacements.");
    entry("Drawing inks","Each mouse button selects an ink in the palette and draws with it in the grid.");

    y+=gap;
    heading("Map editing");
    entry("Right-click","Samples a cell's glyph and colour group and switches to Paint mode.");
    entry("Paint","Left-click or drag to place the sampled glyph or a glyph from the strip.");
    entry("Row inks","Previews the glyphs in the palette of the last map row under the pointer.");
    helpKey(x,y,"Shift");
    entry(nullptr,"Cycles through the target row's colour groups without changing the glyph.");
    entry(nullptr,"The active group is outlined. Shift has no effect if only one group is available.");

    y+=gap;
    heading("Selection, history and navigation");
#ifdef __APPLE__
    const char *copy="Cmd+C",*paste="Cmd+V",*undoKey="Cmd+Z",*redoKey="Cmd+Y";
    const char *redoAlt="Cmd+Shift+Z";
#else
    const char *copy="Ctrl+C",*paste="Ctrl+V",*undoKey="Ctrl+Z",*redoKey="Ctrl+Y";
    const char *redoAlt="Ctrl+Shift+Z";
#endif
    helpKey(helpKey(x,y,copy),y,paste);
    entry(nullptr,"In Select mode, drag to define the copy area. Paste starts at the selected cell.");
    y+=5;
    helpKey(helpKey(x,y,undoKey),y,redoKey);
    fl_font(FL_HELVETICA,13);
    const char *label="Undo or redo a complete stroke. ";
    text(desc,y,label);
    int nextKey=desc+int(fl_width(label)+.5);
    text(helpKey(nextKey,y,redoAlt),y,"is equivalent to Redo.");
    y+=line+3;
    entry("Navigation","Use the wheel to zoom or browse glyphs. Drag with the middle button to pan.");
    fl_pop_clip();
  }
  void drawMap(){
    if(help->value()){drawHelp();return;}
    const Axis X=axis(true),Y=axis(false);
    fl_color(color());fl_rectf(8,43,side()-16,bottom()-51);
    fl_push_clip(10,45,side()-20,bottom()-55);
    bool show=!preview->value(),error=heat->value() && show;
    if(!error)drawRaster(X,Y);
    if(error && errors.empty()){
      for(int i=0;i<d.cols*d.rows;i++)
        errors.push_back(std::sqrt(d.error(i,d.sheet.map[i])/(d.w*d.h)));
    }
    if(show && (error || grid->value() || usage->value() || planning)){
      for(int r=Y.sample(panY)/d.h;r<d.rows && Y.grid(r)<bottom()-10;r++)
        for(int c=X.sample(panX)/d.w;c<d.cols && X.grid(c)<side()-10;c++){
          int i=r*d.cols+c,x=X.grid(c),y=Y.grid(r);
          if(error){
            int t=int(std::min(1.,errors[i]*5.)*255);
            fl_color(fl_rgb_color(t,40+(255-t)/4,255-t));fl_rectf(x,y,X.span(c),Y.span(r));
          }
          if(grid->value()){fl_color(FL_DARK3);fl_rect(x,y,X.span(c),Y.span(r));}
          if(usage->value() && d.glyph(d.sheet.map[i])==d.glyph(brush)){
            fl_color(FL_CYAN);fl_rect(x,y,X.span(c),Y.span(r));
          }
          if(planning && changed[i]){fl_color(fl_rgb_color(255,144,26));fl_rect(x,y,X.span(c),Y.span(r));}
        }
    }
    if(show){
      int x=X.grid(std::min(anchor%d.cols,col())),y=Y.grid(std::min(anchor/d.cols,row()));
      int a=X.grid(1+std::max(anchor%d.cols,col()))-x;
      int b=Y.grid(1+std::max(anchor/d.cols,row()))-y;
      fl_color(FL_BLACK);fl_rect(x-1,y-1,a+2,b+2);fl_color(FL_YELLOW);fl_rect(x,y,a,b);
      if(hover>=0 && paint->value() && !planning && !drag){
        int c=hover%d.cols,r=hover/d.cols;
        x=X.grid(c);y=Y.grid(r);
        for(int j=0;j<d.w*d.h;j++){
          int px=c*d.w+j%d.w,py=r*d.h+j/d.w;
          fl_color(rgb[d.ink(hover,brush,j)]);
          fl_rectf(X.origin+X.edge(px),Y.origin+Y.edge(py),
                   X.edge(px+1)-X.edge(px),Y.edge(py+1)-Y.edge(py));
        }
        fl_color(FL_GREEN);fl_rect(x,y,X.span(c),Y.span(r));
      }
    }
    fl_pop_clip();
  }
  // Average tall glyphs instead of skipping source rows.
  void thumbnail(int c,int pair,int x,int y,bool colour,Bitmap *target=nullptr){
    const ThumbnailLayout &layout=target?stripLayout:pairLayout;
    for(int r=0;r<layout.rows;r++){
      int first=layout.source[r],end=layout.source[r+1];
      int yy=y+layout.y[r],height=layout.y[r+1]-layout.y[r];
      for(int k=0;k<d.w;k++){
        int red=0,green=0,blue=0;
        for(int j=first;j<end;j++){
          int ink=d.pixel(c,j*d.w+k);
          if(colour){
            uchar a,b,t;
            Fl::get_color(rgb[d.palettes[context/d.cols*d.h+j][pair+ink]],a,b,t);
            red+=a;green+=b;blue+=t;
          }else{
            int grey=greys[ink];
            red+=grey;green+=grey;blue+=grey;
          }
        }
        int n=end-first;
        Fl_Color fill=fl_rgb_color(red/n,green/n,blue/n);
        int xx=x+layout.x[k],width=layout.x[k+1]-layout.x[k];
        if(target)target->fill(xx,yy,width,height,fill);
        else {fl_color(fill);fl_rectf(xx,yy,width,height);}
      }
    }
  }
  void drawPairs(){
    int y=pairTop();
    std::array<int,4> codes;
    int n=d.variants(brush,context/d.cols,codes);
    for(int j=0;j<n;j++){
      int x=sx()+j*58,code=codes[j],pair=d.group(code);
      fl_color(FL_BACKGROUND2_COLOR);fl_rectf(x,y,54,42);
      thumbnail(brush,pair,x+1,y+1,true);
      if(code==brush)previewFrame(x+1,y+1,pairWidth,pairHeight);
      else {fl_color(FL_DARK3);fl_rect(x,y,54,42);}
      for(int k=0;k<d.inks;k++){
        fl_color(rgb[d.palettes[context/d.cols*d.h+scroll][pair+k]]);
        fl_rectf(x+k*(52/d.inks),y+44,52/d.inks,8);
      }
      char label[16];
      std::snprintf(label,sizeof(label),"$%02X",code);
      if(code==brush)selectedCode(x+27,y+68,label);
      else text(x+10,y+68,label);
    }
  }
  void drawGlyph(){
    int x=sx(),y=sy(),z=scale(),c=brush;
    char line[132];
    int used=count[d.glyph(c)];
    std::snprintf(line,sizeof(line),"Edit glyph $%02X    %dx%d    Row %d",d.glyph(c),d.w,d.h,context/d.cols);
    fl_font(FL_HELVETICA_BOLD,13);text(x,54,line);
    fl_font(FL_HELVETICA,13);
    if(used>1)std::snprintf(line,sizeof(line),"Drawing changes all %d cells",used);
    else std::snprintf(line,sizeof(line),"%s",used?"Drawing changes one cell":"Unused glyph");
    text(x,73,line,used>1?fl_rgb_color(141,59,0):FL_FOREGROUND_COLOR);
    std::snprintf(line,sizeof(line),"Code $%02X    Inks %d-%d    %d free",c,d.group(c),
                  d.group(c)+d.inks-1,int(std::count(count.begin(),count.end(),0)));
    text(x,92,line);
    fl_color(FL_DARK3);fl_rectf(x-1,y-1,d.w*z*aspect()+1,lines()*z+1);
    for(int r=0;r<lines();r++)for(int k=0;k<d.w;k++){
      fl_color(rgb[d.ink(context,c,(r+scroll)*d.w+k)]);
      fl_rectf(x+k*z*aspect(),y+r*z,z*aspect()-1,z-1);
    }
    if(d.selector())drawPairs();
    int top=bottom()-97;
    if(lines()<d.h){
      std::snprintf(line,sizeof(line),"Rows %d-%d   Wheel to scroll",scroll+1,scroll+lines());
      text(x,(d.selector()?pairTop():top)-4,line);
    }
    for(int k=0;k<d.inks;k++){
      int xx=x+(k%8)*29,yy=top+29*(k/8);
      Fl_Color ink=rgb[d.palettes[context/d.cols*d.h+scroll][d.group(c)+k]];
      if(k!=left && k!=right){
        fl_color(ink);fl_rectf(xx,yy,26,26);
        fl_color(FL_GRAY);fl_rect(xx,yy,26,26);
        continue;
      }
      // Filled squares keep both rings visible at fractional display scales.
      fl_color(selectionBlue());fl_rectf(xx-1,yy-1,28,28);
      fl_color(selectionCyan());fl_rectf(xx+1,yy+1,24,24);
      fl_color(ink);fl_rectf(xx+3,yy+3,20,20);
      fl_font(FL_HELVETICA_BOLD,12);
      const char *label=left==right?"LR":k==left?"L":"R";
      const Fl_Color fg=fl_contrast(FL_BLACK,ink);
      const int tx=xx+(26-int(fl_width(label)+.5))/2;
      const int ty=yy+(26+fl_height())/2-fl_descent();
      outlinedText(tx,ty,label,fg,fg==FL_BLACK?FL_WHITE:FL_BLACK);
      fl_font(FL_HELVETICA,13);
    }
    text(x,top+72,"Left / right: pick ink, then draw");
    if(d.selector()){
      std::array<int,4> codes;
      text(x,top+90,d.variants(brush,context/d.cols,codes)>1 ?
           "Shift: next colour group" : "One colour group for this glyph");
    } else text(x,top+90,"Wheel to zoom, scroll out for Fit");
  }
  void drawStrip(){
    int cols=(w()-20)/38,n=std::min(pageSize(),int(order.size())-page*pageSize());
    int colourRow=rowInks->value()?context/d.cols:-1;
    int group=rowInks->value()?brush&d.selector()&~(d.n-1):0;
    if(!stripImage.image || stripPage!=page || stripImage.width!=cols*38 ||
       stripRow!=colourRow || stripGroup!=group || stripOrder!=order){
      stripPage=page;stripRow=colourRow;stripGroup=group;stripOrder=order;
      stripImage.allocate(cols*38,stripHeight);
      stripImage.fill(0,0,cols*38,stripHeight,color());
      for(int i=0;i<n;i++){
        int code=codeFor(order[page*pageSize()+i]),x=(i%cols)*38,y=(i/cols)*stripPitch;
        stripImage.fill(x+1,y+1,stripSize+2,stripSize+2,FL_BLACK);
        thumbnail(code,d.group(code),x+2,y+2,rowInks->value(),&stripImage);
      }
    }
    stripImage.draw(10,bottom()+38);
    for(int i=0;i<n;i++){
      int c=order[page*pageSize()+i],x=10+(i%cols)*38,y=bottom()+38+(i/cols)*stripPitch;
      bool selected=c==d.glyph(brush);
      char label[8];
      std::snprintf(label,sizeof(label),"%02X",c);
      if(selected){
        previewFrame(x+2,y+2,stripSize,stripSize);
        selectedCode(x+18,y+48,label);
      }else{
        fl_color(count[c]?FL_DARK3:fl_rgb_color(20,122,57));
        fl_rect(x,y,stripSize+4,stripSize+4);
        text(x+9,y+48,label);
      }
    }
  }
  void guide(){
    const char *hint;
    if(help->value()){
      fl_draw_box(FL_THIN_DOWN_BOX,10,h()-34,w()-195,27,color());
      int x=helpKey(18,h()-16,"F1");
      x=helpKey(x,h()-16,"Esc");
      text(x+3,h()-16,"Return to the map. Clicking the help panel also closes it.");
      return;
    }
    else if(!info.empty())hint=info.c_str();
    else if(paint->value())hint="Paint: left-click to place, right-click to pick. Select returns to cell editing.";
    else if(count[d.glyph(brush)]>1)
      hint="Select a cell on the map. Draw on the right to change all uses, or click Make unique for just this cell.";
    else hint="Select a cell on the map and draw on the right. Pick a glyph below to paint it onto the map.";
    fl_draw_box(FL_THIN_DOWN_BOX,10,h()-34,w()-195,27,color());
    fl_push_clip(14,h()-33,w()-203,25);
    text(17,h()-16,hint,planning?fl_rgb_color(134,61,0):FL_FOREGROUND_COLOR);
    fl_pop_clip();
  }
  void draw() override {
    bool controlsOnly=damage()==FL_DAMAGE_CHILD;
    Fl_Double_Window::draw();
    if(controlsOnly)return;
    fl_font(FL_HELVETICA,13);
    drawMap();drawGlyph();
    char line[160];
    char magnification[24]="Fit";
    if(zoom)std::snprintf(magnification,sizeof(magnification),"%dx zoom",zoom);
    std::snprintf(line,sizeof(line),"Cell %d,%d   Code $%02X    Page %d / %d    %s",
        col(),row(),current(),page+1,std::max(1,(int(order.size())+pageSize()-1)/pageSize()),magnification);
    text(374,bottom()+25,line);
    if(hover>=0 && !planning){
      int c=paint->value()?brush:d.sheet.map[hover];
      std::snprintf(line,sizeof(line),"Row %d   %s $%02X   Glyph $%02X",hover/d.cols,
        paint->value()?"Stamp":"Code",c,d.glyph(c));
      text(690,bottom()+25,line,FL_SELECTION_COLOR);
    }
    drawStrip();guide();
  }
  void rectangle(bool paste){
    if(paste){
      if(clip.empty())return;
      beginEdit();
      for(int y=0;y<clipH && y+row()<d.rows;y++)for(int x=0;x<clipW && x+col()<d.cols;x++)
        d.sheet.map[cell+y*d.cols+x]=clip[y*clipW+x];
      brush=current();commit();
    }else{
      int a=std::min(anchor%d.cols,col()),b=std::min(anchor/d.cols,row());
      clipW=1+std::abs(anchor%d.cols-col());clipH=1+std::abs(anchor/d.cols-row());
      clip.clear();
      for(int y=0;y<clipH;y++)for(int x=0;x<clipW;x++)clip.push_back(d.sheet.map[(y+b)*d.cols+x+a]);
      info="Region copied. Select the destination and press Ctrl+V.";redraw();
    }
  }
  int hit(int x,int y) const {
    if(x<10 || x>=side()-10 || y<45 || y>=bottom()-10)return -1;
    int a=axis(true).hit(x),b=axis(false).hit(y);
    return a>=0 && b>=0 ? b*d.cols+a : -1;
  }
  void stroke(int x,int y){
    if(drag==1){panX+=mx-x;panY+=my-y;mx=x;my=y;clampPan();}
    if(drag==2 || drag==3){
      int i=hit(x,y);
      if(i<0)return;
      if(drag==2){select(i,true);return;}
      track(i);
      int code=brush;
      context=cell=anchor=i;
      if(d.sheet.map[i]!=code){
        --count[d.glyph(d.sheet.map[i])];++count[d.glyph(code)];
        d.sheet.map[i]=CharacterSheet::Byte(code);invalidateMap();
      }
    }
    if(drag==4){
      int k=(x-sx())/(scale()*aspect()),j=(y-sy())/scale();
      if(x<sx() || y<sy() || k>=d.w || j>=lines())return;
      j+=scroll;
      if(lastX<0){lastX=k;lastY=j;}
      int n=std::max(1,std::max(std::abs(k-lastX),std::abs(j-lastY)));
      for(int i=0;i<=n;i++)d.set(brush,(lastY+(j-lastY)*i/n)*d.w+lastX+(k-lastX)*i/n,paintInk);
      lastX=k;lastY=j;invalidateFont();
    }
    redraw();
  }
  int handle(int ev) override {
    int x=Fl::event_x(),y=Fl::event_y(),k=Fl::event_key();
    if(!planning && ev==FL_KEYDOWN && (k==FL_F+1 || (help->value() && k==FL_Escape)) && !drag){
      help->value(!help->value());hover=-1;redraw();return 1;
    }
    if(help->value()){
      if(ev==FL_PUSH && y>=40 && y<bottom() && x<side()){
        help->value(0);redraw();return 1;
      }
      if(ev==FL_PUSH && y>=40 && y<h()-38){help->value(0);redraw();}
      else return Fl_Double_Window::handle(ev);
    }
    if(ev==FL_MOVE || ev==FL_ENTER || ev==FL_LEAVE)
      track(ev==FL_LEAVE?-1:hit(x,y));
    if(ev==FL_UNFOCUS || ev==FL_HIDE)shiftHeld=false;
    if((ev==FL_KEYDOWN || ev==FL_KEYUP) && (k==FL_Shift_L || k==FL_Shift_R)){
      bool pressed=ev==FL_KEYDOWN;
      if(pressed && !shiftHeld && !planning && !drag && d.selector()
         && !Fl::event_state(FL_CTRL|FL_ALT|FL_META))cycleColour();
      shiftHeld=pressed;
      return 1;
    }
    if(ev==FL_KEYDOWN || ev==FL_SHORTCUT){
      if(k==FL_Escape){closeWindow(this,this);return 1;}
      if(!planning && !drag && Fl::event_state(FL_COMMAND)){
        if(k=='z'||k=='y'){history(k=='z' && !Fl::event_state(FL_SHIFT));return 1;}
        if(k=='c'||k=='v'){rectangle(k=='v');return 1;}
      }
    }
    if(ev==FL_MOUSEWHEEL){
      int delta=Fl::event_dy();
      if(x>=side() && y<bottom())scroll=std::max(0,std::min(d.h-lines(),scroll+delta*3));
      else if(y>=bottom()){
        page=std::max(0,page+delta);updatePage();
      }else{
        const Axis X=axis(true),Y=axis(false);
        int fit=int(fitScale());
        int next=std::min(48,(zoom?zoom:fit)-delta);
        zoom=next<=fit ? 0 : next;
        panX=int(double(x-X.origin)*axis(true).size/X.size)-x+10;
        panY=int(double(y-Y.origin)*axis(false).size/Y.size)-y+45;
        clampPan();track(hit(x,y));
      }
      redraw();return 1;
    }
    if(ev==FL_DRAG && drag){stroke(x,y);return 1;}
    if(ev==FL_RELEASE && drag){if(drag>=3)commit();drag=0;return 1;}
    if(ev!=FL_PUSH || y<40 || y>=h()-38 || (y>=bottom() && y<bottom()+35))return Fl_Double_Window::handle(ev);
    if(Fl::event_button()==2){drag=1;mx=x;my=y;return 1;}
    if(planning)return 1;
    bool rightButton=Fl::event_button()==3;
    int i=hit(x,y);
    track(i);
    if(i>=0){
      if(rightButton || Fl::event_clicks()){
        select(i);setPaint(rightButton);return 1;
      }
      if(paint->value()){drag=3;beginEdit();}
      else {anchor=i;drag=2;}
      stroke(x,y);return 1;
    }
    if(y>=bottom()+38 && x>=10){
      int a=(x-10)/38,b=(y-bottom()-38)/stripPitch,j=page*pageSize()+b*((w()-20)/38)+a;
      if(a<(w()-20)/38 && b<3 && j<int(order.size())){
        brush=codeFor(order[j]);setPaint(true);
      }
      return 1;
    }
    if(d.selector() && x>=sx() && y>=pairTop() && y<pairTop()+72){
      int j=(x-sx())/58;
      std::array<int,4> codes;
      if(j<d.variants(brush,context/d.cols,codes) && (x-sx())%58<54){
        brush=codes[j];setPaint(true);
      }
      return 1;
    }
    if(x>=sx() && x<sx()+d.w*scale()*aspect() && y>=sy() && y<sy()+lines()*scale()){
      beginEdit();drag=4;lastX=-1;
      paintInk=rightButton?right:left;
      stroke(x,y);return 1;
    }
    if(x>=sx() && x<sx()+232 && y>=bottom()-97 && y<bottom()-39){
      int a=(x-sx())/29+8*((y-bottom()+97)/29);
      if(a<d.inks){if(rightButton)right=a;else left=a;redraw();}
      return 1;
    }
    return 1;
  }
};
}
