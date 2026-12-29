// SPDX-License-Identifier: GPL-2.0-or-later
// Included inside Ep128ImgConv so we can validate against the actual writer.
namespace {
using Plane = CharacterSource::Bytes;
void requireCH(bool ok,const char *reason="Inconsistent character image or LPT")
{
  if(!ok)throw Ep128Emu::Exception(reason);
}
int wordCH(const Plane &p,size_t i)
{
  requireCH(i+2<=p.size());
  return p[i]+256*p[i+1];
}
Plane readCH(const std::string &path,size_t limit)
{
  std::unique_ptr<FILE,int(*)(FILE*)> f(Ep128Emu::fileOpen(path.c_str(),"rb"),std::fclose);
  if(!f)throw std::runtime_error("Cannot read character image component: "+path);
  requireCH(!std::fseek(f.get(),0,SEEK_END));
  long n=std::ftell(f.get());
  requireCH(n>0 && size_t(n)<=limit && !std::fseek(f.get(),0,SEEK_SET),
            "Empty or oversized character image component");
  Plane bytes(static_cast<size_t>(n));
  requireCH(std::fread(bytes.data(),1,bytes.size(),f.get())==bytes.size());
  return bytes;
}
int geometryCH(CharacterSource &s,const unsigned char *lp)
{
  int mode=lp[1]&14,depth=lp[1]&96,mask=lp[3]&192;
  requireCH(mode==6 || mode==8 || mode==10,"Expected a CH64, CH128 or CH256 display");
  s.width=(lp[3]&63)-lp[2];
  checkModernLPTWidth(s.width);
  int base=depth==0 ? (!mask?0:mask==192?3:2) :
           depth==32 && !mask ? 1 : depth==32 && mask==128 ? 5 :
           depth==64 && !mask ? 4 : -1;
  requireCH(base>=0,"Unsupported character colour selection");
  s.type=(12-mode)*10+20+base;
  return VideoMode(s.type).count;
}
// EXOS file offsets differ from the loader's 0100h addresses by 240.
void programCH(CharacterSource &s,Plane &file)
{
  requireCH(file.size()>=16 && wordCH(file,0)==0x0500 &&
            size_t(wordCH(file,2))+16==file.size(),"Invalid Enterprise program header");
  Plane payload;
  if(Ep128Compress::unpackM3Program(payload,file)){
    file.resize(16);
    file[2]=static_cast<unsigned char>(payload.size());
    file[3]=static_cast<unsigned char>(payload.size()>>8);
    file.insert(file.end(),payload.begin(),payload.end());
    s.format=18;
  } else s.format=0;
  size_t start=size_t(programStart()-240),first=start+16;
  requireCH(file.size()>=first+16 &&
            std::equal(imageDisplayCode+4,imageDisplayCode+sizeof(imageDisplayCode),file.begin()+4),
            "Expected an epimgconv picture program or M3 SFX");
  s.border=file[start-4];s.bias=file[start-3];
  requireCH(file.size()==start+256U*file[start-2]+file[start-1]);
  int count=geometryCH(s,file.data()+first);
  size_t end=first;
  while(end+16<=file.size() && file[end+1]==file[first+1]){
    s.height+=256-file[end];
    requireCH(s.height<=288);
    end+=16;
  }
  size_t stride=end-start+(s.height<288?80:64);
  requireCH(s.height && start+stride<=file.size());
  bool fields=file[start+stride-15]==0x12;
  if(fields)s.type+=10;
  size_t mapStart=start+stride*(fields?2:1);
  requireCH(mapStart<=file.size());
  size_t fontStart=size_t(wordCH(file,first+6))*count;
  requireCH(fontStart>=240 && fontStart-240>mapStart && fontStart-240<file.size());
  fontStart-=240;
  s.cell=int((file.size()-fontStart)/count);
  requireCH(s.cell>=1 && s.cell<=256 && (file.size()-fontStart)%count==0);
  size_t total=s.height*(fields?2:1);
  requireCH(total%s.cell==0);
  size_t bytes=0;
  for(size_t row=0;row<total/s.cell;row++){
    size_t pos=first+16*row;
    if(fields && s.cell==1)pos=first+(row&1)*stride+16*(row/2);
    requireCH(pos+16<=end+(fields && s.cell==1 ? (row&1)*stride : 0));
    int width=(file[pos+3]&63)-file[pos+2];
    checkModernLPTWidth(width);
    bytes+=width;
  }
  requireCH(mapStart+bytes<=fontStart);
  s.map.assign(file.begin()+mapStart,file.begin()+mapStart+bytes);
  s.font.assign(file.begin()+fontStart,file.end());
  for(int f=0;f<=int(fields);f++)
    for(size_t pos=first+f*stride;pos<end+f*stride;pos+=16){
      s.lpt.insert(s.lpt.end(),file.begin()+pos,file.begin()+pos+16);
      std::fill(s.lpt.end()-12,s.lpt.end()-8,0);
    }
}
void bundleCH(CharacterSource &s,const std::string &base)
{
  s.lpt=readCH(base+".lpt",2*6144*16);
  requireCH(s.lpt.size()%16==0,"Truncated LPT");
  int count=geometryCH(s,s.lpt.data());
  s.font=readCH(base+".fnt",count*256);
  requireCH(s.font.size()%count==0,"Invalid font length");
  s.cell=int(s.font.size()/count);
  s.map=readCH(base+".bin",46*12288);
  int blocks=int(s.lpt.size()/16);
  bool fields=s.cell==1 ? blocks>6144 : 256-s.lpt[0]!=s.cell;
  int rows=blocks/(fields && s.cell>1 ? 2 : 1);
  requireCH(rows<=12288/s.cell);
  int total=rows*s.cell;
  s.ambiguous=s.cell==1 && rows%2==0 && rows<=6144;
  if(fields)s.type+=10;
  s.height=total/(fields?2:1);
  if(s.type%10==4){
    Plane value=readCH(base+".fxb",4);
    int digits=0;
    for(unsigned char c:value){
      if(c=='\r' || c=='\n')break;
      requireCH(c>='0' && c<='9' && ++digits<=2,"Invalid FIXBIAS");
      s.bias=s.bias*10+c-'0';
    }
    std::string text=std::to_string(s.bias);
    std::string actual(value.begin(),value.end());
    requireCH(s.bias<=31 && (actual==text || actual==text+"\n" || actual==text+"\r\n"),"Invalid FIXBIAS");
  }
}
}
void CharacterSource::configure(ImageConvConfig &c) const
{
  c.modern=true;c.conversionType=type;c.outputFormat=format;
  c.width=width;c.height=height;c.characterHeight=cell;c.characterReserve=0;
  c.borderColor=border;c.halfWidth=c.halfHeight=c.skipBiasColors=false;
  c.modernPalette=single?0:1;c.modernStep=cell;
  if(type%10==4)c.fixBias=bias;
}

