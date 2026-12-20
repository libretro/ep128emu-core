#ifndef EP128EMU_CBM_PRINTER_PDF_HPP
#define EP128EMU_CBM_PRINTER_PDF_HPP
#include "cbm_printer_paper.hpp"
#include <cstdio>
#include <sstream>
#include <iomanip>
#include <locale>
#include <stdexcept>
#include <map>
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
  typedef std::map<unsigned long,MatrixForm> Forms;
  static bool matrixMark(const Mark&m){return !m.bitmap&&!cbmCell(m.value)&&m.value!=' ';}
  static unsigned long matrixKey(const Mark&m){const Style&s=m.style;const unsigned flags=(s.nlq?1U:0U)|(s.italic?2U:0U)|(s.bold?4U:0U)|(s.wide?8U:0U)|(s.condensed?16U:0U)|(s.elite?32U:0U)|(s.strike?64U:0U)|(s.script<0?128U:s.script>0?256U:0U);return (static_cast<unsigned long>(m.value)*128U+unsigned(m.advance))*512U+flags;}
  struct MatrixFormDraw {std::ostringstream& s;explicit MatrixFormDraw(std::ostringstream& a):s(a){}void operator()(double x,double y,double w,double h){s<<x*.2<<' '<<-(y+h)*.2<<' '<<w*.2<<' '<<h*.2<<" re f\n";}};
  static void glyph(std::ostringstream& s,const Mark&m,const Forms& forms){
    const Style& st=m.style;const double x=(90+m.x)*.2,y=m.y*.2,base=(m.y+38+(st.script<0?8:st.script>0?-12:0))*.2,advance=m.advance*.2;
    if(m.bitmap){for(int pin=0;pin<7;++pin)if(m.value&(1<<pin))rect(s,x+.6-.44,y+pin-.44,.88,.88);return;}
    if(st.reverse){rect(s,x,y,advance,9);s<<"1 g 1 G\n";}
    if(cbmCell(m.value)){CellDraw d(s,x,y);cbmCellRuns(m.value,m.advance,d);}
    else if(m.value!=' '){Forms::const_iterator f=forms.find(matrixKey(m));if(f==forms.end())throw std::runtime_error("Missing matrix form");s<<"q 1 0 0 1 "<<x<<' '<<792-y<<" cm /G"<<f->second.id<<" Do Q\n";
      // Preserve text selection/search independently of visible ink geometry.
      if(m.value<=255){const unsigned font=st.bold?(st.italic?4:3):(st.italic?2:1);const char* hex="0123456789ABCDEF";const unsigned ch=m.value;const double size=st.script?6.2:9.6;s<<"BT /F"<<font<<' '<<size<<" Tf 3 Tr 1 0 0 1 "<<x<<' '<<792-base<<" Tm <"<<hex[ch>>4]<<hex[ch&15]<<"> Tj ET\n";}
    }
    if(st.underline){s<<"0.4 w\n";line(s,x,base+.5,x+advance,base+.5);}if(st.reverse)s<<"0 g 0 G\n";
  }
public:
  explicit PdfWriter(std::FILE* f):out_(f),offsets_(1,0){}
  void write(const Paper& p){
    if(!out_||p.pages()>(0xffffffffU-7U)/2U)throw std::runtime_error("PDF document cannot be represented");
    Forms forms;for(std::size_t i=0;i<p.marks.size();++i)if(matrixMark(p.marks[i]))forms[matrixKey(p.marks[i])].mark=&p.marks[i];
    const unsigned firstForm=7+2*p.pages();if(forms.size()>0xffffffffU-firstForm)throw std::runtime_error("PDF matrix form count invalid");
    unsigned next=firstForm;std::ostringstream resources;fmt(resources)<<"<< /Font << /F1 3 0 R /F2 4 0 R /F3 5 0 R /F4 6 0 R >> /XObject << ";for(Forms::iterator i=forms.begin();i!=forms.end();++i){i->second.id=next++;resources<<"/G"<<i->second.id<<' '<<i->second.id<<" 0 R ";}resources<<">> >>";
    put("%PDF-1.4\n%\xe2\xe3\xcf\xd3\n");object(1,"<< /Type /Catalog /Pages 2 0 R >>");std::ostringstream tree;fmt(tree)<<"<< /Type /Pages /Count "<<p.pages()<<" /Resources "<<resources.str()<<" /Kids [";for(unsigned i=0;i<p.pages();++i)tree<<7+2*i<<" 0 R ";tree<<"] >>";object(2,tree.str());
    const char* names[]={"Courier","Courier-Oblique","Courier-Bold","Courier-BoldOblique"};for(unsigned i=0;i<4;++i)object(3+i,std::string("<< /Type /Font /Subtype /Type1 /BaseFont /")+names[i]+" /Encoding /WinAnsiEncoding >>");
    std::size_t mark=0;for(unsigned page=0;page<p.pages();++page){unsigned id=7+2*page;const double ph=p.pageHeightExact(page)/30.0;std::ostringstream d;fmt(d)<<"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 "<<ph<<"] /Contents "<<id+1<<" 0 R >>";object(id,d.str());std::ostringstream content;fmt(content)<<"q 0 0 612 "<<ph<<" re W n 1 0 0 1 0 "<<ph-792.0<<" cm 0 g 0 G\n";while(mark<p.marks.size()&&p.marks[mark].page==page)glyph(content,p.marks[mark++],forms);content<<"Q\n";std::string bytes=content.str();std::ostringstream stream;fmt(stream)<<"<< /Length "<<bytes.size()<<" >>\nstream\n"<<bytes<<"endstream";object(id+1,stream.str());}
    for(Forms::const_iterator i=forms.begin();i!=forms.end();++i){const Mark&m=*i->second.mark;std::ostringstream content;fmt(content);MatrixFormDraw draw(content);textMatrixDots(m,draw);const std::string bytes=content.str();std::ostringstream form;fmt(form)<<"<< /Type /XObject /Subtype /Form /FormType 1 /BBox [0 -12 "<<m.advance*.2<<" 0] /Resources << >> /Length "<<bytes.size()<<" >>\nstream\n"<<bytes<<"endstream";object(i->second.id,form.str());}
    if(mark!=p.marks.size())throw std::runtime_error("Invalid printer page order");long xref=std::ftell(out_);if(xref<0)throw std::runtime_error("PDF offset failed");std::ostringstream x;fmt(x)<<"xref\n0 "<<offsets_.size()<<"\n0000000000 65535 f \n";for(std::size_t i=1;i<offsets_.size();++i)x<<std::setw(10)<<std::setfill('0')<<offsets_[i]<<" 00000 n \n";x<<"trailer\n<< /Size "<<offsets_.size()<<" /Root 1 0 R >>\nstartxref\n"<<xref<<"\n%%EOF\n";put(x.str());
  }
};
}
#endif
