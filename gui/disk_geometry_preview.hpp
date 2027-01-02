#ifndef EP128EMU_DISK_GEOMETRY_PREVIEW_HPP
#define EP128EMU_DISK_GEOMETRY_PREVIEW_HPP

#include "system.hpp"
#include <sys/stat.h>
#ifdef WIN32
# include <io.h>
#else
# include <fcntl.h>
# include <unistd.h>
#endif
#include <cstdio>
#include <cstring>
#include <string>

namespace Ep128Emu {

// A host-only inspection. It never sets controller geometry, changes a
// filename, opens for writing or claims that a filesystem is mountable.
struct DiskGeometryPreview {
  enum Type { Unknown, FAT12, ExdosFAT, ApricotFAT, EarlyFAT, SDD, TRD,
              Uncertain };
  Type type;
  unsigned tracks, sides, sectors, bytes;
  bool regular;
  DiskGeometryPreview(Type t=Unknown, unsigned tr=0, unsigned h=0,
                      unsigned s=0, unsigned b=0)
      : type(t), tracks(tr), sides(h), sectors(s), bytes(b), regular(false) {}
  bool known() const { return type>=FAT12 && type<=TRD; }
  const char *name() const {
    switch (type) {
    case FAT12: return "FAT12";
    case ExdosFAT: return "EXDOS/VT-DOS FAT";
    case ApricotFAT: return "Apricot FAT";
    case EarlyFAT: return "Early DOS FAT";
    case SDD: return "SpeccyDOS SDD";
    case TRD: return "TR-DOS TRD";
    default: return "Unknown";
    }
  }
  std::string geometry() const {
    char b[64];
    std::snprintf(b,sizeof(b),"%u/%u/%u/%u",tracks,sides,sectors,bytes);
    return b;
  }
  std::string displayGeometry() const {
    if (tracks<=80) return geometry();
    char b[64];
    std::snprintf(b,sizeof(b),"80+%u/%u/%u/%u",tracks-80,sides,sectors,bytes);
    return b;
  }
};

namespace DiskGeometryDetail {
inline void add(DiskGeometryPreview &result, unsigned &matches,
                const DiskGeometryPreview &candidate) {
  result=candidate; result.regular=true; ++matches;
}
struct ReadFile {
  std::FILE *f;
  explicit ReadFile(std::FILE *p): f(p) {}
  ~ReadFile() { if (f) std::fclose(f); }
private:
  ReadFile(const ReadFile&);
  ReadFile& operator=(const ReadFile&);
};
inline unsigned le16(const unsigned char *p) {
  return unsigned(p[0]) | (unsigned(p[1]) << 8);
}
inline unsigned long long le32(const unsigned char *p) {
  return le16(p) | (static_cast<unsigned long long>(le16(p+2)) << 16);
}
inline bool sectorSize(unsigned n) {
  return n==128 || n==256 || n==512 || n==1024;
}
inline bool clusterSize(unsigned n) {
  return n && n<=128 && !(n&(n-1));
}
inline bool geometry(unsigned tr,unsigned h,unsigned s,unsigned b,
                     unsigned long long size) {
  return tr && tr<=254 && h>=1 && h<=2 && s>=1 && s<=240 &&
         sectorSize(b) && static_cast<unsigned long long>(tr)*h*s*b==size;
}
inline bool fatID(unsigned n) { return n==0xF0 || n>=0xF8; }
inline bool fatPrefix(std::FILE *f, unsigned long long size,
                      unsigned long long offset, unsigned media) {
  unsigned char sig[3];
  return offset<=size && size-offset>=3 && offset<=0x7FFFFFFFULL &&
         std::fseek(f,long(offset),SEEK_SET)==0 &&
         std::fread(sig,1,3,f)==3 && sig[0]==media &&
         sig[1]==255 && sig[2]==255;
}
inline bool checkFAT(std::FILE *f, unsigned long long size,
                     const unsigned char *b, unsigned bytes,
                     unsigned long long total) {
  const unsigned cl=b[2], reserved=le16(b+3), copies=b[5],
                 roots=le16(b+6), media=b[10], fat=le16(b+11);
  if (!clusterSize(cl)||!reserved||!copies||copies>7||!roots||
      !fatID(media)||!fat||!sectorSize(bytes)) return false;
  const unsigned long long rootSectors=(32ULL*roots+bytes-1)/bytes;
  const unsigned long long firstData=reserved+1ULL*copies*fat+rootSectors;
  if (firstData>=total) return false;
  const unsigned long long clusters=(total-firstData)/cl;
  if (!clusters||clusters>=4085||((clusters+2)*3+1)/2>1ULL*fat*bytes)
    return false;
  // All advertised copies must agree on the reserved FAT entries.
  for (unsigned i=0;i<copies;++i)
    if (!fatPrefix(f,size,(reserved+1ULL*i*fat)*bytes,media)) return false;
  return true;
}
inline std::FILE *openRegular(const std::string &path,
                              unsigned long long &size) {
  if (path.empty() || path.compare(0,4,"\\\\.\\")==0 ||
      path.compare(0,4,"\\\\?\\")==0) return 0;
#ifdef WIN32
  struct _stat st;
  if (fileStat(path.c_str(),&st)!=0 || (st.st_mode&_S_IFMT)!=_S_IFREG ||
      st.st_size<0) return 0;
  std::FILE *f=fileOpen(path.c_str(),"rb");
  if (!f) return 0;
  if (_fstat(_fileno(f),&st)!=0 || (st.st_mode&_S_IFMT)!=_S_IFREG ||
      st.st_size<0) { std::fclose(f); return 0; }
#else
  struct stat st;
  if (stat(path.c_str(),&st)!=0 || !S_ISREG(st.st_mode)) return 0;
  // Nonblocking open also avoids waiting on a FIFO substituted after stat.
  int fd=open(path.c_str(),O_RDONLY|O_NONBLOCK);
  if (fd<0) return 0;
  if (fstat(fd,&st)!=0 || !S_ISREG(st.st_mode) || st.st_size<0) {
    close(fd); return 0;
  }
  std::FILE *f=fdopen(fd,"rb");
  if (!f) { close(fd); return 0; }
#endif
  size=static_cast<unsigned long long>(st.st_size);
  return f;
}
} // namespace DiskGeometryDetail

inline DiskGeometryPreview previewDiskGeometry(const std::string &path) {
  using namespace DiskGeometryDetail;
  typedef DiskGeometryPreview P;
  unsigned long long size=0;
  ReadFile file(openRegular(path,size));
  std::FILE *f=file.f;
  P result;
  if (!f) return result;
  result.regular=true;
  // Only short, fixed-position reads; never load the whole image.
  unsigned char b[2304]={0};
  size_t got=std::fread(b,1,sizeof(b),f);
  if (got<128) return result;
  unsigned matches=0;
  bool suspicious=false;
  // DOS 2+ BIOS Parameter Block, including EXDOS's specific volume marker.
  const unsigned ss=le16(b+11), h=le16(b+26), s=le16(b+24);
  unsigned long long total=le16(b+19);
  if (!total) total=le32(b+32);
  const bool bpb=sectorSize(ss) && clusterSize(b[13]) && fatID(b[21]);
  if (bpb) {
    unsigned long long cylinder=1ULL*h*s;
    if (cylinder && total%cylinder==0 && total/cylinder<=254 &&
        geometry(unsigned(total/cylinder),h,s,ss,size) &&
        checkFAT(f,size,b+11,ss,total))
      add(result,matches,P(std::memcmp(b+64,"VOL_ID",6)==0?P::ExdosFAT:P::FAT12,
            unsigned(total/cylinder),h,s,ss));
    else suspicious=true;
  }
  // Apricot disk label repeats the sector size in its alternate BPB.
  const unsigned as=le16(b+0x0E), at=le16(b+0x12),
                 ah=b[0x16], ar=le16(b+0x10);
  const unsigned char *ab=b+0x50;
  bool ascii=true;
  for (unsigned i=0;i<8;++i)
    if (b[i] && (b[i]<32 || b[i]>126)) ascii=false;
  const bool apricotBPB=ascii && sectorSize(as) && as==le16(ab) &&
                        clusterSize(ab[2]) && fatID(ab[10]);
  if (apricotBPB) {
    unsigned long long n=1ULL*at*ah*ar;
    if (at<=90 && geometry(at,ah,ar,as,size) && le16(ab+8)==n &&
        checkFAT(f,size,ab,as,n))
      add(result,matches,P(P::ApricotFAT,at,ah,ar,as));
    else suspicious=true;
  }
  // Pre-BPB DOS media ID encodes side count and sectors per track.
  // Confirm the exact full geometry and a second reserved FAT signature.
  if (!bpb && !apricotBPB && got>=515 && b[512]>=0xF8 && b[513]==255 && b[514]==255) {
    const unsigned id=b[512], et=(id&4)?40:80, eh=(id&1)?2:1, er=(id&2)?8:9;
    if (geometry(et,eh,er,512,size)) {
      bool second=false;
      for (unsigned i=2;i<=10;++i)
        if (fatPrefix(f,size,i*512ULL,id)) { second=true; break; }
      if (second) add(result,matches,P(P::EarlyFAT,et,eh,er,512));
      else suspicious=true;
    }
  }
  if (std::memcmp(b,"TRKY2",5)==0) {
    unsigned t=b[14]&127, head=(b[14]&128)?2:1, sec=b[15];
    if (!(b[13]&2) && (sec==10 || sec==16) &&
        geometry(t,head,sec,256,size)) add(result,matches,P(P::SDD,t,head,sec,256));
    else suspicious=true;
  }
  if (got>=2280 && b[2279]==16 && b[2275]>=22 && b[2275]<=25) {
    unsigned code=b[2275]-22;
    unsigned t=(code&1)?40:80, head=(code&2)?1:2;
    if (geometry(t,head,16,256,size))
      add(result,matches,P(P::TRD,t,head,16,256));
    else suspicious=true;
  }
  if (matches>1 || (matches==0 && suspicious)) {
    result=P(P::Uncertain); result.regular=true;
  }
  return result;
}
} // namespace Ep128Emu
#endif
