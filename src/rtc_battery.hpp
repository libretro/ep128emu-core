// RTC battery-backed storage helpers. No guest or snapshot state.
// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef EP128EMU_RTC_BATTERY_HPP
#define EP128EMU_RTC_BATTERY_HPP
#include "ep128emu.hpp"
#include "system.hpp"
#include <atomic>
#include <cstdio>
#include <cstring>
#ifdef WIN32
# ifndef NOMINMAX
#  define NOMINMAX
# endif
# include <windows.h>
# include <io.h>
#else
# include <unistd.h>
# include <sys/file.h>
#endif
namespace Ep128Emu {
namespace RTCBattery {
  inline uint32_t checksum(const uint8_t* p, size_t n) {
    uint32_t v=2166136261U;
    for(size_t i=0;i<n;++i)v=(v^p[i])*16777619U;
    return v;
  }
  inline std::string path(const char* name) {
    return getEp128EmuHomeDirectory()+"/"+name;
  }
  inline uint64_t read64(const uint8_t* p) {
    uint64_t v=0;for(unsigned i=0;i<8;i++)v|=uint64_t(p[i])<<(8*i);return v;
  }
  inline void write64(uint8_t* p,uint64_t v) {
    for(unsigned i=0;i<8;i++)p[i]=uint8_t(v>>(8*i));
  }
  inline bool read(const std::string& p,const char* magic,uint8_t* b,size_t n) {
    if(n<8)return false;
    std::FILE* f=fileOpen(p.c_str(),"rb");if(!f)return false;
    bool ok=std::fread(b,1,n,f)==n&&std::fgetc(f)==EOF&&!std::ferror(f);
    std::fclose(f);
    if(!ok||std::memcmp(b,magic,4)!=0)return false;
    uint32_t sum=0;for(unsigned i=0;i<4;i++)sum|=uint32_t(b[n-4+i])<<(i*8);
    return sum==checksum(b,n-4);
  }
  // Serialize a read/merge/replace across emulator instances sharing a profile.
  // Stable lock inode, never unlink the lock file; OS releases it on exit.
  class Lock {
    std::FILE* f_;
  public:
    explicit Lock(const std::string& p):f_(fileOpen((p+".lock").c_str(),"a+b")) {
      if(!f_)return;
#ifdef WIN32
      OVERLAPPED ov={0};
      HANDLE h=(HANDLE)_get_osfhandle(_fileno(f_));
      bool ok=h!=INVALID_HANDLE_VALUE&&LockFileEx(h,LOCKFILE_EXCLUSIVE_LOCK|LOCKFILE_FAIL_IMMEDIATELY,0,1,0,&ov);
#else
      bool ok=flock(fileno(f_),LOCK_EX|LOCK_NB)==0;
#endif
      if(!ok){std::fclose(f_);f_=0;}
    }
    ~Lock(){if(f_)std::fclose(f_);}
    explicit operator bool()const{return f_!=0;}
    Lock(const Lock&)=delete;Lock&operator=(const Lock&)=delete;
  };
  inline bool replace(const std::string& p,uint8_t* b,size_t n) {
    if(n<8)return false;
    uint32_t sum=checksum(b,n-4);
    for(unsigned i=0;i<4;i++)b[n-4+i]=uint8_t(sum>>(i*8));
    static std::atomic<unsigned long> serial(0);
    char suffix[80];
#ifdef WIN32
    unsigned long pid=(unsigned long)GetCurrentProcessId();
#else
    unsigned long pid=(unsigned long)getpid();
#endif
    std::string tmp;std::FILE* f=0;
    for(int attempt=0;attempt<8&&!f;attempt++){
      std::snprintf(suffix,sizeof(suffix),".tmp.%lu.%lu",pid,++serial);
      tmp=p+suffix;f=fileOpen(tmp.c_str(),"wbx");
    }
    if(!f)return false;
    bool ok=std::fwrite(b,1,n,f)==n;
    if(std::fflush(f)!=0)ok=false;
#ifdef WIN32
    if(ok&&_commit(_fileno(f))!=0)ok=false;
#else
    if(ok&&fsync(fileno(f))!=0)ok=false;
#endif
    if(std::fclose(f)!=0)ok=false;
    if(ok){
#ifdef WIN32
      wchar_t from[4096],to[4096];convertUTF8(from,tmp.c_str(),4096);convertUTF8(to,p.c_str(),4096);
      ok=MoveFileExW(from,to,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
#else
      ok=std::rename(tmp.c_str(),p.c_str())==0;
#endif
    }
    if(!ok)fileRemove(tmp.c_str());
    return ok;
  }
}
}
#endif
