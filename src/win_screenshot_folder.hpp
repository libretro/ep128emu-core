#ifndef EP128EMU_WIN_SCREENSHOT_FOLDER_HPP
#define EP128EMU_WIN_SCREENSHOT_FOLDER_HPP

#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <memory>
#include <string>

namespace Ep128EmuWinScreenshot {

inline std::wstring picturesFolder()
{
  struct COMScope {
    HRESULT result;
    COMScope() : result(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED)) {}
    ~COMScope() { if (SUCCEEDED(result)) CoUninitialize(); }
  } com;
  // A thread already initialized in the other apartment is usable too.
  if (FAILED(com.result) && com.result != RPC_E_CHANGED_MODE)
    return std::wstring();

  PWSTR path = NULL;
  // Query the current user's location, not the unredirected default path.
  const HRESULT status = SHGetKnownFolderPath(FOLDERID_Pictures, 0, NULL, &path);
  std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> released(path, &CoTaskMemFree);
  return SUCCEEDED(status) && path ? std::wstring(path) : std::wstring();
}

} // namespace Ep128EmuWinScreenshot

#endif
