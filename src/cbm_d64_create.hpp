#ifndef EP128EMU_CBM_D64_CREATE_HPP
#define EP128EMU_CBM_D64_CREATE_HPP
#include "system.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <stdexcept>
#ifdef WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
namespace Ep128EmuCbmD64 {
// Host-only standard 35-track D64, formatted empty; no guest memory writes.
inline void createEmpty(const char *path)
{
  if (!path || !*path) throw std::invalid_argument("Missing D64 path");
  std::FILE *f = Ep128Emu::fileOpen(path, "wbx");
  if (!f) throw std::runtime_error("Cannot create D64 (destination must not exist)");
  uint8_t empty[256] = {0}, bam[256] = {0}, directory[256] = {0};
  bam[0]=18; bam[1]=1; bam[2]=0x41;
  for (unsigned t=1;t<=35;++t) {
    unsigned n=t<=17?21:t<=24?19:t<=30?18:17;
    uint32_t bits=(uint32_t(1)<<n)-1;
    if (t==18) { bits &= ~uint32_t(3); n-=2; }
    unsigned i=4+(t-1)*4;
    bam[i]=uint8_t(n);
    for (unsigned j=0;j<3;++j) bam[i+1+j]=uint8_t(bits>>(j*8));
  }
  std::fill(bam+0x90,bam+0xAB,uint8_t(0xA0));
  const char label[]="EMPTY DISK";
  std::copy(label,label+sizeof(label)-1,bam+0x90);
  bam[0xA2]='0'; bam[0xA3]='0'; bam[0xA5]='2'; bam[0xA6]='A';
  directory[1]=255;
  bool ok=true;
  for (unsigned i=0;i<683 && ok;++i) {
    const uint8_t* sector=i==357?bam:i==358?directory:empty;
    ok=std::fwrite(sector,1,256,f)==256;
  }
  if (ok) ok=std::fflush(f)==0 && !std::ferror(f);
  if (ok) {
#ifdef WIN32
    ok=::_commit(::_fileno(f))==0;
#else
    ok=::fsync(::fileno(f))==0;
#endif
  }
  if (std::fclose(f)!=0) ok=false;
  if (!ok) {
    // Only the file just created with exclusive ownership, never an old image.
    (void)Ep128Emu::fileRemove(path);
    throw std::runtime_error("Cannot write/sync new D64 image");
  }
}
}
#endif
