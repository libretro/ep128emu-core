// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef EPIMGCONV_CH_EDIT_HPP
#define EPIMGCONV_CH_EDIT_HPP
#include "epimgconv.hpp"
#include "video.hpp"
#include <algorithm>
#include <memory>
#include <array>
#include <cmath>
#include <vector>

namespace Ep128ImgConv {
// Retain the compact original for returning to the imported settings.
struct CharacterSource {
  typedef std::vector<unsigned char> Bytes;
  int type=0,width=0,height=0,cell=0,border=0,bias=0,format=17;
  bool ambiguous=false,single=true;
  Bytes map,font,lpt;
  void configure(ImageConvConfig &c) const;
  std::unique_ptr<ImageData> render() const;
  static std::unique_ptr<CharacterSource> open(const std::string &name,
                                               std::unique_ptr<ImageData> *decoded=nullptr);
};

struct CharacterSheet {
  typedef unsigned char Byte;
  std::vector<Byte> map,font;
  CharacterSheet() {}
  explicit CharacterSheet(const ImageData &im):map(im.screen),font(im.glyphs) {}
  bool operator==(const CharacterSheet &b) const {return map==b.map && font==b.font;}
};

// Keep physical font addresses distinct from codes. Some ALTIND bits
// participate in both the address and the colour selection.
struct CharacterDocument {
  typedef unsigned char Byte;
  const ImageData &im;
  const VideoMode mode;
  int cols,rows,n,w,h,depth,inks,mask;
  double weight;
  float y[256],u[256],v[256];
  std::vector<int> codes;
  std::vector<std::array<Byte,16>> palettes;
  CharacterSheet sheet;
  struct Plan {
    int victim=-1;
    double delta=0;
    std::vector<std::pair<int,int>> changes;
  };
  CharacterDocument(const ImageData &img,const ImageConvConfig &cfg)
    : im(img),mode(cfg.conversionType),cols(img[8]),rows(int(img.screen.size()/cols)),
      n(img.glyphCount),w(mode.samples()),h(img.cellHeight),depth(8/w),
      inks(cfg.skipBiasColors && mode.canSkipBias()?8:1<<depth),mask(img.altMask),
      weight(cfg.colorErrorScale),palettes(rows*h),sheet(img) {
    if (!mode.ch || n!=mode.count || !rows || !h ||
        sheet.font.size()!=size_t(n*h) || sheet.map.size()!=size_t(cols*rows) ||
        im.editSamples.size()!=size_t(cols*rows)*w*h*3)
      throw Ep128Emu::Exception("Character source unavailable");
    for(int k=0;k<256;k++){
      convertEPColorToYUV(k,y[k],u[k],v[k]);
      if ((k & ~((n-1) | selector()))==0) codes.push_back(k);
    }
    for(int line=0;line<rows*h;line++){
      int f=mode.fields && (line&1), row=mode.fields ? line/2 : line;
      size_t p=im.getPaletteDataOffset(f && (im[5]&4));
      if(im[4])p+=size_t(row/im[4])*im.paletteSize();
      size_t b=im.getFixBiasTableOffset(f && (im[5]&2));
      for(int k=0;k<16;k++)
        palettes[line][k]=Byte(k>=8 ? (b?im[b]*8:0)+k-8 : k<im.paletteSize()?im[p+k]:0);
    }
  }
  int selector() const {return ((mask&64)<<1)|((mask&128)>>1);}
  int group(int c) const {return ((c&selector()&128)>>6)|((c&selector()&64)>>4);}
  int glyph(int c) const {return c&(n-1);}
  // Enumerate colour groups in palette order. Address bits stay fixed.
  // Compare every ink across the cell, including both interlaced fields.
  int variants(int code,int row,std::array<int,4> &out) const {
    int size=0;
    for(int groupIndex=0;groupIndex<8;groupIndex+=2){
      int bits=((groupIndex&2)<<6)|((groupIndex&4)<<4);
      int c=(code&~selector())|bits;
      if((bits&~selector()) || glyph(c)!=glyph(code))continue;
      int i=0;
      for(;i<size;i++){
        int line=row*h;
        for(;line<(row+1)*h;line++){
          auto p=palettes[line].begin();
          if(!std::equal(p+groupIndex,p+groupIndex+inks,p+group(out[i])))break;
        }
        if(line==(row+1)*h)break;
      }
      if(i==size)out[size++]=c;
      else if(c==code)out[i]=code;
    }
    return size;
  }
  int index(int c,int j) const {
    int row=j/w;
    return (mode.fields?VideoMode::fontLine(h,row):row)*n+glyph(c);
  }
  int shift(int x,int z) const {return 7-x-(depth==4?((z&1)*2+(z>>1)):z)*w;}
  int pixel(int c,int j) const {
    int b=sheet.font[index(c,j)],out=0;
    for(int z=0;z<depth;z++)out|=((b>>shift(j%w,z))&1)<<z;
    return out;
  }
  void set(int c,int j,int value) {
    Byte &b=sheet.font[index(c,j)];
    for(int z=0;z<depth;z++){
      int bit=1<<shift(j%w,z);
      b=Byte((b&~bit)|((value>>z)&1?bit:0));
    }
  }
  int ink(int cell,int code,int j) const {
    return palettes[cell/cols*h+j/w][group(code)+pixel(code,j)];
  }
  int position(int i,int j) const {return (i/cols*h+j/w)*cols*w+i%cols*w+j%w;}
  double error(int cell,int code,double cutoff=1e100) const {
    double sum=0;
    for(int j=0;j<w*h && sum<cutoff;j++){
      int c=ink(cell,code,j);
      const float *p=&im.editSamples[size_t(position(cell,j))*3];
      double a=p[0]-y[c],b=p[1]-u[c],d=p[2]-v[c];
      sum+=a*a+weight*(b*b+d*d);
    }
    return sum;
  }
  std::vector<int> usage() const {
    std::vector<int> count(n);
    for(Byte c:sheet.map)count[glyph(c)]++;
    return count;
  }
  // An isolated copy must keep the original ink group, including on CH256.
  int spare(int c) const {
    auto count=usage();
    for(int k:codes)if(!count[glyph(k)] && group(c)==group(k))return k;
    return -1;
  }
  bool isolate(int i) {
    int c=sheet.map[i],k=spare(c);
    if(k<0)return false;
    for(int j=0;j<h;j++)sheet.font[j*n+glyph(k)]=sheet.font[j*n+glyph(c)];
    sheet.map[i]=Byte(k);
    return true;
  }
  // Each occurrence may choose its own replacement using that row's inks.
  // Never reuse the same physical glyph through another ALTIND alias.
  Plan release(int keep) const {
    Plan best;
    std::vector<std::vector<int>> locations(n);
    for(size_t i=0;i<sheet.map.size();i++)locations[glyph(sheet.map[i])].push_back(int(i));
    for(int g=0;g<n;g++){
      if(g==glyph(keep) || locations[g].empty() ||
         ((g^keep)&selector()&(n-1)))continue;
      Plan p;
      p.victim=g;
      for(int i:locations[g]){
        double low=1e100;
        int choice=-1;
        for(int c:codes)if(glyph(c)!=g){
          double e=error(i,c,low);
          if(e<low){low=e;choice=c;}
          if(!low)break;
        }
        p.delta+=low-error(i,sheet.map[i]);
        p.changes.emplace_back(i,choice);
      }
      if(best.victim<0 || p.delta<best.delta ||
         (p.delta==best.delta && p.changes.size()<best.changes.size()))best=std::move(p);
    }
    return best;
  }
  void publish(ImageData &out) const {
    out.screen=sheet.map;
    out.glyphs=sheet.font;
    for(int i=0;i<cols*rows;i++){
      int c=sheet.map[i];
      for(int j=0;j<w*h;j++){
        int x=i%cols*w+j%w,line=i/cols*h+j/w;
        if(mode.pairs() && !(j%w))out.setAttributes(x,line,group(c),group(c)+1);
        out.setPixel(x,line,pixel(c,j));
      }
    }
  }
};
}
#endif
