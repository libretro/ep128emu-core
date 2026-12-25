#ifndef EP128EMU_PRINTER_PREVIEW_HPP
#define EP128EMU_PRINTER_PREVIEW_HPP
#include <string>
#include <algorithm>
#include <vector>
#include <cstddef>
#include <stdexcept>
#include "cbm_printer_glyphs.hpp"
#include "cbm_printer_ep80_graphics.hpp"
#include "cbm_printer_barcode.hpp"
namespace PrinterPreview {
enum Profile { ASCII, CBM, ESCP };
enum EscpModel { ESCP_COMPATIBLE, ESCP_FX9, ESCP_LQ24, ESCP_EP80 };
struct Style {
  bool nlq,italic,bold,underline,wide,condensed,elite,strike,reverse,unidirectional;
  bool pinText,lqText,tall,fifteen,ep80Text,lowSpeed,shortScalable;
  unsigned face,effect,pointHalf,fixedPitch,scoreUnder,scoreStrike,scoreOver,color;
  int script;
  Style():nlq(false),italic(false),bold(false),underline(false),wide(false),condensed(false),elite(false),strike(false),reverse(false),unidirectional(false),pinText(false),lqText(false),tall(false),fifteen(false),ep80Text(false),lowSpeed(false),shortScalable(false),face(0),effect(0),pointHalf(0),fixedPitch(0),scoreUnder(0),scoreStrike(0),scoreOver(0),color(0),script(0){}
  double pointScale()const{return (pointHalf?pointHalf/21.0:1.0)*(shortScalable?2.0/3.0:1.0);}
  double baseline()const{return ((tall?76:38)+(script<0?8:script>0?-12:0))*pointScale();}
  bool scored()const{return scoreUnder||scoreStrike||scoreOver;}
  int pitch()const{if(fixedPitch)return int(fixedPitch);return (fifteen?24:condensed&&!bold?(ep80Text?20:pinText&&elite?18:21):elite?30:36)*(wide?2:1);}
};
inline unsigned escpRibbon(unsigned c,unsigned component){
  static const unsigned rgb[7][3]={{0,0,0},{211,0,135},{0,155,210},{111,36,160},{220,184,0},{212,25,30},{0,135,60}};
  return rgb[c<=6?c:0][component];
}
struct Mark {
  unsigned page;int x,y,advance;unsigned value;bool bitmap;Style style;
  int rasterX6=-1,rasterY6=-1,rectW6=0,rectH6=0;
  bool solidRect()const{return rectW6>0&&rectH6>0;}
  int textX6=-1,textY6=-1,inkAdvance=0;
  double textX()const{return textX6>=0?textX6/6.0+(textHalf?1.0/12.0:0.0):x;}
  double textY()const{return textY6>=0?textY6/6.0:y;}
  bool lqRaster=false, lq8Raster=false, ep80Raster9=false, rasterHalf=false, textHalf=false, escpUnicode=false;
  bool epsonRaster()const{return rasterX6>=0;}
  double dotX()const{return 93.0+(epsonRaster()?rasterX6/6.0+(rasterHalf?1.0/12.0:0.0):x);}
  double dotY()const{return epsonRaster()?rasterY6/6.0:y;}
  unsigned pins()const{return lqRaster?24U:ep80Raster9?9U:epsonRaster()?8U:7U;}
  double pinStep()const{return lqRaster?2.0:lq8Raster?6.0:5.0;}
  // Existing 9-pin preview footprint, or a nominal 0.2 mm LQ pin.
  // Ink/ribbon spread is not modeled as printer-specific calibration.
  double dotWidth()const{return (lqRaster||lq8Raster)?360.0*0.2/25.4:4.4;}
  Mark(unsigned p,int a,int b,int w,unsigned c,bool g,const Style&s):page(p),x(a),y(b),advance(w),value(c),bitmap(g),style(s){}
};
// Host render geometry only. All printer text renderers share these dots.
// A reconstructed skeleton is sampled at the manual's physical pitch;
// NLQ uses interleaved half-pitch samples, not an exact ROM glyph dump.
template<class Sink> inline void escpRoundPin(Sink& sink,double x,double y,double d){
  const double a=d/4.0;
  sink(x+a,y,d-2*a,a);sink(x,y+a,d,d-2*a);sink(x+a,y+d-a,d-2*a,a);
}
inline unsigned escpFaceRow(unsigned c,unsigned r,unsigned face){
  unsigned v=textMatrixRow(c,r);
  // Resident Roman/Sans families are reconstructed, not a ROM dump.
  if(face==1){
    if(c=='I'&&(r==1||r==7))return 4;
    if(c=='l'&&(r==1||r==7))return 4;
  }else if(face==0&&(r==1||r==7)){
    if(c=='H'||c=='N'||c=='M'||c=='K'||c=='U'||c=='L')v|=((v<<1)|(v>>1))&31;
  }
  return v;
}
template<class Sink> inline void textMatrixDotsRaw(const Mark& m,Sink& sink){
  const Style& st=m.style;
  if(m.value==' '||m.bitmap||cbmCell(m.value))return;
  // Character graphics are full-width cells rather than italic letter
  // skeletons. A 1/8-inch line pitch joins neighboring vertical runs.
  if(escpGraphicCell(m.value)){
    for(unsigned row=0;row<9;++row){
      const unsigned mask=escpGraphicRow(m.value,row);
      for(unsigned col=0;col<8;){
        if(!(mask&(128U>>col))){++col;continue;}
        const unsigned start=col;
        while(col<8&&(mask&(128U>>col)))++col;
        const double cell=m.inkAdvance?m.inkAdvance:m.advance;
        sink(cell*start/8.0,5.0*row,cell*(col-start)/8.0,5.0);
      }
    }
    return;
  }
  if(st.ep80Text&&ep80GreekGlyph(m.value)){
    const double cell=m.inkAdvance?m.inkAdvance:m.advance;
    const double dx=cell/8.0,sy=st.script?0.65:1.0,top=st.script<0?15.0:0.0;
    for(unsigned r=0;r<8;++r){
      const unsigned bits=ep80GreekRow(m.value,r);
      for(unsigned c=0;c<7;++c)if(bits&(64U>>c)){
        const double xx=c*dx,yy=top+r*5.0*sy;
        escpRoundPin(sink,xx,yy,4.4);
        if(st.bold&&xx+5.9<=cell)escpRoundPin(sink,xx+1.5,yy,4.4);
      }
    }
    return;
  }
  if(st.pinText&&st.lqText&&st.effect){
    // Construct a bounded glyph mask, then expose its perimeter and/or a
    // displaced shadow. Never erase previously deposited ink (overstrike).
    const int cols=18,rows=24,shift=(st.effect&2)?3:0;
    const int activeCols=cols-3-shift,activeRows=rows-2-shift;
    bool mask[24][18]={{false}};
    const double cell=m.inkAdvance?m.inkAdvance:m.advance;
    const bool quality=st.nlq&&!st.script;
    const double dx=cell/cols,dy=45.0/rows*(st.tall?2.0:1.0)*(st.script?0.65:1.0);
    const double top=st.script<0?15.0:0.0;
    const double dot=std::min(dx,dy)*0.94;
    for(int r=0;r<activeRows;++r){
      const unsigned br=unsigned(r*9/activeRows);
      const unsigned bits=quality?escpFaceRow(m.value,br,st.face):textMatrixRow(m.value,br);
      const int slant=st.italic?int((8-br)*2/8):0;
      for(int c=0;c<activeCols;++c)if(bits&(16U>>(c*5/activeCols))){
        mask[r][c+slant]=true;
        if(st.bold&&c+slant+1<cols-shift)mask[r][c+slant+1]=true;
      }
    }
    for(int r=0;r<rows;++r)for(int c=0;c<cols;++c){
      const bool body=mask[r][c];
      const bool edge=body&&(r==0||r==rows-1||c==0||c==cols-1||
                            !mask[r-1][c]||!mask[r+1][c]||!mask[r][c-1]||!mask[r][c+1]);
      const bool shadow=shift&&r>=shift&&c>=shift&&mask[r-shift][c-shift]&&!body;
      if(((st.effect&1)?edge:body)||shadow)
        escpRoundPin(sink,c*dx,top+r*dy,dot);
    }
    return;
  }
  if(st.pinText){
    const bool quality=st.nlq&&!st.script;
    const unsigned rows=st.ep80Text?8U:quality?(st.lqText?24U:18U):9U,cols=st.ep80Text?7U:quality?(st.lqText?15U:10U):5U;
    const double cell=m.inkAdvance?m.inkAdvance:m.advance;
    const double dx=cell/(cols+(quality&&st.lqText?3.0:quality?2.0:1.0));
    const double dy=st.ep80Text?5.0:45.0/rows,sy=st.script?0.65:1.0;
    const double top=st.script<0?15.0:0.0,dot=st.lqText?2.8:4.4;
    for(unsigned r=0;r<rows;++r){
      const unsigned br=r*9/rows;
      const unsigned bits=quality?escpFaceRow(m.value,br,st.face):textMatrixRow(m.value,br);
      for(unsigned c=0;c<cols;++c){
        if(!(bits&(16U>>(c*5/cols))))continue;
        const double xx=std::max(0.0,std::min(cell-dot,c*dx+(st.italic?(8-br)*0.45:0.0)));
        const double y=top+r*dy*sy*(st.tall?2.0:1.0);
        escpRoundPin(sink,xx,y,dot);
        if(st.wide&&xx+dot+dx/2<=cell)escpRoundPin(sink,xx+dx/2,y,dot);
        if(st.tall)escpRoundPin(sink,xx,y+dy*sy,dot);
        if(st.bold&&xx+1.5+dot<=cell)escpRoundPin(sink,xx+1.5,y,dot);
        if(st.strike&&!quality)escpRoundPin(sink,xx,y+1.5,dot);
      }
    }
    return;
  }
  const bool dense=st.nlq&&!st.condensed&&!st.script;
  const unsigned cols=st.condensed?7U:(dense?12U:6U),rows=dense?18U:9U;
  const double sx=st.wide?2.0:1.0,sy=st.script?0.65:1.0;
  const double dx=(st.condensed?3.0:st.elite?5.0:6.0)/(dense?2.0:1.0),dy=dense?2.5:5.0;
  const double top=st.script<0?15.0:st.script>0?0.0:0.0;
  // Leave the final column as spacing (two in NLQ); condensed uses six
  // samples of the same skeleton. A slight slant follows the italic latch.
  const unsigned inkCols=cols-(dense?2U:1U);
  for(unsigned r=0;r<rows;++r){const unsigned baseRow=dense?r/2:r;const unsigned bits=textMatrixRow(m.value,baseRow);
    for(unsigned c=0;c<inkCols;++c){const unsigned baseCol=st.condensed?(c*5U/6U):(dense?c/2U:c);if(!(bits&(16U>>baseCol)))continue;
      double x=(c*dx+(st.italic?(8-baseRow)*0.45:0.0))*sx;
      const double y=top+r*dy*sy;
      const double w=4.4*sx,h=4.4*sy;
      // Keep ink inside the nominal advance, including wide/bold modes.
      if(x+w>m.advance)x=m.advance-w;
      sink(x,y,w,h);
      if(st.bold&&x+1.5*sx+w<=m.advance)sink(x+1.5*sx,y,w,h);
      if(st.strike&&!dense)sink(x,y+1.5*sy,w,h);
    }
  }
}
template<class Sink> struct ScaledTextSink {
  Sink& sink;double sy;ScaledTextSink(Sink&s,double scale):sink(s),sy(scale){}
  void operator()(double x,double y,double w,double h){sink(x,y*sy,w,h*sy);}
};
template<class Sink> inline void textMatrixDots(const Mark&m,Sink&sink){
  if(m.style.pointHalf){ScaledTextSink<Sink> scaled(sink,m.style.pointScale());textMatrixDotsRaw(m,scaled);}
  else textMatrixDotsRaw(m,sink);
}
template<class Sink> inline void escpScoreDots(const Mark&m,Sink&sink){
  const Style&s=m.style;if(!s.scored()||m.bitmap||cbmCell(m.value)||escpGraphicCell(m.value))return;
  const unsigned modes[3]={s.scoreUnder,s.scoreStrike,s.scoreOver};
  const double pos[3]={s.baseline()+3.0*s.pointScale(),s.baseline()*.56,1.0*s.pointScale()};
  const double h=std::max(1.0,2.0*s.pointScale()*(s.bold?1.5:1.0));
  for(unsigned i=0;i<3;++i)if(modes[i]){
    const unsigned lines=modes[i]==2||modes[i]==6?2:1;
    const bool broken=modes[i]>=5;
    for(unsigned n=0;n<lines;++n){
      const double y=pos[i]+n*2*h;
      if(!broken)sink(0,y,m.advance,h);
      else for(double x=0;x<m.advance;x+=8*h)sink(x,y,std::min(5*h,m.advance-x),h);
    }
  }
}
struct Issue {std::size_t offset;unsigned char code;Issue(std::size_t o,unsigned char c):offset(o),code(c){}};
class Paper {
  Profile profile_;bool autoFeed_,defaultBusiness_,business_,bitmap_,halt_,escape_,onceWide_,skip_,quote_;
  unsigned page_;int x_,y6_,margin_,right_,line6_,formLength6_,formEnd6_;
  std::vector<int> pageHeights6_;
  unsigned char pending_,first_;unsigned remaining_;std::size_t commandOffset_;
  Style style_;
  bool countOnly_;std::size_t countBytes_,inkCount_,travelCount_,returnCount_,returnDistance_;bool lastMotionReturn_;
  // Auto is a deliberately narrow host convenience, not a printer DIP mode.
  // Match the complete accepted OMEGADMP header across arbitrary feed chunks.
  bool autoMode_=false,autoRaster_=false;
  // Epson raster coordinates are exactly 1/2160 inch. 240/80 dpi
  // columns cannot be represented in the legacy integer 1/360 grid.
  EscpModel escpModel_=ESCP_COMPATIBLE;
  int escpX6_=0,escpPitch6_=36;
  unsigned escpRemaining_=0,escpHeader_=0,escpLow_=0;
  unsigned escpReassign_[4]={0,1,2,3};
  int escpHmi_=0;
  size_t escpBellCount_=0;int escpMsb_=0;bool escpSelected_=true,escpNextUnidir_=false,escpImmediate_=false;
  void escpCancelHmi(){escpHmi_=0;}
  void escpCancelMulti(){escpHmi_=0;style_.pointHalf=0;style_.fixedPitch=0;style_.shortScalable=false;}
  bool escpSelectDensity_=false,escpLqRaster_=false,escpNoAdjacent_=false;
  // Dialect evidence is collected only at parsed, valid command boundaries.
  // Never search for escape sequences inside raster or downloaded glyph data.
  bool escpDialectEvidence_=false,escpDialectRaster_=false;
  bool ep80SelectNine_=false,ep80Nine_=false,ep80Half_=false,ep80DefAttr_=false;
  bool ep80Selected_=true,ep80High_=false,ep80RamCopy_=false;
  unsigned ep80Set_=10,ep80RamSet_=10;
  int ep80Pitch12_=54;
  bool isEp80()const{return escpModel_==ESCP_EP80;}
  void ep80Advance(int n){n+=ep80Half_?1:0;escpX6_+=n/2;ep80Half_=n&1;}
  int ep80TextPitch12(const Style& st)const{return st.condensed&&!st.bold?243*(st.wide?2:1):st.pitch()*12;}
  unsigned escpColumnBytes_=0,escpColumnMask_=0,escpPreviousMask_=0;
  // Downloaded draft glyphs: one attribute byte and eleven column bytes.
  // Store the pattern at definition time; already printed marks never refer
  // back to this mutable table.
  struct EscpGlyph {unsigned char attr=0,columns[11]={};bool defined=false;};
  EscpGlyph escpGlyphs_[256];
  unsigned escpDefHeader_=0,escpDefFirst_=0,escpDefLast_=0,escpDefCursor_=0;
  EscpGlyph escpDefPending_;
  struct EscpLqGlyph {
    unsigned left,width,right,masks[37];bool defined;
    EscpLqGlyph():left(0),width(0),right(0),defined(false){std::fill(masks,masks+37,0U);}
  };
  EscpLqGlyph escpLqGlyphs_[128],escpLqPending_;
  bool escpLqHave_=false,escpLqRom_=false,escpFxRom_=false;unsigned escpFxFace_=0,escpFxCountry_=0;
  unsigned escpLqTraits_=0,escpLqRomFace_=0,escpLqRomCountry_=0,escpLqCopyFace_=0;
  bool escpCustom_=false,escpProportional_=false,escpExpanded_=false,escpLowerExplicit_=false;
  unsigned escpCountry_=0,escpTable_=0;
  bool escpTableSelected_=false,escpFancy_=false,escpUpperExplicit_=false;
  // Four selectable ESC/P2 slots, with the old italic/PC437 defaults.
  // -1 is the LQ user-defined upper-half mapping, not a resident table.
  int escpRegistered_[4]={0,256,-1,256};
  unsigned escpTableAssigned_=0;
  unsigned escpExtPhase_=0,escpExtLength_=0,escpExtRemaining_=0;
  unsigned char escpExtCode_=0,escpExtArgs_[4]={};
  std::string escpBarcodeData_;
  bool escpGraphicsMode_=false;
  unsigned escpRowHeader_=0,escpRowArgs_[6]={},escpRowLeft_=0,escpRowIndex_=0,escpRowColumns_=0,escpRowBytes_=0;
  unsigned escpRleLeft_=0;bool escpRleRepeat_=false;
  int escpRowX6_=0,escpRowDX6_=0,escpRowDY6_=0;
  void escpRowData(unsigned char c){
    const unsigned row=escpRowIndex_/escpRowBytes_,column=(escpRowIndex_%escpRowBytes_)*8;
    for(unsigned b=0;b<8&&column+b<escpRowColumns_;){
      if(!(c&(128U>>b))){++b;continue;}
      const unsigned first=b;while(b<8&&column+b<escpRowColumns_&&(c&(128U>>b)))++b;
      escpSolid(escpRowX6_+int(column+first)*escpRowDX6_,y6_+int(row)*escpRowDY6_,int(b-first)*escpRowDX6_,escpRowDY6_);
    }
    ++escpRowIndex_;
    if(!--escpRowLeft_){
      escpX6_=std::min(right_*6,escpRowX6_+int(escpRowColumns_)*escpRowDX6_);x_=escpX6_/6;
      ++travelCount_;lastMotionReturn_=false;
      escpGraphicFloor6_=std::max(escpGraphicFloor6_,static_cast<long long>(page_)*escpPhysical6_+y6_+int(row)*escpRowDY6_);
    }
  }
  void escpRowByte(unsigned char c){
    if(escpRowHeader_){
      escpRowArgs_[6-escpRowHeader_]=c;
      if(--escpRowHeader_)return;
      const unsigned compression=escpRowArgs_[0],v=escpRowArgs_[1],h=escpRowArgs_[2],rows=escpRowArgs_[3];
      escpRowColumns_=escpRowArgs_[4]+256U*escpRowArgs_[5];
      if(!escpGraphicsMode_||compression>1||!(v==10||v==20)||!(h==10||h==20)||(v==10&&h==20)||!(rows==1||rows==8||rows==24)||escpRowColumns_>32767){unsupported('.',commandOffset_,true);return;}
      escpRowBytes_=(escpRowColumns_+7U)/8U;escpRowLeft_=escpRowBytes_*rows;escpRowIndex_=0;
      escpRowX6_=escpX6_;escpRowDX6_=int(h)*3/5;escpRowDY6_=int(v)*3/5;escpRleLeft_=0;escpRleRepeat_=false;
      return;
    }
    if(!escpRowArgs_[0]){escpRowData(c);return;}
    if(!escpRleLeft_){
      escpRleRepeat_=c>=128;escpRleLeft_=escpRleRepeat_?257U-c:1U+c;
      if(escpRleLeft_>escpRowLeft_){escpRowLeft_=0;escpRleLeft_=0;unsupported('.',commandOffset_,true);}
      return;
    }
    if(escpRleRepeat_){unsigned count=escpRleLeft_;escpRleLeft_=0;while(count--)escpRowData(c);}
    else {--escpRleLeft_;escpRowData(c);}
  }
  int escpDefinedUnit6_=0,escpTop6_=0;
  // Absolute paper coordinate of latest bit-image row; reverse positioning
  // must not cross back into graphic output or an earlier physical sheet.
  long long escpGraphicFloor6_=-1;
  bool escpFreshTop()const{return !page_&&!travelCount_&&!inkCount_&&y6_==top*6;}
  int escpMeasure(unsigned n)const{return int(n)*(escpDefinedUnit6_?escpDefinedUnit6_:6);}
  unsigned escpExtWord(unsigned i)const{return unsigned(escpExtArgs_[i])+256U*escpExtArgs_[i+1];}
  void escpMoveVertical(int target){
    escpCommitLine();
    if(escpAlignment_&&(escpAlignInk_||escpX6_!=margin_*6))escpAbortAlignment();
    const int topMargin=escpFormOrigin6_+escpTop6_;
    const int limit=formEnd6_-escpSkip6_;
    if(target<topMargin)return;
    if(target<y6_){
      if(target<0||y6_-target>1074||
         static_cast<long long>(page_)*escpPhysical6_+target<escpGraphicFloor6_)return;
      y6_=target;return;
    }
    if(target>=limit){
      if(escpCommandForm_)escpNextForm(false);
      else {
        escpAdvancePhysical(escpPhysical6_-y6_+top*6);
        escpFormOrigin6_=y6_;formEnd6_=escpPhysical6_;
      }
    }else escpAdvancePhysical(target-y6_);
  }
  bool escpExtendedPosition(){
    if(escpModel_==ESCP_FX9)return false; // ESC/P2 distinct from legacy FX
    const unsigned char c=escpExtCode_;
    if(c=='G'){
      if(escpExtLength_!=1||(escpExtArgs_[0]!=1&&escpExtArgs_[0]!=49))return false;
      escpGraphicsMode_=true;escpCommitLine();escpResetTabs();escpLqClear();for(unsigned i=0;i<256;++i)escpGlyphs_[i]=EscpGlyph();
      escpLayout_=true;return true;
    }
    if(c=='-'){
      const unsigned which=escpExtArgs_[1],mode=escpExtArgs_[2];
      if(escpExtLength_!=3||escpExtArgs_[0]!=1||which<1||which>3||!(mode==0||mode==1||mode==2||mode==5||mode==6))return false;
      if(which==1){style_.scoreUnder=mode;style_.underline=false;}
      else if(which==2)style_.scoreStrike=mode;else style_.scoreOver=mode;
      escpLayout_=true;return true;
    }
    if(c=='U'){
      const unsigned m=escpExtArgs_[0];
      if(escpExtLength_!=1||!(m==5||m==10||m==20||m==30||m==40||m==50||m==60))return false;
      escpDefinedUnit6_=int(m)*3/5;return true;
    }
    if(c=='C'){
      const int length=escpMeasure(escpExtWord(0));
      if(escpExtLength_!=2||length<=0||length>22*2160)return false;
      const int origin=escpFreshTop()?0:y6_==escpFormOrigin6_+escpTop6_?escpFormOrigin6_:y6_;
      escpSetForm(length);escpFormOrigin6_=origin;formEnd6_=origin+length;
      // Default mechanical top offset remains for the first unformatted line.
      // Very short forms still have a valid logical position.
      if(y6_>=formEnd6_){escpFormOrigin6_=y6_;formEnd6_=y6_+length;}
      return true;
    }
    if(c=='c'){
      const int a=escpMeasure(escpExtWord(0)),b=escpMeasure(escpExtWord(2));
      if(escpExtLength_!=4||a>=b||b>22*2160||a>=escpForm6_)return false;
      if(escpAlignment_&&(escpAlignInk_||escpX6_!=margin_*6))escpAbortAlignment();
      int origin=escpFreshTop()?0:y6_==escpFormOrigin6_+escpTop6_?escpFormOrigin6_:y6_;
      if(origin+a<0)origin=y6_; // cannot move back to a preceding physical sheet
      escpLayout_=escpCommandForm_=true;escpFormOrigin6_=origin;
      escpTop6_=a;escpSkip6_=escpForm6_-std::min(b,escpForm6_);formEnd6_=origin+escpForm6_;
      const int target=origin+a;
      if(target<y6_)y6_=target;else escpAdvancePhysical(target-y6_);
      return true;
    }
    if(c=='V'||c=='v'){
      if(escpExtLength_!=2)return false;
      const unsigned n=escpExtWord(0);
      if(c=='V'&&n>=32768)return false;
      const int delta=c=='v'&&n>=32768?-escpMeasure(65536U-n):escpMeasure(n);
      escpLayout_=true;
      escpMoveVertical(c=='V'?escpFormOrigin6_+escpTop6_+delta:y6_+delta);
      return true;
    }
    return false;
  }
  void escpResetRegistered(){
    escpRegistered_[0]=0;escpRegistered_[1]=256;escpRegistered_[2]=-1;escpRegistered_[3]=256;
    escpTableAssigned_=0;escpUpperExplicit_=escpLowerExplicit_=false;
  }
  void escpExtendedFinish(){
    escpExtPhase_=0;
    if(escpExtCode_=='B'){escpPrintBarcode();return;}
    if(escpExtCode_=='^'){if(escpModel_==ESCP_FX9||escpExtLength_>32767)unsupported('^',commandOffset_);else if(escpModel_==ESCP_LQ24)escpDialectEvidence_=true;return;}
    if(escpExtCode_!='t'){
      if(!escpExtendedPosition())unsupported(escpExtCode_,commandOffset_);
      else if(escpModel_==ESCP_LQ24)escpDialectEvidence_=true;
      return;
    }
    if(escpExtLength_!=3){unsupported(escpExtCode_,commandOffset_);return;}
    const unsigned slot=escpExtArgs_[0]>=48&&escpExtArgs_[0]<=51?escpExtArgs_[0]-48:escpExtArgs_[0];
    unsigned id=256U*escpExtArgs_[1]+escpExtArgs_[2];
    if(id==29U*256+16)id=127U*256+1;
    if(slot>3||(escpModel_==ESCP_FX9&&slot>1)||
       (id!=0&&id!=256&&id!=768&&id!=2560&&id!=127U*256+1&&id!=127U*256+2)){
      unsupported('t',commandOffset_);return;
    }
    escpRegistered_[slot]=int(id);escpTableAssigned_|=1U<<slot;
    if(slot==escpTable_)escpTableSelected_=escpLayout_=true;
    // Four active tables are a distinct supported LQ/ESC/P2 capability;
    // assignment to slots 0/1 is not sufficient to distinguish FX from LQ.
    if(slot>=2&&escpModel_==ESCP_LQ24)escpDialectEvidence_=true;
  }
  void escpExtendedByte(unsigned char c){
    if(escpExtPhase_==1){escpExtCode_=c;if(c=='B')escpBarcodeData_.clear();escpExtPhase_=2;return;}
    if(escpExtPhase_==2){escpExtLength_=c;escpExtPhase_=3;return;}
    if(escpExtPhase_==3){escpExtLength_+=256U*c;escpExtRemaining_=escpExtLength_;escpExtPhase_=4;
      if(!escpExtRemaining_)escpExtendedFinish();return;}
    const unsigned index=escpExtLength_-escpExtRemaining_;
    if(escpExtCode_=='^'&&escpModel_!=ESCP_FX9&&escpExtLength_<=32767){
      if(!escpDownloaded(c)){
        if(c>=32&&c<=126)escpPositionText(escpInternational(c,escpCountry_));
        else if(escpRegistered_[escpTable_]>0){
          const unsigned u=c<32||c==127?escpLiteralCode(unsigned(escpRegistered_[escpTable_]),c):escpRegisteredCode(unsigned(escpRegistered_[escpTable_]),c);
          if(u)escpPositionText(u);
        }else if(c>=160&&c<=254)escpPositionText(escpInternational(c-128,escpCountry_),true);
      }
    }
    if(escpExtCode_=='B'&&escpExtLength_<=261)escpBarcodeData_+=char(c);
    if(index<4)escpExtArgs_[index]=c;
    if(!--escpExtRemaining_)escpExtendedFinish();
  }
  unsigned escpSpace_=0;
  struct LineCheckpoint {
    size_t marks,ink,travel,aligned,alignInk;
    unsigned gaps,spaces,page;
    bool seen,blocked,half;
    int x,y,exact;long long graphicFloor;
  };
  LineCheckpoint escpLine_;std::vector<LineCheckpoint> escpCharHistory_;
  bool escpLineValid_=false,escpDeleteValid_=false;
  LineCheckpoint escpCheckpoint()const{
    LineCheckpoint a;
    a.marks=marks.size();a.ink=inkCount_;a.travel=travelCount_;
    a.aligned=escpAlignMarks_.size();a.alignInk=escpAlignInk_;a.gaps=escpAlignGaps_;a.spaces=escpAlignSpaces_;
    a.seen=escpAlignSeen_;a.blocked=escpAlignBlocked_;a.half=ep80Half_;a.page=page_;a.x=x_;a.y=y6_;a.exact=escpX6_;a.graphicFloor=escpGraphicFloor6_;
    return a;
  }
  void escpCommitLine(){escpCharHistory_.clear();escpLineValid_=escpDeleteValid_=false;escpNextUnidir_=false;}
  void escpRecord(bool character){
    if(!escpLineValid_||escpLine_.page!=page_||escpLine_.y!=y6_){escpLine_=escpCheckpoint();escpLineValid_=true;}
    escpDeleteValid_=character;if(character){if(escpCharHistory_.size()>=4096)escpCharHistory_.clear();escpCharHistory_.push_back(escpCheckpoint());}else escpCharHistory_.clear();
  }
  void escpRestore(const LineCheckpoint& a){
    if(a.page!=page_||a.y!=y6_)return;
    if(marks.size()>a.marks)marks.erase(marks.begin()+a.marks,marks.end());
    if(escpAlignMarks_.size()>a.aligned)escpAlignMarks_.erase(escpAlignMarks_.begin()+a.aligned,escpAlignMarks_.end());
    inkCount_=a.ink;escpAlignInk_=a.alignInk;escpAlignGaps_=a.gaps;escpAlignSpaces_=a.spaces;
    escpAlignSeen_=a.seen;escpAlignBlocked_=a.blocked;ep80Half_=a.half;x_=a.x;escpX6_=a.exact;escpGraphicFloor6_=a.graphicFloor;
  }
  void escpDeleteChar(){if(escpDeleteValid_&&!escpCharHistory_.empty()){escpRestore(escpCharHistory_.back());escpCharHistory_.pop_back();}escpDeleteValid_=!escpCharHistory_.empty()&&escpDeleteValid_;}
  void escpCancelLine(){
    if(escpLineValid_)escpRestore(escpLine_);
    escpAlignMarks_.clear();escpAlignInk_=escpAlignGaps_=escpAlignSpaces_=0;escpAlignSeen_=escpAlignBlocked_=false;
    escpCommitLine();x_=margin_;escpX6_=margin_*6;
  }
  // Legacy ESC a: only the current justified text line is pending.
  // Non-justified output and count-only parser never allocate line marks.
  struct AlignedMark {
    Mark mark; unsigned gap; bool stretch;
    AlignedMark(const Mark&m,unsigned g,bool st):mark(m),gap(g),stretch(st){}
  };
  std::vector<AlignedMark> escpAlignMarks_;
  unsigned escpAlignment_=0,escpAlignGaps_=0,escpAlignSpaces_=0;
  size_t escpAlignInk_=0;
  bool escpAlignSeen_=false,escpAlignBlocked_=false;
  bool escpAlignActive()const{return escpAlignment_&&!escpAlignBlocked_;}
  void escpFinishAlignment(bool apply){
    if(escpAlignInk_){
      const int available=(right_-margin_)*6,used=escpX6_-margin_*6;
      const int extra=std::max(0,available-used);
      const bool full=apply&&escpAlignment_==3&&escpAlignGaps_&&used*4>available*3;
      const int constant=apply&&escpAlignment_==1?extra/2:apply&&escpAlignment_==2?extra:0;
      if(!countOnly_){
        for(std::size_t i=0;i<escpAlignMarks_.size();++i){
          const AlignedMark& item=escpAlignMarks_[i];
          Mark m=item.mark;
          const int shift=full?extra*int(std::min(item.gap,escpAlignGaps_))/int(escpAlignGaps_):constant;
          m.textX6+=shift;m.x=m.textX6/6;
          if(full&&item.stretch){
            const int next=extra*int(std::min(item.gap+1,escpAlignGaps_))/int(escpAlignGaps_);
            m.advance+=(next-shift)/6;
          }
          marks.push_back(m);
        }
      }
      inkCount_+=escpAlignInk_;escpX6_+=full?extra:constant;x_=escpX6_/6;
    }
    escpAlignMarks_.clear();escpAlignInk_=escpAlignGaps_=escpAlignSpaces_=0;escpAlignSeen_=false;
  }
  void escpAbortAlignment(){
    if(!escpAlignment_)return;
    escpFinishAlignment(false);escpAlignBlocked_=true;
  }
  void escpAlignedText(unsigned c,const Style& st,int w,int ink,bool visible){
    const bool space=c==' ';
    unsigned gap=escpAlignGaps_+escpAlignSpaces_;
    const bool stretch=space&&escpAlignSeen_;
    if(stretch)++escpAlignSpaces_;
    else if(!space){escpAlignGaps_+=escpAlignSpaces_;escpAlignSpaces_=0;gap=escpAlignGaps_;escpAlignSeen_=true;}
    if(!visible)return;
    Mark m(page_,escpX6_/6,y6_/6,w,c,false,st);m.textX6=escpX6_;m.textY6=y6_;m.escpUnicode=c>127;
    if(escpSpace_||st.pinText)m.inkAdvance=ink;
    if(!countOnly_)escpAlignMarks_.push_back(AlignedMark(m,gap,stretch));
    ++escpAlignInk_;
  }
  int escpForm6_=3960*6,escpPhysical6_=3960*6;
  bool escpLayout_=false,escpCommandForm_=false,escpCustomHT_=false;
  int escpFormOrigin6_=top*6,escpSkip6_=0;
  unsigned escpHTCount_=0,escpVTCount_[8]={},escpVTChannel_=0;
  int escpHT_[32]={},escpVT_[8][16]={};
  unsigned char escpTabKind_=0;
  unsigned escpTabChannel_=0,escpTabLast_=0;
  bool escpTabReject_=false;
  void escpResetTabs(){
    escpCustomHT_=false;escpHTCount_=0;escpVTChannel_=0;
    for(unsigned i=0;i<8;i++)escpVTCount_[i]=0;
  }
  int escpTabPitch()const{
    return escpProportional_?36:effective().pitch();
  }
  void escpSetX(int n){
    if(n>=margin_*6&&n<=right_*6){escpDeleteValid_=false;escpCharHistory_.clear();escpAbortAlignment();escpX6_=n;ep80Half_=false;x_=n/6;lastMotionReturn_=false;}
  }
  void escpStartTabs(unsigned char kind,unsigned channel=0){
    escpLayout_=true;escpTabKind_=kind;escpTabChannel_=channel;escpTabLast_=0;escpTabReject_=false;
    if(kind=='D'){escpHTCount_=0;escpCustomHT_=true;}
    else escpVTCount_[channel]=0;
  }
  void escpTabByte(unsigned char c){
    if(!c){escpTabKind_=0;return;}
    if(escpTabReject_)return;
    if(c<=escpTabLast_){
      // FX recognizes descending horizontal positions as a terminator.
      if(escpTabKind_=='D'&&escpModel_!=ESCP_LQ24&&!isEp80()){escpTabKind_=0;return;}
      unsupported(escpTabKind_,commandOffset_);escpTabReject_=true;return;
    }
    escpTabLast_=c;
    if(escpTabKind_=='D'){
      if(escpHTCount_<32)escpHT_[escpHTCount_++]=int(c)*escpTabPitch()*6;
      else {unsupported('D',commandOffset_);escpTabReject_=true;}
    }else{
      unsigned& n=escpVTCount_[escpTabChannel_];
      if(n<16)escpVT_[escpTabChannel_][n++]=int(c)*line6_;
      else {unsupported('B',commandOffset_);escpTabReject_=true;}
    }
  }
  void escpHorizontalTab(){
    escpLayout_=true;
    if(escpCustomHT_){
      for(unsigned i=0;i<escpHTCount_;i++){
        const int to=margin_*6+escpHT_[i];if(to>escpX6_){escpSetX(to);return;}
      }
      return;
    }
    const int pitch=(escpModel_==ESCP_FX9||isEp80())?36:escpTabPitch();
    const int tab=8*pitch*6,origin=margin_*6;
    escpSetX(origin+((escpX6_-origin)/tab+1)*tab);
  }
  void escpVerticalTab(){
    escpLayout_=true;
    const unsigned n=escpVTCount_[escpVTChannel_];
    if(!n){escpFeed(line6_);return;}
    const int limit=formEnd6_-escpSkip6_;
    for(unsigned i=0;i<n;++i){
      const int to=escpFormOrigin6_+escpTop6_+escpVT_[escpVTChannel_][i];
      if(to>y6_&&to<limit){escpFeed(to-y6_);return;}
    }
    nextPage();
  }
  void escpSetForm(int length){
    if(length<=0){unsupported('C',commandOffset_);return;}
    if(escpAlignment_&&(escpAlignInk_||escpX6_!=margin_*6))escpAbortAlignment();
    escpLayout_=escpCommandForm_=true;escpFormOrigin6_=y6_;
    escpTop6_=escpSkip6_=0;escpForm6_=length;formEnd6_=y6_+length;
    // ESC C changes the logical top/length, not the loaded tractor paper.
  }
  void escpSetSkip(unsigned n){
    const int len=int(n)*line6_;
    if(!n||n>127||!len||len>=escpForm6_){
      unsupported('N',commandOffset_);return;
    }
    // A skip uses the same logical form counter, even without ESC C.
    if(!escpCommandForm_){escpCommandForm_=true;formEnd6_=escpFormOrigin6_+escpForm6_;}
    escpLayout_=true;escpTop6_=0;escpSkip6_=len;
  }
  void escpPositionText(unsigned c,bool italic=false,int face=-1){
    Style st=effective(italic);if(face>=0)st.face=unsigned(face);if(escpGraphicCell(c))st.italic=false;
    int ink=st.pitch();
    // Original proportional resident-font widths, approximate to the
    // real metrics; downloaded RAM glyphs retain their own exact widths.
    if(st.pinText&&escpProportional_&&!escpHmi_&&!escpGraphicCell(c)){
      int base=36;
      if(c==' '||c==0xa0||c=='i'||c=='l'||c=='I'||c=='.'||c==','||c=='!'||c==39)base=15;
      else if(c=='j'||c=='t'||c=='f'||c==':'||c==';')base=21;
      else if(c!='M'&&c!='W'&&c!='m'&&c!='w')base=30;
      ink=std::max(1,int(base*(st.wide?2:1)*st.pointScale()+.5));
    }
    const int space=int(escpSpace_)*(st.lqText&&(st.nlq||escpProportional_)?2:3)*(st.wide?2:1);
    const int w=ink+space;
    const int ep80Width12=escpProportional_?w*12:ep80TextPitch12(st)+space*12;
    if(w>right_-margin_)return;
    if(isEp80()?(escpX6_*2+int(ep80Half_)+ep80Width12>right_*12):(escpX6_+w*6>right_*6)){returnHead();escpX6_=x_*6;escpFeed(line6_);}
    escpRecord(true);
    const bool visible=(c!=' '&&c!=0xa0)||st.underline||st.reverse||st.scored();
    if(escpAlignActive())escpAlignedText(c,st,w,ink,visible);
    else if(visible){
      ++inkCount_;if(!countOnly_){Mark m(page_,escpX6_/6,y6_/6,w,c,false,st);m.textX6=escpX6_;m.textY6=y6_;m.textHalf=isEp80()&&ep80Half_;m.escpUnicode=c>127;if(space||st.pinText)m.inkAdvance=ink;marks.push_back(m);}
    }
    ++travelCount_;lastMotionReturn_=false;if(isEp80())ep80Advance(ep80Width12);else escpX6_+=w*6;x_=escpX6_/6;if(escpImmediate_){escpFinishAlignment(false);escpCommitLine();}
  }
  unsigned escpLqCurrentTraits()const{
    return (style_.nlq||escpProportional_?1U:0U)|(escpProportional_?2U:0U)|
      (style_.script?4U:0U)|(style_.italic?8U:0U);
  }
  void escpLqClear(){
    for(unsigned i=0;i<128;++i)escpLqGlyphs_[i]=EscpLqGlyph();
    escpLqRom_=escpLqHave_=false;
  }
  void escpLqFinishDefinition(){
    const unsigned traits=escpLqCurrentTraits();
    if(escpLqHave_&&traits!=escpLqTraits_)escpLqClear();
    escpLqTraits_=traits;escpLqHave_=true;escpLqPending_.defined=true;
    escpLqGlyphs_[escpDefFirst_]=escpLqPending_;
    escpDefCursor_=(escpDefFirst_==escpDefLast_?0:1);++escpDefFirst_;
  }
  void escpLqDefinition(unsigned char c){
    if(escpDefCursor_==1){escpLqPending_=EscpLqGlyph();escpLqPending_.left=c;}
    else if(escpDefCursor_==2)escpLqPending_.width=c;
    else if(escpDefCursor_==3){
      escpLqPending_.right=c;
      const bool quality=style_.nlq||escpProportional_;
      unsigned maxWidth=quality?(escpProportional_?37:style_.elite?23:style_.fifteen?19:29):9;
      unsigned total=quality?(escpProportional_?42:style_.elite?30:style_.fifteen?24:36):
                             (style_.elite?10:style_.fifteen?8:12);
      if(style_.script)maxWidth=std::min(maxWidth,quality?23U:7U);
      if(escpLqPending_.width>maxWidth||escpLqPending_.left+escpLqPending_.width+c>total){
        escpDefCursor_=0;unsupported('&',commandOffset_,true);return;
      }
      if(!escpLqPending_.width){escpLqFinishDefinition();return;}
    }else{
      const unsigned bytes=style_.script?2:3,offset=escpDefCursor_-4;
      escpLqPending_.masks[offset/bytes]|=escpPinMask(c)<<(8*(offset%bytes));
      if(offset+1==escpLqPending_.width*bytes){escpLqFinishDefinition();return;}
    }
    ++escpDefCursor_;
  }
  void ep80Definition(unsigned char c){
    // EP80+ ESC & n m a p1..p8, a=1 makes the final byte an attribute.
    if(escpDefHeader_){
      if(escpDefHeader_==3)escpDefFirst_=c;
      if(escpDefHeader_==2)escpDefLast_=c;
      if(escpDefHeader_==1){
        if(c>1||escpDefFirst_<33||escpDefLast_>254||escpDefLast_<escpDefFirst_){
          escpDefHeader_=0;unsupported('&',commandOffset_,true);return;
        }
        ep80DefAttr_=c!=0;escpDefCursor_=1;escpDefPending_=EscpGlyph();
        escpDefPending_.attr=135;
      }
      --escpDefHeader_;return;
    }
    const unsigned off=escpDefCursor_-1;
    if(ep80DefAttr_&&off==7)escpDefPending_.attr=c;
    else escpDefPending_.columns[off]=c;
    if(++escpDefCursor_==9){
      escpDefPending_.defined=true;
      if(escpDefFirst_!=126&&escpDefFirst_!=127)escpGlyphs_[escpDefFirst_]=escpDefPending_;
      escpDefCursor_=(escpDefFirst_==escpDefLast_?0:1);++escpDefFirst_;
      escpDefPending_=EscpGlyph();escpDefPending_.attr=135;
    }
  }
  void escpDefinition(unsigned char c){
    if(isEp80()){ep80Definition(c);return;}
    if(escpDefHeader_){
      if(escpDefHeader_==3&&c!=0){escpDefHeader_=0;unsupported('&',commandOffset_,true);return;}
      if(escpDefHeader_==2)escpDefFirst_=c;
      if(escpDefHeader_==1){escpDefLast_=c;if(escpDefLast_<escpDefFirst_||(escpModel_==ESCP_LQ24&&escpDefLast_>127)){escpDefHeader_=0;unsupported('&',commandOffset_,true);return;}escpDefCursor_=1;}
      --escpDefHeader_;return;
    }
    if(escpModel_==ESCP_LQ24){escpLqDefinition(c);return;}
    if(escpDefCursor_==1)escpDefPending_.attr=c;
    else escpDefPending_.columns[escpDefCursor_-2]=c;
    if(++escpDefCursor_==13){
      escpDefPending_.defined=true;escpGlyphs_[escpDefFirst_]=escpDefPending_;
      escpDefCursor_=(escpDefFirst_==escpDefLast_?0:1);++escpDefFirst_;
    }
  }
  static unsigned escpPinMask(unsigned c){unsigned bits=0;for(unsigned i=0;i<8;++i)if(c&(128U>>i))bits|=1U<<i;return bits;}
  void escpInk(unsigned bits,int x6,int y6,int pitch6,bool lq=false,bool nine=false,bool half=false){
    escpAbortAlignment();
    if(!bits||x6>=right_*6)return;
    escpRecord(false);
    ++inkCount_;
    if(!countOnly_){Style inkStyle;inkStyle.color=style_.color;Mark m(page_,x6/6,y6/6,pitch6/6,bits,true,inkStyle);m.rasterX6=x6;m.rasterY6=y6;m.lqRaster=lq;m.ep80Raster9=nine;m.rasterHalf=half;m.lq8Raster=!lq&&escpModel_==ESCP_LQ24;marks.push_back(m);}
  }
  void escpSolid(int x6,int y6,int w6,int h6){
    if(w6<=0||h6<=0||x6>=right_*6)return;
    w6=std::min(w6,right_*6-x6);
    escpRecord(false);++inkCount_;
    if(!countOnly_){Style ink;ink.color=style_.color;Mark m(page_,x6/6,y6/6,w6/6,1,true,ink);m.rasterX6=x6;m.rasterY6=y6;m.rectW6=w6;m.rectH6=h6;m.textX6=x6;m.textY6=y6;marks.push_back(m);}
  }
  void escpPrintBarcode(){
    if(escpBarcodeData_.size()<7||escpBarcodeData_.size()>261||escpExtLength_!=escpBarcodeData_.size()){unsupported('B',commandOffset_);return;}
    const unsigned type=static_cast<unsigned char>(escpBarcodeData_[0]),module=static_cast<unsigned char>(escpBarcodeData_[1]);
    const int adjust=static_cast<signed char>(escpBarcodeData_[2]);
    const unsigned height=static_cast<unsigned char>(escpBarcodeData_[3])+256U*static_cast<unsigned char>(escpBarcodeData_[4]),flags=static_cast<unsigned char>(escpBarcodeData_[5]);
    std::string data=escpBarcodeData_.substr(6),bits;
    if(module<2||module>5||adjust<-3||adjust>3||height>32767||(!height&&type!=7)||(flags&~7U)||!escpBarcode(type,data,(flags&1)!=0,bits)){unsupported('B',commandOffset_);return;}
    const int unit=module*(escpModel_==ESCP_FX9?18:12),shift=adjust*(escpModel_==ESCP_FX9?9:6),h=type==7?270:int(height)*(escpModel_==ESCP_FX9?30:12);
    if(bits.size()>4096)return;
    const int left=escpX6_+unit*10,width=(int(bits.size())+20)*unit;
    if(escpX6_+width>right_*6)return; // printer refuses a barcode beyond margin
    escpAbortAlignment();
    for(size_t i=0;i<bits.size();){
      if(bits[i]=='0'){++i;continue;}const size_t start=i;const char bar=bits[i];
      while(i<bits.size()&&bits[i]==bar)++i;
      const int barH=bar=='2'?108:h;
      escpSolid(left+int(start)*unit,y6_+h-barH,std::max(1,int(i-start)*unit-shift),barH);
    }
    if(!(flags&2)&&type!=7){
      Style ink=style_;ink.pinText=true;ink.nlq=true;ink.lqText=escpModel_==ESCP_LQ24;ink.pointHalf=16;ink.fixedPitch=24;ink.wide=ink.tall=ink.underline=ink.reverse=false;ink.scoreUnder=ink.scoreStrike=ink.scoreOver=0;
      int xx=left+std::max(0,(int(bits.size())*unit-int(data.size())*144)/2);
      for(size_t i=0;i<data.size()&&xx+144<=escpX6_+width;++i,xx+=144){
        const unsigned c=static_cast<unsigned char>(data[i]);if(c<32||c>126||c==' ')continue;
        ++inkCount_;if(!countOnly_){Mark m(page_,xx/6,(y6_+h+24)/6,24,c,false,ink);m.textX6=xx;m.textY6=y6_+h+24;m.inkAdvance=24;marks.push_back(m);}
      }
    }
    escpX6_+=width;x_=escpX6_/6;++travelCount_;lastMotionReturn_=false;
    if(escpModel_==ESCP_LQ24)escpDialectEvidence_=true;
  }
  bool escpLqDownloaded(unsigned char c){
    const bool remap=escpTable_==2&&escpRegistered_[2]<0&&c>=128;
    if(!remap&&(!escpCustom_||c>=128))return false;
    const unsigned code=c&127;
    if(!escpLqHave_||escpLqTraits_!=escpLqCurrentTraits())return true;
    const EscpLqGlyph& g=escpLqGlyphs_[code];
    if(!g.defined){
      if(escpLqRom_&&code>=32&&code<=126)escpPositionText(escpInternational(code,escpLqRomCountry_),false,int(escpLqRomFace_));
      return true;
    }
    const Style st=effective();
    const int wide=st.wide?2:1,step=(escpLqTraits_&1?6:18)*wide;
    const int advance=(escpProportional_?int(g.left+g.width+g.right)*step:st.pitch()*6)+
                      int(escpSpace_)*(escpLqTraits_&1?12:18)*wide;
    if(escpX6_+advance>right_*6){returnHead();escpX6_=x_*6;escpFeed(line6_);}
    const int origin=escpX6_,yy=y6_+(st.script<0?96:0);
    unsigned prev=0;
    for(unsigned col=0;col<g.width;++col){
      const unsigned bits=(escpLqTraits_&1)?(g.masks[col]&~prev):g.masks[col];prev=bits;
      const int xx=origin+int(g.left+col)*step;
      unsigned low=bits,high=0;
      if(st.tall){
        low=0;
        for(unsigned pin=0;pin<24;++pin)if(bits&(1U<<pin)){
          if(pin<12)low|=3U<<(2*pin);else high|=3U<<(2*(pin-12));
        }
      }
      escpInk(low,xx,yy,step,true);escpInk(high,xx,yy+288,step,true);
      if(st.bold){escpInk(low,xx+6,yy,step,true);escpInk(high,xx+6,yy+288,step,true);}
      if(st.wide){escpInk(low,xx+step/2,yy,step,true);escpInk(high,xx+step/2,yy+288,step,true);}
    }
    if(st.underline)for(int dx=0;dx<advance;dx+=12)escpInk(1,origin+dx,y6_+(st.tall?504:252),12,true);
    escpX6_+=advance;x_=escpX6_/6;++travelCount_;lastMotionReturn_=false;return true;
  }
  void ep80PrintColumns(const unsigned *columns,unsigned count,unsigned start,
                        unsigned end,int offset,const Style& st){
    const int pitch=ep80TextPitch12(st),advance=escpProportional_?int(end-start)*pitch/8:pitch;
    if(escpX6_*2+int(ep80Half_)+advance>right_*12){returnHead();escpX6_=x_*6;escpFeed(line6_);}
    const int origin=escpX6_*2+int(ep80Half_);
    for(unsigned col=start;col<end&&col<count;++col){
      const int xx=origin+int(col-start)*pitch/8;
      const unsigned bits=columns[col];
      if(st.script){
        for(unsigned pin=0;pin<8;++pin)if(bits&(1U<<pin))
          escpInk(1,xx/2,y6_+(st.script<0?90:0)+(offset+int(pin)*30)*2/3,pitch/16,false,false,xx&1);
      }else{
        escpInk(bits,xx/2,y6_+offset,pitch/16,false,false,xx&1);
        if(st.bold&&bits)escpInk(bits,(xx+12)/2,y6_+offset,pitch/16,false,false,xx&1);
        if(st.strike&&bits)escpInk(bits,xx/2,y6_+offset+10,pitch/16,false,false,xx&1);
      }
    }
    if(st.underline)for(int dx=0;dx<advance;dx+=54){
      const int xx=origin+dx;escpInk(1,xx/2,y6_+240,pitch/16,false,false,xx&1);
    }
    ep80Advance(advance);x_=escpX6_/6;++travelCount_;lastMotionReturn_=false;
  }
  bool ep80Downloaded(unsigned char c){
    if(!escpCustom_)return false;
    if(!escpGlyphs_[c].defined)return false;
    const EscpGlyph& g=escpGlyphs_[c];unsigned cols[8]={};
    for(unsigned j=0;j<8;++j)cols[j]=escpPinMask(g.columns[j]);
    unsigned start=0,end=8;
    if(escpProportional_){
      start=(g.attr>>4)&7;end=std::min(8U,(g.attr&15U)+1U);
      if(end<=start){start=0;end=8;}
    }
    const Style st=effective();
    ep80PrintColumns(cols,8,start,end,(g.attr&128)?0:30,st);return true;
  }
  bool ep80SetValid(unsigned n){return (n>=10&&n<=21)||n==23;}
  void ep80TextByte(unsigned char c,std::size_t pos){
    if(ep80High_&&c>=32&&c<=126)c|=128;
    if(ep80Downloaded(c))return;
    unsigned set=escpCustom_&&ep80RamCopy_?ep80RamSet_:ep80Set_;
    if(escpCustom_&&!ep80RamCopy_)return;
    if(c>=160){
      if(set==21||set==23){
        const unsigned greek=ep80GreekCode(c);
        if(greek)escpPositionText(greek);else unsupported(c,pos);
        return;
      }
      if(set==20){escpPositionText(c-128,true);return;}
      unsigned cols[8]={};
      for(unsigned j=0;j<8;++j)for(unsigned row=0;row<8;++row)
        if(ep80GraphicRow(c,row)&(128U>>j))cols[j]|=1U<<row;
      Style st=effective();st.condensed=st.elite=st.bold=false;
      ep80PrintColumns(cols,8,0,8,0,st);return;
    }
    const unsigned country=set==23?8:set>=10&&set<=18?set-10:0;
    escpPositionText(escpInternational(c,country),set==19);
  }
  bool escpDownloaded(unsigned char c){
    if(isEp80())return ep80Downloaded(c);
    if(escpModel_==ESCP_LQ24)return escpLqDownloaded(c);
    if(!escpCustom_)return false;
    if(!escpGlyphs_[c].defined){if(escpFxRom_&&c>=32&&c<=126){escpPositionText(escpInternational(c,escpFxCountry_),false,int(escpFxFace_));return true;}return false;}
    const EscpGlyph& g=escpGlyphs_[c];
    const Style st=effective();
    unsigned start=0,end=11;
    int pitch6=st.pitch()*6;
    if(escpProportional_){start=(g.attr>>4)&7;end=std::min(12U,(g.attr&15U)+1U);if(end<=start){start=0;end=11;}pitch6=(st.wide?36:18)*12;}
    const unsigned cells=escpProportional_?end-start:12;
    const int advance6=int(cells)*pitch6/12+int(escpSpace_)*18*(st.wide?2:1);
    if(escpX6_+advance6>right_*6){returnHead();escpX6_=x_*6;escpFeed(line6_);}
    const int origin=escpX6_,offset=(g.attr&128)?0:30;
    for(unsigned col=start;col<end&&col<11;++col){
      const unsigned bits=escpPinMask(g.columns[col]);
      const int xx=origin+int(col-start)*pitch6/12;
      if(!st.script){
        escpInk(bits,xx,y6_+offset,pitch6/12);
        if(st.bold)escpInk(bits,xx+9,y6_+offset,pitch6/12);
        if(st.strike)escpInk(bits,xx,y6_+offset+10,pitch6/12);
      }else{
        // Script shifts and reduces the vertical dot grid; preserve each
        // supplied dot instead of substituting a host font.
        for(unsigned pin=0;pin<8;++pin)if(bits&(1U<<pin))
          escpInk(1,xx,y6_+(st.script<0?90:0)+(offset+int(pin)*30)*2/3,pitch6/12);
      }
    }
    if(st.underline)for(int dx=0;dx<advance6;dx+=18)escpInk(1,origin+dx,y6_+240,18);
    escpX6_+=advance6;x_=escpX6_/6;travelCount_+=cells;lastMotionReturn_=false;return true;
  }
  // Physical paper feeds monotonically. Logical origins may be on a
  // preceding physical sheet; keep them relative to the current fold.
  void escpAdvancePhysical(int delta){
    y6_+=delta;
    while(y6_>=escpPhysical6_){
      y6_-=escpPhysical6_;escpFormOrigin6_-=escpPhysical6_;
      formEnd6_-=escpPhysical6_;++page_;
      if(!countOnly_)pageHeights6_.push_back(escpPhysical6_);
    }
  }
  void escpNextForm(bool carriage=true){
    if(carriage){returnHead();escpX6_=x_*6;}
    escpAdvancePhysical(std::max(0,formEnd6_-y6_));
    escpFormOrigin6_=y6_;formEnd6_=y6_+escpForm6_;
    if(escpTop6_)escpAdvancePhysical(escpTop6_);
  }
  void escpFeed(int delta){
    escpCommitLine();
    if(escpAlignment_&&(escpAlignInk_||escpX6_!=margin_*6))escpAbortAlignment();
    if(escpCommandForm_){
      while(delta>0){
        const int toSkip=std::max(0,formEnd6_-escpSkip6_-y6_);
        if(delta<toSkip){escpAdvancePhysical(delta);return;}
        escpAdvancePhysical(toSkip);delta-=toSkip;escpNextForm();
      }
      return;
    }
    y6_+=delta;
    while(y6_>=formEnd6_-escpSkip6_){
      const int extra=y6_-(formEnd6_-escpSkip6_);nextPage();y6_+=extra;escpX6_=x_*6;
    }
  }
  void escpRasterByte(unsigned char c){
    // Receive one entire physical column: LQ uses three MSB-first bytes.
    if(ep80Nine_&&escpColumnBytes_==1)escpColumnMask_|=(c&(isEp80()?128U:1U))?256U:0U;
    else escpColumnMask_|=escpPinMask(c)<<(8U*escpColumnBytes_);
    if(++escpColumnBytes_!=(escpLqRaster_?3U:ep80Nine_?2U:1U))return;
    escpGraphicFloor6_=std::max(escpGraphicFloor6_,static_cast<long long>(page_)*escpPhysical6_+y6_);
    unsigned bits=escpColumnMask_;
    // Hex-density mode cannot fire one pin in consecutive columns.
    // Approximate this restriction by retaining the first possible strike.
    if(escpNoAdjacent_){bits&=~escpPreviousMask_;escpPreviousMask_=bits;}
    escpInk(bits,escpX6_,y6_,escpPitch6_,escpLqRaster_,ep80Nine_,isEp80()&&ep80Half_);
    escpColumnBytes_=escpColumnMask_=0;
    ++travelCount_;lastMotionReturn_=false;
    if(escpX6_<right_*6){if(isEp80())ep80Advance(ep80Pitch12_);else escpX6_+=escpPitch6_;}x_=escpX6_/6;--escpRemaining_;
  }
  bool escpDensity(unsigned n){
    static const int pitch[]={36,18,18,9,27,30,24,15};
    escpLqRaster_=escpNoAdjacent_=ep80Nine_=false;
    escpColumnBytes_=escpColumnMask_=escpPreviousMask_=0;
    if(isEp80()){
      if(n>1)return false;
      ep80Pitch12_=n?27:54;escpPitch6_=ep80Pitch12_/2;return true;
    }
    if(n<sizeof(pitch)/sizeof(pitch[0])){
      if(escpModel_==ESCP_LQ24&&(n==5||n==7))return false;
      escpPitch6_=pitch[n];escpNoAdjacent_=escpModel_!=ESCP_COMPATIBLE&&(n==2||n==3);return true;
    }
    if(escpModel_==ESCP_FX9)return false;
    // Epson LQ ESC * bit-image modes, in 1/2160 inch units.
    switch(n){
    case 32:escpPitch6_=36;break; // 60 dpi
    case 33:escpPitch6_=18;break; // 120 dpi
    case 38:escpPitch6_=24;break; // 90 dpi
    case 39:escpPitch6_=12;break; // 180 dpi
    case 40:escpPitch6_=6;escpNoAdjacent_=true;break; // 360 dpi
    default:return false;
    }
    escpLqRaster_=true;return true;
  }
  void escpByte(unsigned char c,std::size_t pos){
    if(!isEp80()){
      if(escpMsb_<0)c&=127;else if(escpMsb_>0)c|=128;
      const bool boundary=!escpExtPhase_&&!escpRemaining_&&!escpDefHeader_&&!escpDefCursor_&&!escpTabKind_&&!escpSelectDensity_&&!escpHeader_&&!remaining_&&!escpRowHeader_&&!escpRowLeft_;
      if(boundary){
        if(escape_&&escpMsb_>0)c&=127;
        if(!escape_&&!escpLowerExplicit_&&(c==17||(escpMsb_>0&&c==145))){escpSelected_=true;return;}
        if(!escpSelected_)return;
        if(!escape_&&(c==19||(escpMsb_>0&&c==147))){escpSelected_=false;return;}
        if(!escape_&&escpMsb_>0&&c==155)c=27;
        if(!escape_&&escpUpperExplicit_&&!escpExpanded_&&c>=128&&c<=159)c-=128;
      }
    }
    if(escpExtPhase_){escpExtendedByte(c);return;}
    if(escpRowHeader_||escpRowLeft_){escpRowByte(c);return;}
    if(escpRemaining_){escpRasterByte(c);if(!escpRemaining_&&escpDialectRaster_){escpDialectEvidence_=true;escpDialectRaster_=false;}return;}
    if(escpDefHeader_||escpDefCursor_){escpDefinition(c);return;}
    if(escpTabKind_){escpTabByte(c);return;}
    if(escpSelectDensity_){escpSelectDensity_=false;if((ep80SelectNine_&&c>1)||!escpDensity(c)){ep80SelectNine_=false;unsupported(c,commandOffset_,true);return;}ep80Nine_=ep80SelectNine_;ep80SelectNine_=false;escpDialectRaster_=(escpModel_==ESCP_FX9&&(c==5||c==7))||(escpModel_==ESCP_LQ24&&escpLqRaster_);escpHeader_=2;return;}
    if(escpHeader_){if(escpHeader_--==2)escpLow_=c;else {escpRemaining_=escpLow_+256U*c;if(!escpRemaining_)escpDialectRaster_=false;}return;}
    if(remaining_){
      if(pending_=='X'){
        if(remaining_==3){first_=c;--remaining_;return;}
        if(remaining_==2){escpExtArgs_[0]=c;--remaining_;return;}
        const unsigned m=first_,point=escpExtArgs_[0]+256U*c;pending_=0;remaining_=0;
        const bool pointOK=!point||point==16||point==20||point==21||point==24||point==28||point==32||point==36||point==40||point==42||(point>=44&&point<=64&&point%4==0);
        if(escpModel_==ESCP_FX9||isEp80()||!pointOK||!(m<=1||(m>=5&&m<=127))){unsupported('X',commandOffset_);return;}
        const unsigned previousPitch=effective().pitch();escpCancelHmi();style_.tall=false;style_.nlq=true;
        if(point)style_.pointHalf=point;else if(!style_.pointHalf)style_.pointHalf=21;style_.wide=false;onceWide_=false;style_.condensed=false;escpSpace_=0;
        if(m==1){escpProportional_=true;style_.fixedPitch=0;}
        else if(m>=5){escpProportional_=false;style_.fixedPitch=m;}else if(!escpProportional_&&!style_.fixedPitch)style_.fixedPitch=previousPitch;
        style_.shortScalable=style_.fixedPitch==24&&(style_.pointHalf==20||style_.pointHalf==40);
        escpLayout_=escpFancy_=true;if(escpModel_==ESCP_LQ24)escpDialectEvidence_=true;return;
      }
      if(pending_=='h'){ // internal opcode for ESC c (not ESC C NUL)
        if(remaining_==2){first_=c;--remaining_;return;}
        const unsigned n=first_+256U*c;pending_=0;remaining_=0;
        if(escpModel_==ESCP_FX9||isEp80()||!n||n>1080){unsupported('c',commandOffset_);return;}
        escpHmi_=int(n);escpSpace_=0;escpLayout_=escpFancy_=true;if(escpModel_==ESCP_LQ24)escpDialectEvidence_=true;return;
      }
      if(pending_=='?'&&!isEp80()){
        if(remaining_==2){if(c!='K'&&c!='L'&&c!='Y'&&c!='Z'){pending_=0;remaining_=0;unsupported('?',commandOffset_,true);return;}first_=c;--remaining_;return;}
        pending_=0;remaining_=0;
        const int index=first_=='K'?0:first_=='L'?1:first_=='Y'?2:first_=='Z'?3:-1;
        if(index<0||!escpDensity(c)){unsupported('?',commandOffset_);return;}
        escpReassign_[index]=c;if(escpModel_==ESCP_LQ24&&c>=32)escpDialectEvidence_=true;return;
      }
      if(pending_=='e'){
        if(remaining_==2){first_=c;--remaining_;return;}
        pending_=0;remaining_=0;
        if(isEp80()||escpModel_==ESCP_LQ24||first_>1){unsupported('e',commandOffset_);return;}
        escpLayout_=true;
        if(first_==1){
          const int pitch=escpTabPitch()*6;
          if(c>unsigned(4536/pitch))return;
          escpCustomHT_=true;escpHTCount_=0;
          for(int to=int(c)*pitch;c&&to<width*6&&escpHTCount_<32;to+=int(c)*pitch)escpHT_[escpHTCount_++]=to;
        }else{
          const int step=int(c)*line6_;
          if(step>=escpForm6_)return;
          unsigned& n=escpVTCount_[escpVTChannel_];n=0;
          for(int to=step;step&&to<escpForm6_&&n<16;to+=step)escpVT_[escpVTChannel_][n++]=to;
        }
        return;
      }
      if(pending_=='r'){pending_=0;remaining_=0;if(isEp80()||c>6)unsupported('r',commandOffset_);else {style_.color=c;escpFancy_=escpLayout_=true;}return;}
      if(pending_=='m'||pending_=='s'||pending_==25){
        const unsigned char command=pending_;pending_=0;remaining_=0;
        const unsigned n=c=='0'?0:c=='1'?1:c;
        if(isEp80()){unsupported(command,commandOffset_);return;}
        if(command=='m'){if(escpModel_==ESCP_LQ24||!(c==0||c==4)){unsupported(command,commandOffset_);return;}escpExpanded_=c==0;escpUpperExplicit_=true;return;}
        if(command=='s'){if(n>1||escpModel_==ESCP_LQ24){unsupported(command,commandOffset_);return;}style_.lowSpeed=n!=0;return;}
        if(c=='R'){escpCancelLine();nextPage();escpX6_=x_*6;}
        else if(c!='1'&&c!='2'&&c!='B'&&c!='F'&&c!='0'&&c!='4')unsupported(command,commandOffset_);
        return; // physical feeder selection does not change virtual continuous stock
      }
      if(pending_=='f'){
        if(remaining_==2){first_=c;--remaining_;return;}
        pending_=0;remaining_=0;const unsigned mode=first_=='0'?0:first_=='1'?1:first_;
        if(isEp80()||escpModel_==ESCP_LQ24||mode>1||c>127){unsupported('f',commandOffset_);return;}
        escpLayout_=true;if(mode==0){escpAbortAlignment();for(unsigned i=0;i<c;++i)escpPositionText(' ');}
        else {onceWide_=false;returnHead();escpX6_=x_*6;escpFeed(int(c)*line6_);}
        return;
      }
      if(pending_==':'&&isEp80()){
        if(remaining_==2){first_=c;--remaining_;return;}
        pending_=0;remaining_=0;
        if(c!=1||!ep80SetValid(first_)||first_==19||first_==20){unsupported(':',commandOffset_);return;}
        for(unsigned j=0;j<256;++j)escpGlyphs_[j]=EscpGlyph();
        ep80RamSet_=first_;ep80RamCopy_=true;escpDialectEvidence_=true;return;
      }
      if(pending_=='?'&&isEp80()){
        pending_=0;remaining_=0;
        if(c=='O'||c=='I'){ep80High_=c=='O';escpDialectEvidence_=true;}else unsupported('?',commandOffset_);
        return;
      }
      if(pending_==':'){
        if(remaining_==3){first_=c;--remaining_;return;}
        if(remaining_==2){escpLqCopyFace_=c;--remaining_;return;}
        pending_=0;remaining_=0;
        if(first_||escpLqCopyFace_>1||c){unsupported(':',commandOffset_);return;}
        if(escpModel_!=ESCP_LQ24){for(unsigned j=0;j<256;++j)escpGlyphs_[j]=EscpGlyph();escpFxRom_=true;escpFxFace_=escpLqCopyFace_;escpFxCountry_=escpCountry_;return;}
        escpLqClear();escpLqHave_=escpLqRom_=true;escpLqTraits_=escpLqCurrentTraits();
        escpLqRomFace_=escpLqCopyFace_;escpLqRomCountry_=escpCountry_;escpDialectEvidence_=true;return;
      }
      if(pending_=='$'||pending_=='\\'){
        if(remaining_==2){first_=c;remaining_=1;return;}
        const unsigned n=unsigned(first_)+256U*c;
        const int signedN=n>=32768?int(n)-65536:int(n);
        const int step=escpDefinedUnit6_?escpDefinedUnit6_:(escpModel_==ESCP_LQ24&&(style_.nlq||escpProportional_)?12:18);
        escpLayout_=true;escpSetX(pending_=='$'?margin_*6+int(n)*(escpDefinedUnit6_?escpDefinedUnit6_:36):escpX6_+signedN*step);
        pending_=0;remaining_=0;return;
      }
      if(pending_=='C'||pending_=='c'||pending_=='N'||pending_=='b'||pending_=='/'){
        const unsigned char cmd=pending_;pending_=0;remaining_=0;
        if(cmd=='C'){
          if(!c)begin('c',1,commandOffset_);
          else if(c<=127)escpSetForm(int(c)*line6_);else unsupported(cmd,commandOffset_);
        }else if(cmd=='c'){
          if(c>=1&&c<=22)escpSetForm(int(c)*2160);else unsupported('C',commandOffset_);
        }else if(cmd=='N')escpSetSkip(c);
        else if(c>7)unsupported(cmd,commandOffset_,cmd=='b');
        else if(cmd=='b')escpStartTabs('B',c);
        else {escpVTChannel_=c;escpLayout_=true;}
        return;
      }
      if(pending_=='A'||pending_=='J'||(pending_=='3'&&escpModel_==ESCP_LQ24)||pending_=='+'||pending_=='j'){
        const unsigned char cmd=pending_;pending_=0;remaining_=0;
        const bool lq=escpModel_==ESCP_LQ24;
        if(cmd=='A'){if(c<=85)line6_=int(c)*(lq?36:30);else unsupported(cmd,commandOffset_);}
        else if(cmd=='J')escpFeed(int(c)*(lq?12:10));
        else if(cmd=='j'){if(escpModel_==ESCP_LQ24)unsupported(cmd,commandOffset_);else {escpCommitLine();escpAbortAlignment();y6_=std::max(0,y6_-int(c)*10);}}
        else if(cmd=='+')line6_=int(c)*6;
        else line6_=int(c)*(lq?12:10);
        return;
      }
      if(pending_=='a'){
        pending_=0;remaining_=0;const unsigned n=c>=48&&c<=51?c-48:c;
        if(isEp80()||n>3||escpX6_!=margin_*6||escpAlignInk_)unsupported('a',commandOffset_);
        else {escpAlignment_=n;escpAlignBlocked_=false;escpLayout_=true;}
        return;
      }
      if(pending_=='k'||pending_=='w'||pending_==' '||pending_=='q'){
        const unsigned char command=pending_;pending_=0;remaining_=0;
        const unsigned n=command=='w'?(c=='0'?0:c=='1'?1:c):c;
        if(command=='k'&&n<=1){style_.face=n;escpLayout_=escpFancy_=true;}
        else if(command=='w'&&n<=1){if(style_.pointHalf)return;escpCancelHmi();style_.tall=n!=0;escpLayout_=escpFancy_=true;}
        else if(command==' '&&n<=127){escpCancelHmi();if(style_.pointHalf)return;escpSpace_=n;escpLayout_=escpFancy_=true;}
        else if(command=='q'&&escpModel_==ESCP_LQ24&&n<=3){style_.effect=n;escpDialectEvidence_=true;}
        else unsupported(command,commandOffset_);
        return;
      }
      if(pending_=='R'||pending_=='t'){
        const unsigned char command=pending_;pending_=0;remaining_=0;
        if(command=='R'){
          if(isEp80()){
            if(ep80SetValid(c)){ep80Set_=c;escpCustom_=false;escpLayout_=true;if(c>=14)escpDialectEvidence_=true;}
            else unsupported(command,commandOffset_);
            return;
          }
          if(c<=12||(c==64&&escpModel_==ESCP_LQ24)){escpCountry_=c;escpLayout_=true;}
          else unsupported(command,commandOffset_);
        }else{
          const unsigned n=c>=48&&c<=51?c-48:c;
          if(n<=1||(n<=3&&(escpModel_==ESCP_LQ24||(!isEp80()&&(escpTableAssigned_&(1U<<n)))))){escpTable_=n;escpTableSelected_=true;escpLayout_=true;if(n==3&&escpModel_==ESCP_LQ24)escpDialectEvidence_=true;}
          else unsupported(command,commandOffset_);
        }
        return;
      }
      if(pending_=='%'||pending_=='p'||pending_=='i'||pending_=='I'||pending_=='!'){
        const unsigned char command=pending_;pending_=0;remaining_=0;
        if(command=='!'){
          if(isEp80()&&c>63){unsupported(command,commandOffset_);return;}
          escpCancelMulti();style_.fifteen=false;style_.elite=c&1;escpProportional_=c&2;style_.condensed=c&4;
          style_.bold=c&8;style_.strike=c&16;style_.wide=c&32;if(!isEp80()){style_.italic=c&64;style_.underline=c&128;}onceWide_=false;return;
        }
        const unsigned n=c=='0'?0:c=='1'?1:c;
        if(n>1){unsupported(command,commandOffset_);return;}
        if(command=='%')escpCustom_=n!=0&&(escpModel_!=ESCP_LQ24||escpLqHave_);
        if(command=='p'){escpCancelMulti();escpProportional_=n!=0;}
        if(command=='i'){escpCommitLine();escpImmediate_=n!=0;if(isEp80())style_.unidirectional=n!=0;}
        if(command=='I'){escpExpanded_=n!=0;escpLowerExplicit_=n!=0;escpUpperExplicit_=true;}
        return; // viewing the paper is already possible in the host preview
      }
      const int oldX=x_,oldLeft=margin_,oldRight=right_;
      if((pending_=='l'||pending_=='Q')&&escpAlignment_&&(escpAlignInk_||escpX6_!=margin_*6))escpAbortAlignment();
      if(pending_=='W'){escpCancelHmi();if(style_.pointHalf){pending_=0;remaining_=0;return;}}
      if(pending_=='-'&&(c<=1||c=='0'||c=='1'))style_.scoreUnder=0;
      arg(c);
      if(!escpLayout_||x_!=oldX)escpX6_=x_*6;
      if(escpLayout_&&(margin_!=oldLeft||right_!=oldRight)){escpCustomHT_=isEp80();escpHTCount_=0;}
      return;
    }
    if(isEp80()){
      if(c==145){ep80Selected_=true;return;}
      if(c==17){ep80Selected_=true;return;}
      if(!ep80Selected_)return;
      switch(c){case 128:case 135:case 136:case 137:case 138:case 139:case 140:
      case 141:case 142:case 143:case 146:case 147:case 148:case 152:case 155:case 255:c-=128;break;default:break;}
      if(c==19){ep80Selected_=false;return;}
    }
    if(escape_){
      escape_=false;
      switch(c){
      case 'K':case 'L':case 'Y':case 'Z':
        if(!escpDensity(isEp80()?(c=='K'?0:c=='L'?1:c=='Y'?2:3):escpReassign_[c=='K'?0:c=='L'?1:c=='Y'?2:3])){unsupported(c,commandOffset_,true);return;}
        escpHeader_=2;return;
      case '^':if(escpModel_!=ESCP_LQ24){ep80SelectNine_=escpSelectDensity_=true;}else unsupported(c,commandOffset_,true);return;
      case '.':if(isEp80()||escpModel_==ESCP_FX9){unsupported(c,commandOffset_,true);return;}escpRowHeader_=6;return;
      case '*':if(isEp80()){unsupported(c,commandOffset_,true);return;}escpSelectDensity_=true;return;
      case '(':if(isEp80()){unsupported(c,commandOffset_,true);return;}escpExtPhase_=1;return;
      case '$':case '\\':begin(c,2,commandOffset_);return;
      case 'D':case 'B':escpStartTabs(c);return;
      case 'b':case '/':case 'C':case 'N':begin(c,1,commandOffset_);return;
      case 'O':escpLayout_=true;escpSkip6_=0;return;
      case '&':escpDefHeader_=3;return;
      case '?':begin(c,isEp80()?1:2,commandOffset_);return;
      case 'X':begin(c,3,commandOffset_);return;
      case 'c':begin('h',2,commandOffset_);return;
      case 'f':case 'e':begin(c,2,commandOffset_);return;
      case 'm':case 's':case 'r':case 25:begin(c,1,commandOffset_);return;
      case '#':case '=':case '>':if(isEp80())unsupported(c,commandOffset_);else escpMsb_=c=='#'?0:c=='='?-1:1;return;
      case '<':returnHead();escpX6_=x_*6;escpNextUnidir_=true;return;
      case ':':begin(c,isEp80()?2:3,commandOffset_);return;
      case 'a':case 'q':case 'k':case 'w':case ' ':case 'R':case 't':case '%':case 'p':case 'i':case 'I':case '!':begin(c,1,commandOffset_);return;
      case 'g':if(!isEp80()){escpCancelMulti();style_.fifteen=true;style_.elite=style_.condensed=false;escpLayout_=true;}else unsupported(c,commandOffset_);return;
      case '6':escpExpanded_=true;escpUpperExplicit_=true;return;
      case '7':escpExpanded_=false;escpUpperExplicit_=true;return;
      case '8':case '9':return; // unlimited virtual paper; no physical sensor
      case 14:escpCancelHmi();onceWide_=true;return;
      case 15:escpCancelHmi();if(escpModel_!=ESCP_COMPATIBLE||escpFancy_)style_.condensed=true;else setPitch(false,true);return;
      case '0':line6_=270;if(escpModel_!=ESCP_LQ24)escpSkip6_=0;return;
      case '1':if(escpModel_==ESCP_LQ24)unsupported(c,commandOffset_);else line6_=210;return;
      case '2':line6_=360;return;
      case 'A':case 'J':case '3':begin(c,1,commandOffset_);return;
      case 'j':begin(c,1,commandOffset_);return;
      case '+':if(escpModel_==ESCP_LQ24||escpModel_==ESCP_COMPATIBLE)begin(c,1,commandOffset_);else unsupported(c,commandOffset_,true);return;
      case '@':{escpGraphicsMode_=escpImmediate_=false;escpCommitLine();escpFinishAlignment(true);escpMsb_=0;escpSelected_=true;escpNextUnidir_=false;escpCancelMulti();for(unsigned i=0;i<4;++i)escpReassign_[i]=i;escpAlignment_=0;escpAlignBlocked_=false;int oldX=x_,oldExact=escpX6_;resetStyle();style_=Style();escpResetTabs();escpTop6_=escpSkip6_=escpDefinedUnit6_=0;if(escpCommandForm_){escpForm6_=escpPhysical6_;escpFormOrigin6_=y6_;formEnd6_=y6_+escpForm6_;}escpCustom_=escpProportional_=escpExpanded_=false;escpCountry_=escpTable_=0;escpTableSelected_=false;escpResetRegistered();escpSpace_=0;escpFancy_=false;ep80Set_=10;ep80High_=false;ep80Selected_=true;ep80Half_=false;x_=oldX;escpX6_=oldExact;return;}
      case 'M':case 'P':escpCancelMulti();style_.fifteen=false;esc(c,pos);return;
      case '4':case '5':case 'E':case 'F':case 'G':case 'H':case 'T':
      case 'l':case 'Q':case 'U':case 'x':case 'W':case '-':case 'S':esc(c,pos);if(!escpLayout_)escpX6_=x_*6;return;
      default:unsupported(c,commandOffset_,true);return;
      }
    }
    if(!isEp80()&&escpLowerExplicit_&&(c<=6||c==16||c==17||(c>=21&&c<=23)||c==25||c==26||(c>=28&&c<=31))){
      const unsigned u=escpLiteralCode(unsigned(escpRegistered_[escpTable_]),c);
      if(u)escpPositionText(u);return;
    }
    switch(c){
    case 27:escape_=true;commandOffset_=pos;return;
    case 13:onceWide_=false;returnHead();escpX6_=x_*6;return;
    case 10:onceWide_=false;if(escpAlignment_){returnHead();escpX6_=x_*6;}escpFeed(line6_);return;
    case 11:onceWide_=false;escpVerticalTab();return;
    case 12:onceWide_=false;nextPage();escpX6_=x_*6;return;
    case 24:escpCancelLine();return;
    case 127:if(!isEp80()||!escpProportional_)escpDeleteChar();return;
    case 7:++escpBellCount_;return;
    case 0:case 17:case 19:return;
    default:break;
    }
    // Existing text/style interpreter implements the common ESC/P subset.
    // Avoid Seikosha-only high control aliases and ambiguous font mappings.
    if(escpGraphicsMode_)return;
    if(isEp80()&&((c>=32&&c<=126)||(c>=160&&c<=254))){ep80TextByte(c,pos);return;}
    const bool upper=escpExpanded_||(!escpUpperExplicit_&&!isEp80()&&escpModel_!=ESCP_FX9&&
        (escpTableAssigned_&(1U<<escpTable_))&&escpRegistered_[escpTable_]>0);
    if((c>=32&&c<=126)||(c>=160)||(upper&&c>=128&&c<=159)){
      if(escpDownloaded(c))return;
    }
    if(c>=128){
      // RAM glyphs take precedence unless the LQ RAM slot is reassigned.
      if((escpTableSelected_||escpModel_!=ESCP_COMPATIBLE)&&(c>=160||upper)){
        if(escpRegistered_[escpTable_]>0){const unsigned u=escpRegisteredCode(unsigned(escpRegistered_[escpTable_]),c);
          if(u){escpLayout_=true;escpPositionText(u);return;}unsupported(c,pos);return;}
        if(c>=160&&c<=254){escpLayout_=true;escpPositionText(escpInternational(c-128,escpCountry_),true);return;}
      }
      unsupported(c,pos);return;
    }
    if(escpLayout_||escpModel_!=ESCP_COMPATIBLE){
      if(c>=32&&c<=126){escpPositionText(escpInternational(c,escpCountry_));return;}
      if(c==8){if(isEp80()&&escpProportional_)return;const Style st=effective();if(isEp80()){const int to=std::max(margin_*12,escpX6_*2+int(ep80Half_)-ep80TextPitch12(st));escpSetX(to/2);ep80Half_=to&1;return;}const int space=int(escpSpace_)*(st.lqText&&(st.nlq||escpProportional_)?2:3)*(st.wide?2:1);escpSetX(std::max(margin_*6,escpX6_-(st.pitch()+space)*6));return;}
    }
    if(c==9&&(escpLayout_||escpModel_!=ESCP_COMPATIBLE)){escpHorizontalTab();return;}
    if(c>=32&&c<=126)glyph(c,false);
    else switch(c){
      case 8:x_-=effective().pitch();if(x_<margin_)x_=margin_;break;
      case 9:{int tab=effective().pitch()*8;x_=margin_+((x_-margin_)/tab+1)*tab;break;}
      case 14:escpCancelHmi();onceWide_=true;break;
      case 15:escpCancelHmi();if(escpModel_!=ESCP_COMPATIBLE||escpFancy_)style_.condensed=true;else setPitch(false,true);break;
      case 18:escpCancelHmi();if(escpModel_!=ESCP_COMPATIBLE||escpFancy_)style_.condensed=false;else if(style_.condensed)setPitch(false,false);break;
      case 20:escpCancelHmi();onceWide_=false;break;
      default:unsupported(c,pos);break;
    }
    if(!escpLayout_)escpX6_=x_*6;
  }
  unsigned autoPrefix_=0,autoColumns_=0;
  std::size_t autoOffset_=0;
  static unsigned char autoHeader(unsigned n){
    static const unsigned char header[]={15,27,'P',27,'l',0,27,'Q',80,8,13,10};return header[n];
  }
  void applyProfile(int mode){
    profile_=mode==6?ESCP:mode>=2?CBM:ASCII;autoFeed_=mode==1;
    defaultBusiness_=business_=mode==3;
    bitmap_=quote_=onceWide_=false;style_.reverse=false;halt_=false;
  }
  void replayAutoPrefix(){
    const unsigned n=autoPrefix_;autoPrefix_=0;
    for(unsigned i=0;i<n;++i)byte(autoHeader(i),autoOffset_+i);
  }
  void inputByte(unsigned char c,std::size_t pos){
    if(profile_==ESCP){if(!halt_)escpByte(c,pos);return;}
    if(!autoMode_){byte(c,pos);return;}
    if(autoRaster_){
      if(c>=128){byte(c,pos);if(++autoColumns_==31U*480U){autoRaster_=false;applyProfile(0);}return;}
      // A low byte is outside the accepted contiguous raster payload.
      // The next ASCII byte must not be interpreted by the CBM parser.
      autoRaster_=false;applyProfile(0);
    }
    if(autoPrefix_){
      if(c==autoHeader(autoPrefix_)){
        if(++autoPrefix_==12){applyProfile(2);autoRaster_=true;autoColumns_=0;replayAutoPrefix();}return;
      }
      replayAutoPrefix();
    }
    if(!halt_&&!escape_&&!remaining_&&c==autoHeader(0)){autoPrefix_=1;autoOffset_=pos;return;}
    byte(c,pos);
  }
  enum {POS=16,SUB=26,ABS_POS=1};
  Style effective(bool italic=false,bool reverse=false)const{
    Style s=style_;s.wide=s.wide||onceWide_;s.italic=s.italic||italic;s.reverse=s.reverse||reverse;
    if(profile_==ESCP){
      s.unidirectional=s.unidirectional||escpNextUnidir_;s.pinText=escpModel_!=ESCP_COMPATIBLE||escpFancy_;if(escpHmi_){s.fixedPitch=unsigned(escpHmi_);s.shortScalable=false;}
      s.lqText=escpModel_==ESCP_LQ24;s.ep80Text=isEp80();
      if(s.pinText&&(s.tall||s.fifteen||escpProportional_))s.condensed=false;
      if(s.tall)s.script=0;
    }
    if(s.bold)s.condensed=false;
    // Manual p13: NLQ cannot coexist with condensed or script. Keep the
    // selected NLQ latch and re-expose it after the other mode terminates.
    if((s.condensed&&!s.pinText)||s.script)s.nlq=false;
    if(s.nlq||s.script)s.strike=false;
    if(s.reverse)s.italic=false;
    return s;
  }
  int step6()const{return bitmap_?210:line6_;}
  void returnHead(){if(profile_==ESCP)escpCommitLine();if(profile_==ESCP&&escpAlignment_){escpFinishAlignment(true);escpAlignBlocked_=false;}ep80Half_=false;if(x_>margin_){returnDistance_+=static_cast<unsigned>(x_-margin_);++returnCount_;lastMotionReturn_=true;}x_=margin_;}
  void nextPage(){if(profile_==ESCP&&escpCommandForm_){escpNextForm();return;}++page_;returnHead();if(profile_==ESCP){y6_=top*6;escpFormOrigin6_=y6_;formEnd6_=escpPhysical6_;escpX6_=x_*6;if(!countOnly_)pageHeights6_.push_back(escpPhysical6_);return;}y6_=formLength6_?0:top*6;formEnd6_=formLength6_?formLength6_:height*6;if(!countOnly_&&(!pageHeights6_.empty()||formLength6_))pageHeights6_.push_back(formEnd6_);}
  void newline(){returnHead();const int step=step6();y6_+=step;if((formLength6_?y6_>=formEnd6_:y6_+300>height*6)||(skip_&&step>0&&formEnd6_-y6_<6*step))nextPage();}
  void clearLineModes(){if(profile_!=CBM)onceWide_=false;else{style_.reverse=false;business_=defaultBusiness_;quote_=false;}}
  void unsupported(unsigned char c,std::size_t pos,bool stop=false){if(!countOnly_)issues.push_back(Issue(pos,c));halt_=stop;}
  void resetStyle(){const bool nlq=style_.nlq;style_=Style();style_.nlq=nlq;onceWide_=skip_=quote_=bitmap_=false;business_=defaultBusiness_;margin_=0;right_=width;x_=0;line6_=360;}
  void setPitch(bool elite,bool condensed){style_.elite=elite;style_.condensed=condensed;}
  void begin(unsigned char c,unsigned n,std::size_t pos){pending_=c;remaining_=n;commandOffset_=pos;}
  void glyph(unsigned value,bool graphic,bool italic=false,bool reverse=false){
    Style s=effective(italic,reverse);if(cbmCell(value))s.italic=false;const int w=graphic?6:s.pitch();
    if(x_+w>right_)newline();
    if(profile_==ESCP)escpRecord(!graphic);
    if(graphic?(value&127)!=0:(value!=' '||s.underline||s.reverse)){++inkCount_;if(!countOnly_)marks.push_back(Mark(page_,x_,y6_/6,w,graphic?value&127:value,graphic,s));}
    ++travelCount_;lastMotionReturn_=false;x_+=w;if(profile_==ESCP&&escpImmediate_)escpCommitLine();
  }
  void cbmChar(unsigned char c,std::size_t pos,bool reverse=false){
    unsigned value=cbmGlyph(c,business_);
    if(!value){unsupported(c,pos);value='?';}
    glyph(value,false,false,reverse);
  }
  void arg(unsigned char b){
    const unsigned char c=pending_;
    if(remaining_==2){first_=b;remaining_=1;return;}
    pending_=0;remaining_=0;
    if(c==POS||c==ABS_POS){int x=-1;if(c==ABS_POS)x=margin_+(int(first_)*256+b)*6;else if(first_>='0'&&first_<='9'&&b>='0'&&b<='9')x=margin_+((first_-'0')*10+b-'0')*36;if(x>=margin_&&x<=right_)x_=x;return;}
    if(c==SUB){if(bitmap_&&b>=128)for(unsigned i=0,n=first_?first_:256;i<n;++i)glyph(b,true);return;}
    if(c=='l'||c=='Q'){const int x=int(b)*effective().pitch();if(c=='l'){if(x<=right_-144){margin_=x;if(x_<margin_)x_=margin_;}}else if(x<=width&&x>=margin_+144)right_=x;return;}
    if(c=='3'){if(b||!isEp80())line6_=int(b)*10;return;}
    const int n=b=='0'?0:b=='1'?1:int(b);
    if(n>1){unsupported(c,commandOffset_);return;}
    switch(c){case 'W':style_.wide=n!=0;if(!n&&!isEp80())onceWide_=false;break;case 'x':style_.nlq=n!=0;break;case '-':style_.underline=n!=0;break;case 'U':style_.unidirectional=n!=0;break;case 'S':style_.script=n?-1:1;if(isEp80())style_.strike=true;break;}
  }
  void esc(unsigned char c,std::size_t pos){
    escape_=false;
    // Manual p30 enumerates commands accepted in bitmap mode. p48 also
    // explicitly specifies deferred line pitch, so accept ESC 3 here.
    if(profile_==CBM&&bitmap_&&c!=16&&c!='3'){byte(c,pos);return;}
    switch(c){
    case '@':if(profile_==ASCII)resetStyle();break;
    case 16:if(profile_==CBM)begin(ABS_POS,2,commandOffset_);else unsupported(c,commandOffset_,true);break;
    case '4':style_.italic=true;break;case '5':style_.italic=false;break;
    case 'E':style_.bold=true;break;case 'F':style_.bold=false;break;
    case 'G':style_.strike=true;break;case 'H':style_.strike=false;break;
    case 'M':setPitch(true,false);break;case 'P':setPitch(false,false);break;
    case 'T':style_.script=0;break;
    case 'l':case 'Q':case '3':case 'U':case 'x':case 'W':case '-':case 'S':begin(c,1,commandOffset_);break;
    default:unsupported(c,commandOffset_,true);break;
    }
  }
  void byte(unsigned char c,std::size_t pos){
    if(halt_)return;
    if(remaining_){arg(c);return;}
    if(escape_){esc(c,pos);return;}
    if(profile_==CBM){
      if(bitmap_&&c>=128){glyph(c,true);return;}
      if(!bitmap_&&quote_&&c!=13&&(c<32||(c>=128&&c<160))){cbmChar(static_cast<unsigned char>(c+64),pos,true);return;}
      switch(c){
      case 27:escape_=true;commandOffset_=pos;return;
      case 16:begin(POS,2,pos);return;case 26:begin(SUB,2,pos);return;
      case 8:bitmap_=true;return;
      case 14:case 15:bitmap_=false;style_.wide=c==14;onceWide_=false;return;
      case 10:case 13:clearLineModes();newline();return;
      case 141:clearLineModes();returnHead();return;
      case 12:clearLineModes();nextPage();return;
      case 19:skip_=false;return;case 147:skip_=true;return;
      default:break;
      }
      if(bitmap_)return; // manual p30 ignored low bytes
      switch(c){case 17:business_=true;return;case 145:business_=false;return;case 18:if(!effective().nlq)style_.reverse=true;return;case 146:style_.reverse=false;return;case 20:return;case 34:quote_=!quote_;glyph(c,false);return;default:break;}
      if((c>=32&&c<=127)||c>=160)cbmChar(c,pos);else unsupported(c,pos);return;
    }
    if(c>=160&&c<=254){glyph(c-128,false,true);return;} // Appendix D p63
    switch(c){
    case 136:c=8;break;case 138:c=10;break;case 140:c=12;break;case 142:c=14;break;case 143:c=15;break;case 155:c=27;break;
    default:break;
    }
    switch(c){
    case 27:escape_=true;commandOffset_=pos;return;
    case 15:setPitch(false,true);return;case 18:if(style_.condensed)setPitch(false,false);return;
    case 14:escpCancelHmi();onceWide_=true;return;case 20:onceWide_=false;style_.wide=false;return;
    case 13:case 141:clearLineModes();returnHead();if(autoFeed_)newline();return;
    case 10:clearLineModes();newline();return;case 12:clearLineModes();nextPage();return;
    case 19:skip_=false;return;case 147:skip_=true;return;
    case 8:x_-=effective().pitch();if(x_<margin_)x_=margin_;return;
    case 9:{int tab=effective().pitch()*8;x_=margin_+((x_-margin_)/tab+1)*tab;return;} // legacy HT extension
    default:if(c>=32&&c<=126)glyph(c,false);else unsupported(c,pos);return;
    }
  }
public:
  enum {width=2880,height=3960,top=90};
  std::string raw;std::vector<Mark>marks;std::vector<Issue>issues;
  explicit Paper(Profile p,bool crFeed=false,bool business=false,bool countOnly=false):profile_(p),autoFeed_(crFeed),defaultBusiness_(business),business_(business),bitmap_(false),halt_(false),escape_(false),onceWide_(false),skip_(false),quote_(false),page_(0),x_(0),y6_(top*6),margin_(0),right_(width),line6_(360),formLength6_(0),formEnd6_(height*6),pending_(0),first_(0),remaining_(0),commandOffset_(0),countOnly_(countOnly),countBytes_(0),inkCount_(0),travelCount_(0),returnCount_(0),returnDistance_(0),lastMotionReturn_(false){if(p==ESCP&&!countOnly_)pageHeights6_.push_back(escpForm6_);}
  // Change the INPUT profile, never previously rendered marks or head position.
  // Common mechanical settings persist; profile-specific latches do not.
  void selectMode(int mode) {
    if(mode<0||mode>6||incomplete())throw std::runtime_error("Incomplete printer mode boundary");
    replayAutoPrefix();autoMode_=mode==5;autoRaster_=false;autoColumns_=0;
    applyProfile(autoMode_?0:mode);
    if(mode==6&&!countOnly_&&pageHeights6_.empty())pageHeights6_.push_back(escpForm6_);
  }
  void setEscpModel(EscpModel model){
    if(profile_!=ESCP||rawOffset()!=0||model<ESCP_COMPATIBLE||model>ESCP_EP80)throw std::runtime_error("Invalid ESC/P model boundary");
    escpModel_=model;
  }
  EscpModel escpModel()const{return escpModel_;}
  bool escpDialectEvidence()const{return escpDialectEvidence_;}
  // Set a physical fold length before interpreting the document. A host
  // preview may replay the unchanged stream at a different paper length.
  void setEscpPaperLength(unsigned inches){
    if(profile_!=ESCP||rawOffset()!=0||inches<8||inches>16)throw std::runtime_error("Invalid ESC/P paper length");
    escpPhysical6_=escpForm6_=formEnd6_=int(inches)*2160;
    if(!countOnly_){pageHeights6_.clear();pageHeights6_.push_back(escpForm6_);}
  }
  bool pendingAlignedLine()const{return escpAlignInk_!=0;}
  // Used on an export snapshot, not live paper: preserve received text
  // even when a BASIC job omitted the final CR/LF.
  void finishPreviewLine(){escpFinishAlignment(true);}
  std::size_t bellCount()const{return escpBellCount_;}
  std::size_t inkCount()const{return inkCount_;}
  std::size_t travelCount()const{return travelCount_;}
  std::size_t returnCount()const{return returnCount_;}
  std::size_t returnDistance()const{return returnDistance_;}
  bool lastMotionReturn()const{return lastMotionReturn_;}
  std::size_t rawOffset()const{return countOnly_?countBytes_:raw.size();}
  void retainByte(unsigned char value){if(countOnly_)++countBytes_;else raw.push_back(char(value));}
  void feedManualRecord(unsigned record) {
    if(record&0x1000U)return;
    const unsigned char value=static_cast<unsigned char>(record);
    const std::size_t offset=rawOffset();retainByte(value);inputByte(value,offset);
  }
  void feed(const char*b,std::size_t n){std::size_t base=rawOffset();if(countOnly_)countBytes_+=n;else raw.append(b,n);for(std::size_t i=0;i<n;++i)inputByte(static_cast<unsigned char>(b[i]),base+i);}
  void feed(const std::string&s){feed(s.data(),s.size());}
  // Address-aware research API, with unchanged manual feed() fallback.
  // SA3 defines current paper position as top of form. Earlier ink remains
  // on the first displayed sheet; subsequent forms start at their own origin.
  void addressed(unsigned record){
    const bool command=(record&0x1000U)!=0;const unsigned sa=command?(record&15U):((record>>8)&15U);
    const unsigned char value=static_cast<unsigned char>(record);const std::size_t pos=rawOffset();
    if(!command)retainByte(value);
    if(profile_==ESCP){if(!command)inputByte(value,pos);return;}
    if(autoMode_){
      if(!command&&(sa==0||sa==7))inputByte(value,pos);
      else replayAutoPrefix(); // never match across an unrelated addressed record
      return;
    }
    if(profile_==ASCII){if(!command&&(sa==0||sa==7))byte(value,pos);return;}
    if(command){if(sa==10){const int head=x_;resetStyle();x_=head;halt_=escape_=false;remaining_=0;}else if(sa==13)setPitch(false,true);return;}
    switch(sa){
    case 0:case 7:if(defaultBusiness_!=(sa==7)){defaultBusiness_=business_=(sa==7);}byte(value,pos);break;
    case 3:if(value>127)break;if(!value){unsupported(value,pos);break;}formLength6_=int(value)*line6_;if(!formLength6_){unsupported(value,pos);break;}formEnd6_=y6_+formLength6_;if(!countOnly_){if(pageHeights6_.size()<=page_)pageHeights6_.resize(page_+1,height*6);pageHeights6_[page_]=formEnd6_;}break;
    case 6:line6_=int(value)*15;break;
    case 10:case 13:break; // action is already recorded on selection
    default:unsupported(static_cast<unsigned char>(0x60U|sa),pos);break;
    }
  }
  int pageHeightExact(unsigned p)const{return p<pageHeights6_.size()?pageHeights6_[p]:height*6;}
  double pageHeight(unsigned p)const{return pageHeightExact(p)/6.0;}
  unsigned pages()const{return page_+1;}int x()const{return x_;}int escpXExact()const{return escpX6_;}bool escpRasterActive()const{return escpRemaining_!=0||escpRowLeft_!=0;}int y()const{return y6_/6;}int yExact()const{return y6_;}int left()const{return margin_;}int right()const{return right_;}int lineExact()const{return line6_;}
  bool incomplete()const{return escape_||remaining_!=0||escpRowHeader_||escpRowLeft_||escpExtPhase_||escpTabKind_||escpRemaining_||escpHeader_||escpSelectDensity_||escpDefHeader_||escpDefCursor_||autoPrefix_==2||autoPrefix_==4||autoPrefix_==5||autoPrefix_==7||autoPrefix_==8;}bool stopped()const{return halt_;}bool skip()const{return skip_;}bool bitmap()const{return bitmap_;}bool business()const{return business_;}Style currentStyle()const{return effective();}
};
}
#endif
