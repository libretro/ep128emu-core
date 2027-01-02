#ifndef EP128EMU_TVC256_HOSTIO_HPP
#define EP128EMU_TVC256_HOSTIO_HPP
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
namespace Ep128Emu {class VirtualMachine;}
namespace TVC64 {class Memory;
class TVC256HostIO {
  struct Entry {std::string name;uint32_t size;uint8_t attr;};
  Ep128Emu::VirtualMachine* vm=nullptr;
  std::FILE* file=nullptr;
  uint32_t fileBase=0,fileSize=0;
  std::string cwd;
  std::vector<Entry> dir;
  size_t dirPos=0;bool dirOpen=false;
  uint64_t epoch_=0;
  bool path(const std::string&,std::string&) const;
  bool list(const std::string&,std::vector<Entry>&) const;
  bool stat(const std::string&,Entry&) const;
  std::FILE* open(const std::string&) const;
public:
  ~TVC256HostIO(){close();}
  void bind(Ep128Emu::VirtualMachine* p){if(p!=vm){if(vm)close();vm=p;}}
  const std::string& directory()const{return cwd;}
  void restoreDirectory(const std::string&);
  void close();bool active()const{return file||dirOpen;}
  uint64_t epoch()const{return epoch_;}
  uint8_t call(Memory&,uint8_t,const uint8_t*,size_t,std::vector<uint8_t>&,bool,size_t);
};
}
#endif
