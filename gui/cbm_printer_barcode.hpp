#ifndef EP128EMU_PRINTER_BARCODE_HPP
#define EP128EMU_PRINTER_BARCODE_HPP
#include <string>
#include <vector>
namespace PrinterPreview {
// Standard symbology module encodings. Each character is a paper/ink module;
// POSTNET additionally uses '2' for a shorter bar.
inline bool barcodeDigits(const std::string& s){
  for(size_t i=0;i<s.size();++i)if(s[i]<'0'||s[i]>'9')return false;
  return !s.empty();
}
inline char barcodeMod10(const std::string& s){
  unsigned sum=0;for(size_t i=0;i<s.size();++i)sum+=(s[s.size()-1-i]-'0')*(i%2?1:3);
  return char('0'+(10-sum%10)%10);
}
inline bool barcodeCheck(std::string& s,unsigned n,bool add){
  if(s.size()!=n-(add?1U:0U)||!barcodeDigits(s))return false;
  if(add)s+=barcodeMod10(s);
  return s[s.size()-1]==barcodeMod10(s.substr(0,s.size()-1));
}
inline void barcodeWidths(std::string& out,const char* widths,bool firstInk=true){
  bool ink=firstInk;
  for(;*widths;++widths){out.append(unsigned(*widths-'0'),ink?'1':'0');ink=!ink;}
}
inline bool escpBarcode(unsigned type,std::string& data,bool check,std::string& out){
  static const char* left[]={"0001101","0011001","0010011","0111101","0100011","0110001","0101111","0111011","0110111","0001011"};
  static const char* even[]={"0100111","0110011","0011011","0100001","0011101","0111001","0000101","0010001","0001001","0010111"};
  static const char* parity[]={"LLLLLL","LLGLGG","LLGGLG","LLGGGL","LGLLGG","LGGLLG","LGGGLL","LGLGLG","LGLGGL","LGGLGL"};
  if(type==0||type==1||type==3){
    if(!barcodeCheck(data,type==0?13:type==1?8:12,check))return false;
    std::string s=type==3?"0"+data:data;
    const unsigned start=type==1?0:1,half=type==1?4:6;
    out="101";
    for(unsigned i=0;i<half;++i)out+=(type!=1&&parity[s[0]-'0'][i]=='G'?even:left)[s[start+i]-'0'];
    out+="01010";
    for(unsigned i=start+half;i<s.size();++i){const char* l=left[s[i]-'0'];for(;*l;++l)out+=*l=='1'?'0':'1';}
    out+="101";return true;
  }
  if(type==4){
    if(!barcodeDigits(data))return false;
    std::string small=data;
    if(data.size()==11||data.size()==12){
      if(!barcodeCheck(data,12,check))return false;
      const std::string q=data.substr(0,11);const char ns=q[0];if(ns!='0'&&ns!='1')return false;
      if(q[3]<='2'&&q.substr(4,4)=="0000")small=q.substr(0,3)+q.substr(8,3)+q[3]+data[11];
      else if(q[4]=='0'&&q.substr(5,4)=="0000")small=q.substr(0,4)+q.substr(9,2)+"3"+data[11];
      else if(q[5]=='0'&&q.substr(6,4)=="0000")small=q.substr(0,5)+q[10]+"4"+data[11];
      else if(q.substr(6,4)=="0000"&&q[10]>='5')small=q.substr(0,6)+q[10]+data[11];
      else return false;
    }else{
      if(small.size()!=8-(check?1U:0U))return false;
      const char d=small[6];std::string q;
      if(d<='2')q=small.substr(0,3)+d+"0000"+small.substr(3,3);
      else if(d=='3')q=small.substr(0,4)+"00000"+small.substr(4,2);
      else if(d=='4')q=small.substr(0,5)+"00000"+small.substr(5,1);
      else q=small.substr(0,6)+"0000"+d;
      const char digit=barcodeMod10(q);
      if(check)small+=digit;else if(small[7]!=digit)return false;
    }
    if(small[0]!='0'&&small[0]!='1')return false;
    static const char* p[]={"GGGLLL","GGLGLL","GGLLGL","GGLLLG","GLGGLL","GLLGGL","GLLLGG","GLGLGL","GLGLLG","GLLGLG"};
    out="101";
    for(unsigned i=0;i<6;++i)out+=((p[small[7]-'0'][i]=='G')==(small[0]=='0')?even:left)[small[i+1]-'0'];
    out+="010101";data=small;return true;
  }
  if(type==2){
    if(!barcodeDigits(data)||data.size()<2||data.size()>255)return false;
    if(check)data+=barcodeMod10(data);
    if(data.size()&1)data="0"+data;
    static const char* digits[]={"11331","31113","13113","33111","11313","31311","13311","11133","31131","13131"};
    out="1010";
    for(size_t i=0;i<data.size();i+=2)
      for(unsigned j=0;j<5;++j){out.append(digits[data[i]-'0'][j]-'0','1');out.append(digits[data[i+1]-'0'][j]-'0','0');}
    out+="11101";return true;
  }
  if(type==5){
    const std::string alphabet="0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-. $/+%";
    static const unsigned patterns[]={0x034,0x121,0x061,0x160,0x031,0x130,0x070,0x025,0x124,0x064,0x109,0x049,0x148,0x019,0x118,0x058,0x00d,0x10c,0x04c,0x01c,0x103,0x043,0x142,0x013,0x112,0x052,0x007,0x106,0x046,0x016,0x181,0x0c1,0x1c0,0x091,0x190,0x0d0,0x085,0x184,0x0c4,0x0a8,0x0a2,0x08a,0x02a};
    if(data.empty()||data.size()>255)return false;
    unsigned sum=0;for(size_t i=0;i<data.size();++i){size_t v=alphabet.find(data[i]);if(v==std::string::npos)return false;sum+=unsigned(v);}
    if(check)data+=alphabet[sum%43];
    for(size_t i=0;i<=data.size()+1;++i){
      unsigned v=i==0||i==data.size()+1?0x094:patterns[alphabet.find(data[i-1])];
      for(unsigned j=0;j<9;++j)out.append((v&(1U<<(8-j)))?3:1,j%2?'0':'1');
      if(i!=data.size()+1)out+='0';
    }
    return true;
  }
  if(type==6){
    if(data.size()<2||data.size()>255||data[0]<'A'||data[0]>'C')return false;
    static const char* widths[]={
      "212222","222122","222221","121223","121322","131222","122213","122312","132212","221213","221312","231212","112232","122132","122231","113222","123122","123221","223211","221132","221231","213212","223112","312131","311222","321122","321221","312212","322112","322211","212123","212321","232121","111323","131123","131321","112313","132113","132311","211313","231113","231311","112133","112331","132131","113123","113321","133121","313121","211331","231131","213113","213311","213131","311123","311321","331121","312113","312311","332111","314111","221411","431111","111224","111422","121124","121421","141122","141221","112214","112412","122114","122411","142112","142211","241211","221114","413111","241112","134111","111242","121142","121241","114212","124112","124211","411212","421112","421211","212141","214121","412121","111143","111341","131141","114113","114311","411113","411311","113141","114131","311141","411131","211412","211214","211232","2331112"};
    const char set=data[0];data.erase(0,1);
    if(set=='C'){if(!barcodeDigits(data))return false;if(data.size()&1)data="0"+data;}
    unsigned sum=103+set-'A',weight=1;barcodeWidths(out,widths[sum]);
    for(size_t i=0;i<data.size();++i){
      const unsigned c=static_cast<unsigned char>(data[i]);unsigned v;
      if(set=='C'){v=(c-'0')*10+data[++i]-'0';}
      else if(set=='A'){if(c>95)return false;v=c<32?c+64:c-32;}
      else {if(c<32||c>127)return false;v=c-32;}
      sum+=v*weight++;barcodeWidths(out,widths[v]);
    }
    // Code 128 always requires its symbol check character.
    barcodeWidths(out,widths[sum%103]);barcodeWidths(out,widths[106]);return true;
  }
  if(type==7){
    if(!barcodeDigits(data)||(data.size()!=(check?5U:6U)&&data.size()!=(check?9U:10U)&&data.size()!=(check?11U:12U)))return false;
    unsigned sum=0;for(size_t i=0;i<data.size();++i)sum+=data[i]-'0';
    if(check)data+=char('0'+(10-sum%10)%10);else if(sum%10)return false;
    static const char* p[]={"11222","22211","22121","22112","21221","21212","21122","12221","12212","12122"};
    out="10";for(size_t i=0;i<data.size();++i){const char* a=p[data[i]-'0'];for(;*a;++a){out+=*a;out+='0';}}
    out+='1';return true;
  }
  return false;
}
}
#endif
