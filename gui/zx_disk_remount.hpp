// GUI-only Spectrum disk persistence; no automatic firmware install.
#ifndef EP128EMU_ZX_DISK_REMOUNT_HPP
#define EP128EMU_ZX_DISK_REMOUNT_HPP
#include <string>
#include <vector>
#include <stdexcept>
#include "c15_sha256.hpp"
namespace Ep128EmuZXRemount {
struct Slot {
  std::string path,sha;
  bool protect,writable;
  Slot():protect(true),writable(false){}
};
struct Family {
  std::string rom;
  Slot slots[4];
  void clear(){*this=Family();}
};
struct State {
  Family families[2];
  void clear(){families[0].clear();families[1].clear();}
  template<class DB> void bind(DB& db) {
    for(unsigned f=0;f<2;++f) {
      const std::string key=std::string("gui.zxRemount.")+(f?"trd":"sdd");
      db.createKey(key+".romSHA256",families[f].rom);
      for(unsigned n=0;n<4;++n) {
        const std::string k=key+"."+char('0'+n);
        Slot& s=families[f].slots[n];
        db.createKey(k+".path",s.path);
        db.createKey(k+".sha256",s.sha);
        db.createKey(k+".protect",s.protect);
        db.createKey(k+".writable",s.writable);
      }
    }
  }
};
inline bool validSHA(const std::string& s) {
  return s.size()==64 && s.find_first_not_of("0123456789abcdef")==std::string::npos;
}
inline bool absoluteRegularCandidate(const std::string& p) {
  if(p.empty()||p.find('\0')!=std::string::npos||p.size()>4096U)return false;
#ifdef WIN32
  if(p.size()>=512U || p.size()<3U)return false;
  const auto separator=[](char c){return c=='/'||c=='\\';};
  if(((p[0]>='a'&&p[0]<='z')||(p[0]>='A'&&p[0]<='Z')) &&
     p[1]==':' && separator(p[2])) return true;
  // Ordinary UNC paths are absolute as well (including shared VM folders).
  // Do not admit device namespaces, streams, incomplete shares or pipes.
  // inspect() still checks the opened handle, geometry and content hash.
  if(!separator(p[0]) || !separator(p[1]))return false;
  size_t start=2U;unsigned component=0;
  for(size_t i=2U;i<=p.size();++i) {
    if(i<p.size()&&!separator(p[i]))continue;
    if(i==start)return false;
    const std::string part=p.substr(start,i-start);
    if(part=="."||part==".."||part.back()=='.'||part.back()==' ')
      return false;
    std::string lower;
    for(char c:part) {
      if(static_cast<unsigned char>(c)<32U ||
         c==':'||c=='?'||c=='*'||c=='"'||c=='<'||c=='>'||c=='|')
        return false;
      lower+=char(c>='A'&&c<='Z'?c+('a'-'A'):c);
    }
    if(component==1U && (lower=="ipc$"||lower=="pipe"||lower=="mailslot"))return false;
    ++component;start=i+1U;
  }
  return component>=3U;
#else
  return p[0]=='/';
#endif
}
inline bool sameROM(const Family& f,const std::string& hash) {
  return validSHA(hash) && f.rom==hash;
}
// Only original supported bundled firmware variants share automatic media
// restore eligibility. Experimental external firmware retains exact SHA matching.
inline bool knownROM(unsigned family,const std::string& h) {
  if(family==0)
    return h=="390676d90c1e932fc99bbde7eb3218d9683d64bdf14bf3ab28d32edcee212223" ||
           h=="01f6e7223d93b9b777bced17498191f6866970f3bbc18d19afa9857660432531";
  if(family==1)
    return h=="91259fca6a8ded428cc24046f5b48b31d4043f2afbd9087d8946eaf4e10d71a5" ||
           h=="e21d37271d087eab5ef8f88d8f3a58c8c19da1fa857b9790eaa974b231db9e13" ||
           h=="1a029b414f474dfa80dfa4272338e1dd23b7d08615be9db127a2404e2b5e5acf";
  return false;
}
inline bool compatibleROM(const Family& f,unsigned family,const std::string& hash) {
  return family<2 && (sameROM(f,hash) || (knownROM(family,f.rom)&&knownROM(family,hash)));
}
}
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
#include "speccydos_media.hpp"
#include "betadisk_media.hpp"
#include "betadisk_bundled_rom.hpp"
#include "c09_disk_file_identity.hpp"
#include "c09_disk_media.hpp"
#include "speccydos.hpp"
#include "betadisk.hpp"
#include "sdd_journal.hpp"
#ifndef WIN32
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <cerrno>
#endif
namespace Ep128EmuZXRemount {
struct Media {
  Ep128Emu::C09DiskMedia geometry;
  std::string sha;
};
inline Media inspect(const std::string& path,unsigned family) {
  if(family>=2||!absoluteRegularCandidate(path)||path.size()<4U)
    throw std::runtime_error("not an absolute regular disk image");
  std::string suffix=path.substr(path.size()-4U);
  for(size_t i=0;i<suffix.size();++i)
    suffix[i]=char(std::tolower(static_cast<unsigned char>(suffix[i])));
  if(suffix!=(family?".trd":".sdd"))throw std::runtime_error("wrong disk format");
  std::vector<uint8_t> bytes;
#ifdef WIN32
  const std::wstring w=Ep128EmuSpeccyMedia::widePath(path);
  HANDLE h=CreateFileW(w.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
      0,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,0);
  if(h==INVALID_HANDLE_VALUE)throw std::runtime_error("disk unavailable");
  BY_HANDLE_FILE_INFORMATION a,b;
  bool ok=GetFileType(h)==FILE_TYPE_DISK && GetFileInformationByHandle(h,&a) &&
      !(a.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) &&
      a.nFileSizeHigh==0 && (a.nFileSizeLow==655360U||(family&&a.nFileSizeLow==163840U));
  try {
    if(ok) {
      bytes.resize(a.nFileSizeLow);DWORD n=0;
      ok=ReadFile(h,bytes.data(),DWORD(bytes.size()),&n,0) &&
          n==bytes.size() && GetFileInformationByHandle(h,&b) &&
          a.nFileSizeHigh==b.nFileSizeHigh && a.nFileSizeLow==b.nFileSizeLow &&
          CompareFileTime(&a.ftLastWriteTime,&b.ftLastWriteTime)==0;
    }
  }catch(...){CloseHandle(h);throw;}
  CloseHandle(h);
#else
  int fd=::open(path.c_str(),O_RDONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
  if(fd<0)throw std::runtime_error("disk unavailable");
  struct stat a,b;
  bool ok=::fstat(fd,&a)==0 && S_ISREG(a.st_mode) &&
      (a.st_size==655360||(family&&a.st_size==163840));
  try {
    if(ok) {
      bytes.resize(size_t(a.st_size));size_t pos=0;
      while(pos<bytes.size()) {
        const ssize_t n=::read(fd,bytes.data()+pos,bytes.size()-pos);
        if(n<0&&errno==EINTR)continue;
        if(n<=0){ok=false;break;}
        pos+=size_t(n);
      }
      ok=ok && ::fstat(fd,&b)==0 && a.st_dev==b.st_dev && a.st_ino==b.st_ino &&
          a.st_size==b.st_size && a.st_mtime==b.st_mtime && a.st_ctime==b.st_ctime;
#ifdef __APPLE__
      ok=ok && a.st_mtimespec.tv_nsec==b.st_mtimespec.tv_nsec &&
          a.st_ctimespec.tv_nsec==b.st_ctimespec.tv_nsec;
#else
      ok=ok && a.st_mtim.tv_nsec==b.st_mtim.tv_nsec &&
          a.st_ctim.tv_nsec==b.st_ctim.tv_nsec;
#endif
    }
  }catch(...){::close(fd);throw;}
  ::close(fd);
#endif
  if(!ok)throw std::runtime_error("invalid or changed disk image");
  Media m;
  m.geometry=Ep128Emu::C09DiskMedia(
      family?Ep128Emu::C09DiskMedia::BetaTRD:Ep128Emu::C09DiskMedia::SpeccySDD,
      bytes.size()==655360U?80:40,bytes.size()==655360U?2:1);
  m.sha=Ep128EmuC15SHA256::hex(bytes);
  return m;
}
inline Slot capture(const std::string& path,unsigned family,
                    const Ep128Emu::FloppyDrive& drive,bool writable) {
  Slot s;
  if(!drive.haveDisk())return s;
  const uint64_t identity=drive.getRewindImageIdentity();
  if(!identity)throw std::runtime_error("mounted image identity unavailable");
  const Media m=inspect(path,family);
  if(drive.getRewindImageIdentity()!=identity)
    throw std::runtime_error("mounted image identity changed");
  s.path=path;s.sha=m.sha;s.writable=writable;
  s.protect=drive.getIsWriteProtected()||!writable;
  return s;
}
// Called with the VM lock held, after every mounted drive has been synced.
// Capture to a local value; a failing identity check must not destroy the live owner.
inline Family captureFamily(unsigned family,const std::string& rom,
    ZX128::SpeccyDOSBus* sp,ZX128::BetaDiskBus* bd,const std::string paths[4],
    const std::string& speccyA) {
  if(family>=2 || !validSHA(rom) ||
     (family==0 && (!sp||bd)) || (family==1 && (!bd||sp)))
    throw std::runtime_error("ZX disk: invalid ROM or controller owner");
  Family saved;saved.rom=rom;
  for(unsigned n=0;n<4;++n) {
    Ep128Emu::FloppyDrive& d=sp?sp->getDrive(n):bd->getDrive(n);
    if(!d.haveDisk())continue;
    const std::string& path=(sp && n==0)?speccyA:paths[n];
    saved.slots[n]=capture(path,family,d,
                 sp?d.isNativeSDDWritable():bd->isWritableCopyMounted(n));
  }
  return saved;
}
inline void appendIssue(std::string& w,unsigned n,const char* reason) {
  if(!w.empty())w+="\n";
  w+="Drive ";w+=char('A'+n);w+=": ";w+=reason;
}
  // Use backend mutators under the VM lock; preserve read-only status.
inline bool restore(const Slot& s,unsigned family,unsigned slot,
    ZX128::SpeccyDOSBus* sp,ZX128::BetaDiskBus* bd,bool betaWritableROM,
    const std::string paths[4],std::string& warnings) {
  if(s.path.empty())return false;
  try {
    if(family>=2||slot>=4||!validSHA(s.sha))throw std::runtime_error("invalid saved record");
    if((family==0&&(!sp||bd))||(family==1&&(!bd||sp)))
      throw std::runtime_error("controller mismatch");
    const Media m=inspect(s.path,family);
    if(m.sha!=s.sha)throw std::runtime_error("image changed; insert manually");
    for(unsigned i=0;i<4;++i)if(i!=slot) {
      const bool occupied=sp?sp->getDrive(i).haveDisk():bd->isDiskMounted(i);
      if(occupied&&(paths[i].empty()||c09ZXSameHostImage(s.path,paths[i])))
        throw std::runtime_error("image already mounted or unknown");
    }
    if(sp) {
      Ep128Emu::FloppyDrive& d=sp->getDrive(slot);
      if(d.haveDisk())throw std::runtime_error("drive occupied");
      if(Ep128Emu::SDDJournal::pending(s.path))throw std::runtime_error("pending SDD journal");
      if(s.writable)try{d.setDiskImageFile(s.path,80,2,16,256,false,true);}
        catch(...){if(d.haveDisk())throw;}
      if(!d.haveDisk())d.setDiskImageFile(s.path,80,2,16,256,true);
      d.setUserWriteProtected(s.protect||!d.isNativeSDDWritable());
    }else{
      if(bd->isDiskMounted(slot))throw std::runtime_error("drive occupied");
      if(s.writable&&betaWritableROM)
        try{bd->mountWritableTRD(slot,s.path,m.geometry.tracks,m.geometry.sides);}
        catch(...){if(bd->isDiskMounted(slot))throw;}
      if(!bd->isDiskMounted(slot))
        bd->mountProtectedExisting(slot,s.path,m.geometry.tracks,m.geometry.sides);
      bd->setWriteProtected(slot,s.protect||!bd->isWritableCopyMounted(slot));
    }
    return true;
  }catch(const std::exception& e){appendIssue(warnings,slot,e.what());}
   catch(...){appendIssue(warnings,slot,"could not restore image");}
  return false;
}
}
#endif
#endif
