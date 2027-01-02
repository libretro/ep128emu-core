// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <vector>
#include <algorithm>
#include <cmath>
namespace Ep128ImgConv {
// Match the existing 64x64 Bayer orientation at smaller periods.
inline float bayerThreshold(int x,int y,int size)
{
  unsigned rank=0;
  for (int n=size;n>1;n>>=1,x>>=1,y>>=1)
    rank=rank*4+(((x^y)&1)*2+(y&1));
  return (float(rank)+0.5f)/float(size*size);
}
class ImageData;
int programStart();
std::vector<unsigned char> programLPT(const ImageData &, int *fileBytes=nullptr);
// Keep 0..19 unchanged. Units preserve the machine and palette family.
struct VideoMode {
  int id, base, family, count;
  bool fields, tvc, block, ch, pixel;
  explicit VideoMode(int v) : id(v), base(v%10), family(v/20),
    count(family >= 2 && family <= 4 ? 64 << (family-2) : 0),
    fields((v/10)&1), tvc(base>=7), block(family==1), ch(count!=0),
    pixel(!family && base<6) {}
  static void fit(int &chars,int &fieldHeight,double aspect) {
      if (chars < 1) {
        int limit = -chars;
        chars = std::max(1, int(fieldHeight * aspect * .125 + .9));
        if (limit > 0 && chars > limit) {
          chars = limit;
          fieldHeight = std::max(1, int(chars / (aspect * .125) + .9));
        }
      } else {
        int limit = -fieldHeight;
        fieldHeight = std::max(1, int(chars / (aspect * .125) + .9));
        if (limit > 0 && fieldHeight > limit) {
          fieldHeight = limit;
          chars = std::max(1, int(fieldHeight * aspect * .125 + .9));
        }
      }
  }
  bool valid() const {
    return id>=0 && (!family || (block && (base==6 || base==8 || base==9))
        || (ch && base<=5));
  }
  static bool program(int out) { return out==0 || out==18; }
  bool canSkipBias() const {
    return (pixel && base>=2 && base<=4) || (ch && base==4);
  }
  // Independent field rasters must not splice a shared map or font.
  template<class Config> bool fieldScales(const Config &c) const {
    return c.modern && fields && !tvc && ((pixel && base<5) ||
           (base==6 && (!block || c.blockHeight==1)));
  }
  template<class Config> bool alternating(const Config &c) const {
    return fieldScales(c) && c.oddColorErrorScale>=0.05 &&
           c.oddColorErrorScale!=c.colorErrorScale;
  }
  int reserveLimit() const { return count/4; }
  // Keep the high slots in each physical block free, including all ALTIND aliases.
  bool reserved(int glyph,int requested,int altMask) const {
    if (!ch || requested<=0) return false;
    int blocks=count/64, total=std::min(requested,reserveLimit());
    int rank=glyph/64;
    // ALTIND mask 0x40 selects inks with code bit 7. Visit both
    // 128-glyph banks before taking another slot in either one.
    if (blocks==4 && altMask==0x40)
      rank=((rank&1)<<1)|(rank>>1);
    int n=total/blocks+(rank<total%blocks);
    return (glyph&63)>=64-n;
  }
  bool groups() const { return ch && base==5; }
  bool pairs() const { return ch && (base==2 || base==3); }
  int samples() const { return base==4 ? 2 : (base==1 || groups()) ? 4 : 8; }
  // Palette boundaries cannot split a character, attribute cell or line pair.
  static int alignBand(int rows,int unit) {
    return ((rows+unit-1)/unit)*unit;
  }
  template<class Config> int unit(const Config &c) const {
    return ch ? c.characterHeight : block ? c.blockHeight :
           pixel && c.halfHeight ? (fields ? 4 : 2) : 1;
  }
  int fieldStep(int cell) const {
    return fields && !(cell&1) ? cell/2 : cell;
  }
  template<class Config> int fieldAlignment(const Config &c) const {
    return fieldStep(unit(c));
  }
  // With odd block heights the field containing the first line alternates.
  static int blockLines(int height,int n,int field,int index) {
    if (n==1 || height==1) return height;
    return (height+1-((field+index)&1))/2;
  }
  // Interlaced fonts store the even glyph lines first. An odd cell
  // height swaps the starting field on every subsequent map row.
  static int fontLine(int height,int line) {
    return line/2+(line&1)*((height+1)/2);
  }
  int pixelsPerColumn(bool half) const {
    if (ch) return samples();
    if (base==6) return 8;
    return (pixel && half ? 8 : 16) >> (base==0 || base==7 ? 0 :
           base==1 || base==8 ? 1 : base==5 ? 3 : 2);
  }
  struct CharacterLayout {
    int height, map, font, lpt, extra, pad;
    int bytes() const { return map+font+lpt+extra+pad; }
  };
  // A single-line map row occurs in just one field, taller rows in both.
  CharacterLayout layout(int cols,int lines,int cell,int start) const {
    int n=fields ? 2 : 1, rows=lines*n/cell;
    int map=cols*rows, lpt=16*(cell==1 ? 1 : n)*rows;
    int extra=start ? n*(lines<288 ? 96 : 80) : 0;
    int pad=start ? (-(start+map+lpt+extra))&(count-1) : 0;
    return {cell,map,count*cell,lpt,extra,pad};
  }
  template<class Config> CharacterLayout smallestFont(const Config &c,double aspect) const {
    CharacterLayout best={};
    if (!ch || !valid() || (!program(c.outputFormat) && c.outputFormat!=17)) return best;
    int cols=c.width,lines=c.height;
    if (cols<1 || lines<1) {
      if (!(aspect>0) || (cols<1 && lines<1)) return best;
      fit(cols,lines,aspect);
    }
    int fitted=lines;
    if (c.height<=0) lines-=lines%fieldAlignment(c);
    int start=program(c.outputFormat) ? programStart() : 0;
    if (cols<1 || cols>46 || lines<1 || lines>(start ? 288 : 6144)) return best;
    int limit=start ? 0xFD30+240-start : 65536;
    for (int cell=1;cell<=256;cell++) {
      int perField=fieldStep(cell);
      // Changing the divisor must not change an inferred output height.
      if (lines%perField || fitted-lines>=perField) continue;
      auto candidate=layout(cols,lines,cell,start);
      if (candidate.bytes()>limit) continue;
      if (!best.height || candidate.bytes()<best.bytes() ||
          (candidate.bytes()==best.bytes() && cell==c.characterHeight))
        best=candidate;
    }
    return best;
  }
  // Every colour transition of an integer nearest-neighbour enlargement
  // lies on a multiple of the original pixel pitch in both dimensions.
  static int pixelRepeat(const unsigned char *rgb,int w,int h) {
    auto gcd=[](int a,int b) {
      while (b) { int r=a%b; a=b; b=r; }
      return a;
    };
    int pitch=gcd(w,h);
    bool changed=false;
    for (int y=0;y<h && pitch>1;y++) {
      const unsigned char *p=rgb+y*w*3;
      for (int x=0;x<w && pitch>1;x++,p+=3) {
        if (x%pitch && (p[0]!=p[-3] || p[1]!=p[-2] || p[2]!=p[-1]))
          pitch=gcd(pitch,x);
        if (y%pitch && (p[0]!=p[-w*3] || p[1]!=p[1-w*3] || p[2]!=p[2-w*3]))
          pitch=gcd(pitch,y);
        if (!changed && (p[0]!=rgb[0] || p[1]!=rgb[1] || p[2]!=rgb[2])) changed=true;
      }
    }
    return changed ? pitch : 1;
  }
  // With nearest sampling a source pixel spans floor(t) or ceil(t) samples.
  // Normalise their variance by the squared mean. Below 1:1, resolution
  // already enters through screen area, so do not encourage extra cropping.
  static double uniformity(double t) {
    if (t<=1) return 1;
    double f=t-std::floor(t);
    return t*t/(t*t+f*(1-f));
  }
  template<class Config> bool screenSize(const Config &c, int sw, int sh,
                                        int &cols, int &lines,int repeat=1) const {
    if (!valid() || sw<=0 || sh<=0) return false;
    const int n=fields ? 2 : 1;
    const bool legacy=c.outputFormat>=7 && c.outputFormat<=9;
    const int dx=block && base==9 ? 2 : 1;
    const int dy=legacy ? 9 : fieldAlignment(c);
    const int maxW=tvc ? 32 : legacy ? 42 : 46;
    const int maxH=tvc ? 256 : legacy ? 243 : 288;
    const int fitMode=c.modernFit<0 ? c.scaleMode : c.modernFit;
    const int px=pixelsPerColumn(c.halfWidth);
    const bool grid=repeat>1 || (c.modernFilter<0 ? c.noInterpolation : c.modernFilter==0);
    const int start=ch && program(c.outputFormat) ? programStart() : 0;
    double best=-1;
    int area=0;
    for (int h=dy;h<=maxH;h+=dy) {
      for (int w=dx;w<=maxW;w+=dx) {
        if (c.outputFormat==7 && 2*w*h>16384) continue;
        if (ch && layout(w,h,c.characterHeight,start).bytes()>
            (start ? 0xFD30+240-start : 65536)) continue;
        double score;
        if (fitMode==2) {
          // Native never rescales. Maximise visible samples, then minimise padding.
          score=double(std::min(sw,w*px))*std::min(sh,h*n);
        } else {
          // Same physical aspect as resample(): eight display units per column.
          double sx=8.0*w/sw,sy=double(h)/sh;
          double fraction=std::min(sx,sy)/std::max(sx,sy);
          score=w*h*fraction*fraction;
          if (grid) {
            double scale=repeat*(fitMode ? std::max(sx,sy) : std::min(sx,sy));
            double ux=uniformity(scale*c.scaleX*px/8);
            double uy=uniformity(scale*c.scaleY*n/(pixel && c.halfHeight ? 2 : 1));
            double regular=ux*uy;
            // Put a premium on a consistent pixel grid in both axes.
            score*=regular*regular*regular*regular;
          }
        }
        if (score>best || (score==best && w*h<area)) {
          best=score; area=w*h;
          cols=w; lines=h;
        }
      }
    }
    return best>=0;
  }
  template<class Config> bool accepts(const Config &c, int out) const {
    if (tvc) return out>=11 && out<=16;
    if (program(out) || out==17) return true;
    if (family || (pixel && (c.halfWidth || c.halfHeight))) return false;
    if (out>=1 && out<=5) return true;
    if (fields || out<6 || out>10) return false;
    if (out==6) return base==1;
    return !(out==7 && base==6) && (base==5 ||
      (c.modernPalette<0 ? c.paletteResolution : c.modernPalette)==0);
  }
};
}
