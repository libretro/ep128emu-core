#ifndef EP128EMU_CBM_BUNDLED_DRIVER_HPP
#define EP128EMU_CBM_BUNDLED_DRIVER_HPP

#include <string>
#include <vector>
#include <stdexcept>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#elif defined(WIN32)
#include <windows.h>
#include "system.hpp"
#elif defined(__linux__)
#include "c15_linux_host.hpp"
#endif
namespace Ep128EmuCbmBundle {
enum Platform { Mac, Windows, Linux };
inline std::string pathForExecutable(const std::string& exe,Platform platform)
{
  if(platform==Mac) {
    const size_t n=exe.rfind("/Contents/MacOS/");
    if(n==std::string::npos) throw std::runtime_error("CBM-MFT: bundled driver requires the installed macOS app");
    return exe.substr(0,n)+"/Contents/Resources/CBM-MFT/CBM.EXT";
  }
  const size_t n=exe.find_last_of(platform==Windows?"/\\":"/");
  if(n==std::string::npos) throw std::runtime_error("CBM-MFT: executable folder unavailable");
  std::string dir=exe.substr(0,n);
  if(platform==Linux && dir.size()>=4 && dir.compare(dir.size()-4,4,"/bin")==0)
    dir.resize(dir.size()-4);
  return dir+"/CBM-MFT/CBM.EXT";
}
inline std::string bundledDriverPath()
{
#ifdef __APPLE__
  uint32_t n=0;(void)_NSGetExecutablePath((char*)0,&n);
  if(n<2 || n>65536) throw std::runtime_error("CBM-MFT: executable path unavailable");
  std::vector<char> b(size_t(n)+1U,0);
  if(_NSGetExecutablePath(b.data(),&n)!=0) throw std::runtime_error("CBM-MFT: executable path unavailable");
  return pathForExecutable(b.data(),Mac);
#elif defined(WIN32)
  std::vector<wchar_t> b(32768,0);
  DWORD n=GetModuleFileNameW(0,b.data(),DWORD(b.size()));
  if(!n || n>=b.size()) throw std::runtime_error("CBM-MFT: executable path unavailable");
  std::string s; Ep128Emu::convertToUTF8(s,b.data());
  return pathForExecutable(s,Windows);
#elif defined(__linux__)
  return pathForExecutable(Ep128EmuLinuxHost::executablePath(),Linux);
#else
  throw std::runtime_error("CBM-MFT: bundled driver path not supported");
#endif
}
// An empty preference selects the portable installed default. Explicit
// user paths (including missing files) are never silently substituted.
inline std::string resolveDriveROMPath(const std::string& preference)
{
  if (!preference.empty()) return preference;
  std::string path=bundledDriverPath();
  path.resize(path.size()-std::string("CBM.EXT").size());
  return path+"dos15412.rom";
}

}
#endif
