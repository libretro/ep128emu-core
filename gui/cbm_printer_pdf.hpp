#ifndef EP128EMU_CBM_PRINTER_PDF_HPP
#define EP128EMU_CBM_PRINTER_PDF_HPP
#include "cbm_printer_paper.hpp"
#include <cstdio>
#include <sstream>
#include <iomanip>
#include <locale>
#include <stdexcept>
#include <map>
#include <iterator>
namespace PrinterPreview {
// Portable PDF 1.4, standard Type 1 Courier family, no platform print service.
// Coordinates are printer 1/360-inch units; PDF user units are 1/72-inch.
class PdfWriter {
  std::FILE* out_; std::vector<long> offsets_;
  void put(const std::string& s){if(std::fwrite(s.data(),1,s.size(),out_)!=s.size())throw std::runtime_error("PDF write failed");}
  static std::ostringstream& fmt(std::ostringstream& s){s.imbue(std::locale::classic());s<<std::fixed<<std::setprecision(3);return s;}
  void object(unsigned id,const std::string& s){long n=std::ftell(out_);if(n<0||static_cast<unsigned long long>(n)>9999999999ULL||id!=offsets_.size())throw std::runtime_error("PDF object offset invalid");offsets_.push_back(n);std::ostringstream o;fmt(o)<<id<<" 0 obj\n";put(o.str());put(s);put("\nendobj\n");}
  static void rect(std::ostringstream& s,double x,double y,double w,double h){s<<x<<' '<<792-y-h<<' '<<w<<' '<<h<<" re f\n";}
  static void line(std::ostringstream& s,double x,double y,double a,double b){s<<x<<' '<<792-y<<" m "<<a<<' '<<792-b<<" l S\n";}
  struct CellDraw {std::ostringstream& s;double x,y;CellDraw(std::ostringstream& o,double a,double b):s(o),x(a),y(b){}void operator()(double a,double b,double w,double h){rect(s,x+a*.2,y+b*.2,w*.2,h*.2);}};
  // Reuse a vector form for each distinct visible glyph and style. Ink
  // inherits the caller's color so reverse printing needs no duplicate form.
  struct MatrixForm {unsigned id;const Mark* mark;MatrixForm():id(0),mark(0){}};
  typedef std::map<unsigned long long,MatrixForm> Forms;
  typedef std::map<unsigned,unsigned> UnicodeMap;
  static std::string hexCode(unsigned n,unsigned digits){
    const char* hex="0123456789ABCDEF";std::string s(digits,'0');
    while(digits){s[--digits]=hex[n&15];n>>=4;}return s;
  }
  static std::string unicodeCMap(const UnicodeMap& chars,unsigned bank=0){
    std::ostringstream s;
    s<<"/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n"
      "/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n"
      "/CMapName /EP128EmuUnicode";
    if(bank)s<<bank;
    s<<" def\n/CMapType 2 def\n1 begincodespacerange\n<00> <FF>\nendcodespacerange\n";
    UnicodeMap::const_iterator i=chars.begin();
    while(i!=chars.end()){
      const unsigned n=std::min(100U,unsigned(std::distance(i,chars.end())));
      s<<n<<" beginbfchar\n";
      for(unsigned j=0;j<n;++j,++i)s<<'<'<<hexCode(i->second,2)<<"> <"<<hexCode(i->first,4)<<">\n";
      s<<"endbfchar\n";
    }
    s<<"endcmap\nCMapName currentdict /CMap defineresource pop\nend end\n";return s.str();
  }
  static bool matrixMark(const Mark&m){return !m.bitmap&&!cbmCell(m.value)&&m.value!=' ';}
  static unsigned long long matrixKey(const Mark&m){const Style&s=m.style;const unsigned flags=(s.nlq?1U:0U)|(s.italic?2U:0U)|(s.bold?4U:0U)|(s.wide?8U:0U)|(s.condensed?16U:0U)|(s.elite?32U:0U)|(s.strike?64U:0U)|(s.script<0?128U:s.script>0?256U:0U);return (((static_cast<unsigned long long>(m.value)*1024U+unsigned(m.advance))*1024U+unsigned(m.inkAdvance))*8192U+flags+(s.pinText?512U:0U)+(s.lqText?1024U:0U)+(s.tall?2048U:0U)+(s.face?4096U:0U))*4U+s.effect+(s.ep80Text?(1ULL<<63):0ULL)+(static_cast<unsigned long long>(s.pointHalf)<<55)+(m.advance>=1024?(1ULL<<53):0ULL)+(m.inkAdvance>=1024?(1ULL<<54):0ULL)+(s.shortScalable?(1ULL<<62):0ULL);}
  struct MatrixFormDraw {std::ostringstream& s;explicit MatrixFormDraw(std::ostringstream& a):s(a){}void operator()(double x,double y,double w,double h){s<<x*.2<<' '<<-(y+h)*.2<<' '<<w*.2<<' '<<h*.2<<" re f\n";}};
  static void glyph(std::ostringstream& s,const Mark&m,const Forms& forms,const UnicodeMap& unicode){
    const Style& st=m.style;const double x=(90+m.textX())*.2,y=m.textY()*.2,base=(m.textY()+st.baseline())*.2,advance=m.advance*.2;
    if(st.color){s<<escpRibbon(st.color,0)/255.0<<' '<<escpRibbon(st.color,1)/255.0<<' '<<escpRibbon(st.color,2)/255.0<<" rg\n"<<escpRibbon(st.color,0)/255.0<<' '<<escpRibbon(st.color,1)/255.0<<' '<<escpRibbon(st.color,2)/255.0<<" RG\n";}
    if(m.solidRect()){rect(s,x,y,m.rectW6/30.0,m.rectH6/30.0);if(st.color)s<<"0 g 0 G\n";return;}
    if(m.bitmap){const double d=m.dotWidth()*.2;for(unsigned pin=0;pin<m.pins();++pin)if(m.value&(1U<<pin))rect(s,m.epsonRaster()?m.dotX()*.2-d/2:x+.6-d/2,m.epsonRaster()?m.dotY()*.2+pin*m.pinStep()*.2-d/2:y+pin-d/2,d,d);if(st.color)s<<"0 g 0 G\n";return;}
    if(st.reverse){rect(s,x,y,advance,9);s<<"1 g 1 G\n";}
    if(cbmCell(m.value)){CellDraw d(s,x,y);cbmCellRuns(m.value,m.advance,d);}
    else if(m.value!=' '){Forms::const_iterator f=forms.find(matrixKey(m));if(f==forms.end())throw std::runtime_error("Missing matrix form");s<<"q 1 0 0 1 "<<x<<' '<<792-y<<" cm /G"<<f->second.id<<" Do Q\n";
      // Preserve text selection/search independently of visible ink geometry.
      if(m.escpUnicode){
        UnicodeMap::const_iterator code=unicode.find(m.value);if(code==unicode.end())throw std::runtime_error("Missing Unicode character");
        s<<"/Span << /ActualText <FEFF"<<hexCode(m.value,4)<<"> >> BDC\n";
        const unsigned n=code->second-32;
        s<<"BT /F"<<5+n/224<<" 9.600 Tf 3 Tr 1 0 0 1 "<<x<<' '<<792-base<<" Tm <"<<hexCode(32+n%224,2)<<"> Tj ET\nEMC\n";
      }else if(m.value<=255){const unsigned font=st.bold?(st.italic?4:3):(st.italic?2:1);const char* hex="0123456789ABCDEF";const unsigned ch=m.value;const double size=(st.script?6.2:9.6)*st.pointScale();s<<"BT /F"<<font<<' '<<size<<" Tf 3 Tr 1 0 0 1 "<<x<<' '<<792-base<<" Tm <"<<hex[ch>>4]<<hex[ch&15]<<"> Tj ET\n";}
    }
    if(st.underline){s<<"0.4 w\n";line(s,x,base+.5,x+advance,base+.5);}if(st.scored()){CellDraw d(s,x,y);escpScoreDots(m,d);}if(st.reverse||st.color)s<<"0 g 0 G\n";
  }
public:
  explicit PdfWriter(std::FILE* f):out_(f),offsets_(1,0){}
  void write(const Paper& p){
    if(!out_||p.pages()>(0xffffffffU-7U)/2U)throw std::runtime_error("PDF document cannot be represented");
    Forms forms;for(std::size_t i=0;i<p.marks.size();++i)if(matrixMark(p.marks[i]))forms[matrixKey(p.marks[i])].mark=&p.marks[i];
    UnicodeMap unicode;
    for(std::size_t i=0;i<p.marks.size();++i)if(p.marks[i].escpUnicode)unicode[p.marks[i].value]=0;
    unsigned code=32;for(UnicodeMap::iterator i=unicode.begin();i!=unicode.end();++i)i->second=code++;
    const unsigned banks=unsigned((unicode.size()+223)/224);
    const unsigned firstForm=7+2*p.pages();if(forms.size()+2U*banks>0xffffffffU-firstForm)throw std::runtime_error("PDF matrix form count invalid");
    unsigned next=firstForm;std::ostringstream resources;fmt(resources)<<"<< /Font << /F1 3 0 R /F2 4 0 R /F3 5 0 R /F4 6 0 R";for(unsigned bank=0;bank<banks;++bank)resources<<" /F"<<5+bank<<' '<<firstForm+unsigned(forms.size())+2*bank<<" 0 R";resources<<" >> /XObject << ";for(Forms::iterator i=forms.begin();i!=forms.end();++i){i->second.id=next++;resources<<"/G"<<i->second.id<<' '<<i->second.id<<" 0 R ";}resources<<">> >>";
    put("%PDF-1.4\n%\xe2\xe3\xcf\xd3\n");object(1,"<< /Type /Catalog /Pages 2 0 R >>");std::ostringstream tree;fmt(tree)<<"<< /Type /Pages /Count "<<p.pages()<<" /Resources "<<resources.str()<<" /Kids [";for(unsigned i=0;i<p.pages();++i)tree<<7+2*i<<" 0 R ";tree<<"] >>";object(2,tree.str());
    const char* names[]={"Courier","Courier-Oblique","Courier-Bold","Courier-BoldOblique"};for(unsigned i=0;i<4;++i)object(3+i,std::string("<< /Type /Font /Subtype /Type1 /BaseFont /")+names[i]+" /Encoding /WinAnsiEncoding >>");
    std::size_t mark=0;for(unsigned page=0;page<p.pages();++page){unsigned id=7+2*page;const double ph=p.pageHeightExact(page)/30.0;std::ostringstream d;fmt(d)<<"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 "<<ph<<"] /Contents "<<id+1<<" 0 R >>";object(id,d.str());std::ostringstream content;fmt(content)<<"q 0 0 612 "<<ph<<" re W n 1 0 0 1 0 "<<ph-792.0<<" cm 0 g 0 G\n";while(mark<p.marks.size()&&p.marks[mark].page==page)glyph(content,p.marks[mark++],forms,unicode);content<<"Q\n";std::string bytes=content.str();std::ostringstream stream;fmt(stream)<<"<< /Length "<<bytes.size()<<" >>\nstream\n"<<bytes<<"endstream";object(id+1,stream.str());}
    for(Forms::const_iterator i=forms.begin();i!=forms.end();++i){const Mark&m=*i->second.mark;std::ostringstream content;fmt(content);MatrixFormDraw draw(content);textMatrixDots(m,draw);const std::string bytes=content.str();std::ostringstream form;fmt(form)<<"<< /Type /XObject /Subtype /Form /FormType 1 /BBox [0 ";if(m.style.pointHalf)form<<((m.style.tall?-24.0:-12.0)*m.style.pointScale());else form<<(m.style.tall?-24:-12);form<<" "<<m.advance*.2<<" 0] /Resources << >> /Length "<<bytes.size()<<" >>\nstream\n"<<bytes<<"endstream";object(i->second.id,form.str());}
    auto u=unicode.begin();
    for(unsigned bank=0;bank<banks;++bank){
      UnicodeMap subset;for(unsigned i=0;i<224&&u!=unicode.end();++i,++u)subset[u->first]=32+i;
      std::ostringstream font;fmt(font)<<"<< /Type /Font /Subtype /Type1 /BaseFont /Courier /Encoding << /Type /Encoding /BaseEncoding /WinAnsiEncoding /Differences [32 ";
      for(unsigned i=0;i<subset.size();++i)font<<"/question ";
      font<<"] >> /ToUnicode "<<next+1<<" 0 R >>";object(next,font.str());
      const std::string cmap=unicodeCMap(subset,bank);std::ostringstream stream;fmt(stream)<<"<< /Length "<<cmap.size()<<" >>\nstream\n"<<cmap<<"endstream";object(next+1,stream.str());
      next+=2;
    }
    if(mark!=p.marks.size())throw std::runtime_error("Invalid printer page order");long xref=std::ftell(out_);if(xref<0)throw std::runtime_error("PDF offset failed");std::ostringstream x;fmt(x)<<"xref\n0 "<<offsets_.size()<<"\n0000000000 65535 f \n";for(std::size_t i=1;i<offsets_.size();++i)x<<std::setw(10)<<std::setfill('0')<<offsets_[i]<<" 00000 n \n";x<<"trailer\n<< /Size "<<offsets_.size()<<" /Root 1 0 R >>\nstartxref\n"<<xref<<"\n%%EOF\n";put(x.str());
  }
};
}
#endif
