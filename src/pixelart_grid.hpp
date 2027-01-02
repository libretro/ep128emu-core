// Host-only native pixel grid for pixel-art filters. GPL-2.0-or-later.
#ifndef EP128EMU_PIXELART_GRID_HPP
#define EP128EMU_PIXELART_GRID_HPP
#include "scale2x.hpp"
#include <stdint.h>
#include <algorithm>
#include <vector>
namespace Ep128Emu { namespace PixelArt {
// A packet covers 16 raster samples. Its tag retains the original pixel
// count, even when adjacent source colours are identical. No colour heuristic.
inline unsigned linePitch(const unsigned char *data, size_t bytes) {
  static const unsigned char pitches[17]={16,16,8,2,4,0,1,0,2,0,0,0,0,0,0,0,1};
  if(!data)return 1;
  size_t at=0;unsigned pitch=16;
  for(unsigned slot=0;slot<48;slot++) {
    if(at>=bytes)return 1;
    const unsigned tag=data[at];
    if(tag>16||!pitches[tag]||bytes-at<tag+1)return 1;
    pitch=std::min(pitch,unsigned(pitches[tag]));at+=tag+1;
  }
  return at==bytes?pitch:1;
}
struct NativeGrid {
  unsigned height,field;
  unsigned char pitch[576];
  unsigned short first[576],last[576];
  NativeGrid():height(0),field(0){}
  void bands(unsigned count) {
    height=count;
    for(unsigned y=0;y<count;) {
      unsigned end=y+1;while(end<count&&pitch[end]==pitch[y])end++;
      for(unsigned n=y;n<end;n++){first[n]=y;last[n]=end;}
      y=end;
    }
  }
  template<class Line> void frame(Line *const *lines) {
    bool even=false,odd=false;
    for(unsigned y=2;y<578;y++)if(lines[y]){if(y&1)odd=true;else even=true;}
    // Both fields retain their independent data; a progressive field is
    // decoded once, rather than presented to the filter as duplicated rows.
    height=(even&&odd)?576:288;field=(!even&&odd)?1:0;
    for(unsigned y=0;y<height;y++) {
      const unsigned n=lineNumber(y);const unsigned char *data=0;size_t bytes=0;
      if(lines[n])lines[n]->getLineData(data,bytes);
      pitch[y]=data?linePitch(data,bytes):1;
    }
    bands(height);
  }
  unsigned lineNumber(unsigned y) const{return height==576?y+2:y*2+2+field;}
};
// Packed native rows use stride 768; each band keeps the finest packet pitch
// present on its rows. Mixed modes within one row therefore retain all detail.
// Different row grids clamp at their boundary, never sample unrelated columns.
template<class Pixel> bool nativeViewport(const Pixel *src,const NativeGrid& grid,
    Pixel *intermediate,Pixel *dst,size_t dw,size_t dh,bool four,Pixel blank=Pixel(0)) {
  if(!src||!dst||src==dst||!dw||!dh||!grid.height||grid.height>576||
     dw>0x7FFFFFFFU||dh>0x7FFFFFFFU||(four&&(!intermediate||intermediate==src||intermediate==dst)))return false;
  for(unsigned y=0;y<grid.height;) {
    const unsigned pitch=grid.pitch[y],end=grid.last[y];
    if(!pitch||16%pitch||grid.first[y]!=y||end<=y||end>grid.height)return false;
    if(four&&!scale2x(src+size_t(y)*768,768/pitch,end-y,768,
                      intermediate+size_t(y)*3072,1536))return false;
    y=end;
  }
  const unsigned factor=four?4:2;
  std::vector<size_t> columns(dw);size_t mappedWidth=0;
  const size_t fieldOffset=grid.height==288?grid.field*(factor/2):0;
  for(size_t y=0;y<dh;y++) {
    const size_t sampleY=size_t((uint64_t(2*y+1)*grid.height*factor)/(uint64_t(dh)*2));
    if(sampleY<fieldOffset){std::fill_n(dst+y*dw,dw,blank);continue;}
    const size_t vy=sampleY-fieldOffset;
    const unsigned row=unsigned(vy/factor),top=grid.first[row],end=grid.last[row];
    const size_t width=768/grid.pitch[row];
    // Reuse the horizontal phase map across rows; no division per pixel.
    if(width!=mappedWidth){
      for(size_t x=0;x<dw;x++)columns[x]=size_t((uint64_t(2*x+1)*width*factor)/(uint64_t(dw)*2));
      mappedWidth=width;
    }
    const Pixel *band=four?intermediate+size_t(top)*3072:src+size_t(top)*768;
    const size_t sw=width*(four?2:1),sh=(end-top)*(four?2:1);
    for(size_t x=0;x<dw;x++) {
      const size_t vx=columns[x];
      dst[y*dw+x]=sampleScale2x(band,sw,sh,four?1536:768,vx,vy-size_t(top)*factor);
    }
  }
  return true;
}
} }
#endif
