#ifndef EP128EMU_PRINTER_PREVIEW_HPP
#define EP128EMU_PRINTER_PREVIEW_HPP
#include <string>
#include <vector>
#include <cstddef>
#include <stdexcept>
#include "cbm_printer_glyphs.hpp"
namespace PrinterPreview {
enum Profile { ASCII, CBM };
struct Style {
  bool nlq,italic,bold,underline,wide,condensed,elite,strike,reverse,unidirectional;
  int script;
  Style():nlq(false),italic(false),bold(false),underline(false),wide(false),condensed(false),elite(false),strike(false),reverse(false),unidirectional(false),script(0){}
  int pitch()const{return (condensed&&!bold?21:elite?30:36)*(wide?2:1);}
};
struct Mark {
  unsigned page;int x,y,advance;unsigned value;bool bitmap;Style style;
  Mark(unsigned p,int a,int b,int w,unsigned c,bool g,const Style&s):page(p),x(a),y(b),advance(w),value(c),bitmap(g),style(s){}
};
// Host render geometry only. All printer text renderers share these dots.
// A reconstructed skeleton is sampled at the manual's physical pitch;
// NLQ uses interleaved half-pitch samples, not an exact ROM glyph dump.
template<class Sink> inline void textMatrixDots(const Mark& m,Sink& sink){
  const Style& st=m.style;
  if(m.value==' '||m.bitmap||cbmCell(m.value))return;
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
  unsigned autoPrefix_=0,autoColumns_=0;
  std::size_t autoOffset_=0;
  static unsigned char autoHeader(unsigned n){
    static const unsigned char header[]={15,27,'P',27,'l',0,27,'Q',80,8,13,10};return header[n];
  }
  void applyProfile(int mode){
    profile_=mode>=2?CBM:ASCII;autoFeed_=mode==1;
    defaultBusiness_=business_=mode==3;
    bitmap_=quote_=onceWide_=false;style_.reverse=false;halt_=false;
  }
  void replayAutoPrefix(){
    const unsigned n=autoPrefix_;autoPrefix_=0;
    for(unsigned i=0;i<n;++i)byte(autoHeader(i),autoOffset_+i);
  }
  void inputByte(unsigned char c,std::size_t pos){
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
    if(s.bold)s.condensed=false;
    // Manual p13: NLQ cannot coexist with condensed or script. Keep the
    // selected NLQ latch and re-expose it after the other mode terminates.
    if(s.condensed||s.script)s.nlq=false;
    if(s.nlq||s.script)s.strike=false;
    if(s.reverse)s.italic=false;
    return s;
  }
  int step6()const{return bitmap_?210:line6_;}
  void returnHead(){if(x_>margin_){returnDistance_+=static_cast<unsigned>(x_-margin_);++returnCount_;lastMotionReturn_=true;}x_=margin_;}
  void nextPage(){++page_;returnHead();y6_=formLength6_?0:top*6;formEnd6_=formLength6_?formLength6_:height*6;if(!countOnly_&&(!pageHeights6_.empty()||formLength6_))pageHeights6_.push_back(formEnd6_);}
  void newline(){returnHead();const int step=step6();y6_+=step;if((formLength6_?y6_>=formEnd6_:y6_+300>height*6)||(skip_&&step>0&&formEnd6_-y6_<6*step))nextPage();}
  void clearLineModes(){if(profile_==ASCII)onceWide_=false;else{style_.reverse=false;business_=defaultBusiness_;quote_=false;}}
  void unsupported(unsigned char c,std::size_t pos,bool stop=false){if(!countOnly_)issues.push_back(Issue(pos,c));halt_=stop;}
  void resetStyle(){const bool nlq=style_.nlq;style_=Style();style_.nlq=nlq;onceWide_=skip_=quote_=bitmap_=false;business_=defaultBusiness_;margin_=0;right_=width;x_=0;line6_=360;}
  void setPitch(bool elite,bool condensed){style_.elite=elite;style_.condensed=condensed;}
  void begin(unsigned char c,unsigned n,std::size_t pos){pending_=c;remaining_=n;commandOffset_=pos;}
  void glyph(unsigned value,bool graphic,bool italic=false,bool reverse=false){
    Style s=effective(italic,reverse);if(cbmCell(value))s.italic=false;const int w=graphic?6:s.pitch();
    if(x_+w>right_)newline();
    if(graphic?(value&127)!=0:(value!=' '||s.underline||s.reverse)){++inkCount_;if(!countOnly_)marks.push_back(Mark(page_,x_,y6_/6,w,graphic?value&127:value,graphic,s));}
    ++travelCount_;lastMotionReturn_=false;x_+=w;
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
    if(c=='3'){line6_=int(b)*10;return;}
    const int n=b=='0'?0:b=='1'?1:int(b);
    if(n>1){unsupported(c,commandOffset_);return;}
    switch(c){case 'W':style_.wide=n!=0;if(!n)onceWide_=false;break;case 'x':style_.nlq=n!=0;break;case '-':style_.underline=n!=0;break;case 'U':style_.unidirectional=n!=0;break;case 'S':style_.script=n?-1:1;break;}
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
    case 14:onceWide_=true;return;case 20:onceWide_=false;style_.wide=false;return;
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
  explicit Paper(Profile p,bool crFeed=false,bool business=false,bool countOnly=false):profile_(p),autoFeed_(crFeed),defaultBusiness_(business),business_(business),bitmap_(false),halt_(false),escape_(false),onceWide_(false),skip_(false),quote_(false),page_(0),x_(0),y6_(top*6),margin_(0),right_(width),line6_(360),formLength6_(0),formEnd6_(height*6),pending_(0),first_(0),remaining_(0),commandOffset_(0),countOnly_(countOnly),countBytes_(0),inkCount_(0),travelCount_(0),returnCount_(0),returnDistance_(0),lastMotionReturn_(false){}
  // Change the INPUT profile, never previously rendered marks or head position.
  // Common mechanical settings persist; profile-specific latches do not.
  void selectMode(int mode) {
    if(mode<0||mode>5||incomplete())throw std::runtime_error("Incomplete printer mode boundary");
    replayAutoPrefix();autoMode_=mode==5;autoRaster_=false;autoColumns_=0;
    applyProfile(autoMode_?0:mode);
  }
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
  unsigned pages()const{return page_+1;}int x()const{return x_;}int y()const{return y6_/6;}int yExact()const{return y6_;}int left()const{return margin_;}int right()const{return right_;}int lineExact()const{return line6_;}
  bool incomplete()const{return escape_||remaining_!=0||autoPrefix_==2||autoPrefix_==4||autoPrefix_==5||autoPrefix_==7||autoPrefix_==8;}bool stopped()const{return halt_;}bool skip()const{return skip_;}bool bitmap()const{return bitmap_;}bool business()const{return business_;}Style currentStyle()const{return effective();}
};
}
#endif
