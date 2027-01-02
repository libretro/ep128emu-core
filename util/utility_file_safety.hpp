// CLI converters: prevent source clobbering through the same file or an alias.
#ifndef EP128EMU_UTILITY_FILE_SAFETY_HPP
#define EP128EMU_UTILITY_FILE_SAFETY_HPP
#include <cstring>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>
#else
#include <sys/stat.h>
#endif
namespace Ep128EmuUtility {
#ifdef _WIN32
inline bool identity(HANDLE h, BY_HANDLE_FILE_INFORMATION& i) {
  if (h == INVALID_HANDLE_VALUE) return false;
  bool ok = GetFileInformationByHandle(h, &i) != 0;
  CloseHandle(h);
  return ok;
}
inline bool equalIdentity(const BY_HANDLE_FILE_INFORMATION& a, const BY_HANDLE_FILE_INFORMATION& b) {
  return a.dwVolumeSerialNumber == b.dwVolumeSerialNumber && a.nFileIndexHigh == b.nFileIndexHigh && a.nFileIndexLow == b.nFileIndexLow;
}
inline std::wstring utf8Path(const char* p) {
  int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p, -1, 0, 0);
  if (n <= 0) return std::wstring();
  std::wstring w(size_t(n), L'\0');
  if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p, -1, &w[0], n)) return std::wstring();
  return w;
}
#endif
inline bool sameFile(const char* a, const char* b) {
  if (std::strcmp(a,b)==0) return true;
#ifdef _WIN32
  const DWORD share=FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE;
  BY_HANDLE_FILE_INFORMATION x={}, y={};
  bool ax=identity(CreateFileA(a,0,share,0,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,0),x);
  bool by=identity(CreateFileA(b,0,share,0,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,0),y);
  if (ax && by && equalIdentity(x,y)) return true;
  std::wstring aw=utf8Path(a), bw=utf8Path(b);
  return !aw.empty() && !bw.empty() && identity(CreateFileW(aw.c_str(),0,share,0,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,0),x) && identity(CreateFileW(bw.c_str(),0,share,0,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,0),y) && equalIdentity(x,y);
#else
  struct stat x, y;
  return ::stat(a,&x)==0 && ::stat(b,&y)==0 && x.st_dev==y.st_dev && x.st_ino==y.st_ino;
#endif
}
}
#endif