std::unique_ptr<ImageData> CharacterSource::render() const
{
  VideoMode v(type);
  int vm=v.pairs()?4:v.base==4?78:v.samples()==4?46:14;
  int flags=!v.fields?0:v.pairs()?0x9C:single?0x90:0x94;
  std::unique_ptr<ImageData> im(new ImageData(width,height,vm,0,!single,flags,0,v.groups()));
  im->setModern();im->glyphCount=v.count;im->cellHeight=cell;im->altMask=lpt[3]&192;
  im->screen.resize(size_t(width)*height*(v.fields?2:1)/cell);im->glyphs=font;im->setBorderColor(border);im->setFixBias(0,bias);
  int fields=v.fields?2:1,blocks=int(lpt.size()/16)/fields;
  for(int f=0;f<fields;f++){
    int y=0;
    for(int j=0;j<blocks;j++){
      auto lp=lpt.data()+(f*blocks+j)*16;
      for(int n=256-lp[0];n>0;n--,y++)
        for(int i=0;i<im->paletteSize();i++)im->setPaletteColor(y*fields+f,i,lp[8+i]);
    }
  }
  // The original input was not stored. Error and replacement costs refer
  // to the exact decoded image at Open, even after subsequent manual edits.
  im->editSamples.resize(size_t(im->getPixelWidth())*im->getPixelHeight()*3);
  ImageConvConfig cfg;
  configure(cfg);
  CharacterDocument doc(*im,cfg);
  // Restore a rectangular editing surface using an existing code that
  // renders the border on every line. Never assume that code zero is blank.
  size_t offset=0;
  bool fieldOrder=false;
  if(format==17 && cell==1 && v.fields)
    for(size_t pos=16;pos<lpt.size();pos+=16)
      if(lpt[pos+2]!=lpt[2] || lpt[pos+3]!=lpt[3]){fieldOrder=true;break;}
  for(int i=0;i<doc.rows;i++){
    int r=fieldOrder ? (i%blocks)*2+i/blocks : i;
    int block=cell==1 && v.fields ? (r&1)*blocks+r/2 : r;
    auto lp=lpt.data()+16*block;
    int x=lp[2]-(31-width/2),n=(lp[3]&63)-lp[2];
    requireCH(x>=0 && n>0 && x+n<=width && offset+n<=map.size());
    auto dst=doc.sheet.map.begin()+r*width;
    if(n<width){
      auto blank=std::find_if(doc.codes.begin(),doc.codes.end(),[&](int code){
        for(int j=0;j<doc.w*cell;j++)
          if(doc.ink(r*width,code,j)!=border)return false;
        return true;
      });
      requireCH(blank!=doc.codes.end(),"No character matches the border in this row");
      std::fill_n(dst,width,*blank);
    }
    std::copy_n(map.begin()+offset,n,dst+x);
    offset+=n;
  }
  requireCH(offset==map.size(),"Extra character map data");
  doc.publish(*im);
  for(int i=0;i<int(im->screen.size());i++)
    for(int j=0;j<doc.w*doc.h;j++){
      int k=doc.ink(i,im->screen[i],j);
      float *p=im->editSamples.data()+size_t(doc.position(i,j))*3;
      p[0]=doc.y[k];p[1]=doc.u[k];p[2]=doc.v[k];
    }
  return im;
}

std::unique_ptr<CharacterSource> CharacterSource::open(const std::string &name,
                                                        std::unique_ptr<ImageData> *decoded)
{
  size_t dot=name.find_last_of('.');
  std::string ext=dot==std::string::npos?"":name.substr(dot);
  for(char &c:ext)if(c>='A' && c<='Z')c+=32;
  bool raw=ext==".lpt" || ext==".fnt" || ext==".fxb" || ext==".bin";
  bool program=ext==".com";
  if(!program && (!raw || ext==".bin")){
    std::unique_ptr<FILE,int(*)(FILE*)> f(Ep128Emu::fileOpen(name.c_str(),"rb"),std::fclose);
    program=f && std::fgetc(f.get())==0 && std::fgetc(f.get())==5;
    if(program && raw){
      std::unique_ptr<FILE,int(*)(FILE*)> sibling(
        Ep128Emu::fileOpen((name.substr(0,dot)+".lpt").c_str(),"rb"),std::fclose);
      if(sibling)program=false;
    }
  }
  if(!program && !raw)return nullptr;
  std::unique_ptr<CharacterSource> s(new CharacterSource);
  Plane file;
  if(program){
    file=readCH(name,65551);
    programCH(*s,file);
  } else bundleCH(*s,name.substr(0,dot));
  VideoMode v(s->type);
  int fields=v.fields?2:1;
  requireCH(s->height>=1 && s->height<=6144 && s->height%v.fieldStep(s->cell)==0);
  int rows=s->height*fields/s->cell,blocks=s->cell==1?s->height:rows;
  requireCH(s->lpt.size()==size_t(blocks*fields)*16,
            "LPT, map and font dimensions do not match");
  int mask=s->lpt[3]&192;
  int legal=(v.count-1)|((mask&64)<<1)|((mask&128)>>1);
  for(auto code:s->map)requireCH(!(code&~legal),"Invalid character code for this font and ALTIND");
  // The smallest centred canvas containing every LPB retains its NICK position.
  s->width=1;
  size_t packed=0;
  for(int i=0;i<blocks*fields;i++){
    auto lp=s->lpt.data()+16*i;
    int left=lp[2],right=lp[3]&63;
    requireCH(left>=8 && right<=54 && left<right);
    s->width=std::max(s->width,std::max(2*(31-left),2*(right-31)-1));
    if(i<blocks || s->cell==1)packed+=right-left;
    else requireCH(lp[2]==lp[2-16*blocks] && lp[3]==lp[3-16*blocks],
                   "Interlaced character rows must share margins");
    requireCH(256-lp[0]==VideoMode::blockLines(s->cell,fields,i/blocks,i%blocks)
              && lp[1]==s->lpt[1] && (lp[3]&192)==mask && wordCH(s->lpt,i*16+4)==0
              && wordCH(s->lpt,i*16+6)==0,"Invalid LPB geometry, mode or address");
    if(!std::equal(lp+8,lp+16,s->lpt.data()+8))s->single=false;
  }
  requireCH(packed==s->map.size(),"Character map length does not match LPB widths");
  // Rebuild every byte, including interlace sync, LD1, LD2 and font padding.
  auto image=s->render();
  if(program){
    Plane expected;
    bool plain=true;
    planProgram(*image,expected,nullptr,plain,nullptr,&s->lpt);
    requireCH(file==expected,"Program does not match the character display layout");
  } else {
    auto bundle=makeModernBundle("check",*image,false,&s->lpt);
    requireCH(bundle[2].data==s->lpt,"LPT does not match the supplied character data");
  }
  if(decoded)*decoded=std::move(image);
  return s;
}
