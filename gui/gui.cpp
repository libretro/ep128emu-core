
// ep128emu -- portable Enterprise 128 emulator
// Copyright (C) 2003-2017 Istvan Varga <istvanv@users.sourceforge.net>
// https://github.com/istvan-v/ep128emu/
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

#include "gui.hpp"
#include "basic_listing_filename.hpp"
#include "poke_input.hpp"
#include "cbm1541_debugger.hpp"
#include "video_capture_tempfile.hpp"
#include "build_identity.hpp"
#include "diagnostic_logging.hpp"
#include "titlebar_fields.hpp"
#include "sdd_shutdown_guard.hpp"
#include "disk_media.hpp"
#include "archive_drop.hpp"
#include "archive_standard128_roms.hpp"
#ifdef __linux__
# include "enterprise_autorun_cadence.hpp"
# include "rom_archive_catalog.hpp"
#endif
#ifdef WIN32
# include "win_native_drop.hpp"
# include "win_archive_extract.hpp"
# include "legacy_alt_shortcut_state.hpp"
# include "file_dialog_filter.hpp"
# include "enterprise_autorun_cadence.hpp"
# include <mmsystem.h>
# include <FL/platform.H>  // FLTK 1.4 native Win32 MSG, via supported header
#endif
#ifdef WIN32
# include <shellapi.h>
# include "win_taskbar_identity.hpp"
# include "win_screenshot_folder.hpp"
# include "win_install_paths.hpp"
# include "rom_archive_catalog.hpp"
#endif
#include <FL/fl_ask.H>
#include <FL/filename.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Box.H>
#ifdef ENABLE_A02_2DFX
# include <FL/Fl_Pixmap.H>
# include <FL/Fl_Double_Window.H>
# include "twodfx_logo_xpm.hpp"
# include "twodfx_status_layout.hpp"
#endif
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Multiline_Input.H>
#include <FL/Fl_Window.H>
#if defined(WIN32) && defined(EP128EMU_WINPACING)
# include <FL/Fl_Gl_Window.H>
# include <cstdlib>
#endif
#include "guicolor.hpp"
#include "rewind_status_text.hpp"
#include "rewind_history_budget.hpp"
#include "ep128vm.hpp"
#include "cbm_quickload.hpp"
#include "cbm_bundled_driver.hpp"
#include "cbm_d64_create.hpp"
#include "cbm_printer_window.hpp"
#include "cbm_printer_audio.hpp"
#include <chrono>
#include "demo_series.hpp"
#include "zx128vm.hpp"
#include "betadisk.hpp"
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
#  include "speccydos_media.hpp"
#  include "betadisk_media.hpp"
#  include "betadisk_bundled_rom.hpp"
#  include "betadisk_trdos_keyboard.hpp"
#endif
#include "cpc464vm.hpp"
#include "tvc64vm.hpp"
#ifdef __APPLE__
#  include "macos_activity.hpp"
#  include "macos_rom_relocation.hpp"
#  include <mach-o/dyld.h>
#  include <spawn.h>
#  include <sys/wait.h>
#  include <unistd.h>
extern char **environ;
#endif
#include "pngwrite.hpp"
#include <FL/Fl_Gl_Window.H>
#include <FL/fl_draw.H>
#include <FL/fl_utf8.h>    // fl_fopen: UTF-8 names on Windows, macOS, Linux

#include <stdexcept>  // Required for std::runtime_error on GCC/Linux
#include <typeinfo>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cerrno>
#include <cstdlib>
#ifndef WIN32
# include <sys/stat.h>
#endif
#ifdef __linux__
# include <unistd.h>
#endif



// Process-local GUI effect, explicitly closed before the VM/audio owner exits.
static CbmPrinterSound::AudioPlayer cbmPrinterAudio;
static CbmPrinterSound::PrinterSoundRoute printerSoundRoute;
static bool prepareCbmPrinterAudio()
{
  std::vector<unsigned char> reference;
  // Load the installed bundle's optional bounded PCM resources on all builds.
  try {
    std::string dir=Ep128EmuCbmBundle::bundledDriverPath();
    dir.resize(dir.size()-std::string("CBM.EXT").size());
    const char* names[]={"CBM-printer-reference-v2.pcm","CBM-printer-reference.pcm"};
    for(const char* name : names) {
      std::FILE* f=fl_fopen((dir+name).c_str(),"rb");
      if(!f)continue;
      unsigned char data[CbmPrinterSound::ReferenceV2Bytes+1];
      const size_t n=std::fread(data,1,sizeof(data),f);
      const bool valid=!std::ferror(f)&&(n==CbmPrinterSound::ReferenceV2Bytes||n==CbmPrinterSound::ReferenceBytes);
      std::fclose(f);
      if(valid){reference.assign(data,data+n);break;}
    }
  }catch(...){reference.clear();}
  return cbmPrinterAudio.prepare(reference.empty()?nullptr:reference.data(),reference.size());
}
static bool updateCbmPrinterAudio(bool allowed,const CbmPrinterSound::MotionBatch* batch=nullptr,size_t* shown=nullptr)
{
  using namespace std::chrono;
  const double now=duration<double>(steady_clock::now().time_since_epoch()).count();
  if(allowed&&batch&&batch->hasBell())fl_beep(FL_BEEP_DEFAULT);
  return cbmPrinterAudio.update(allowed,batch,now,shown);
}

void ep128emuShutdownBetaPre(Ep128EmuGUI& gui)
{
  Fl::remove_timeout(&Ep128EmuGUI::cbmPrinterServiceTimeout,(void*)&gui);
  cbmPrinterAudio.close();
  printerSoundRoute=CbmPrinterSound::PrinterSoundRoute();
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  Fl::remove_timeout(&Ep128EmuGUI::betaDOSInputCallback, (void*) &gui);
  gui.cancelBetaDOSAutoEnter();
  gui.betaDOSInputStep = -1;
#else
  (void) gui;
#endif
}

void ep128emuShutdownBetaPost(Ep128EmuGUI& gui)
{
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  gui.speccyDOSMountedSDDPath.clear();
  for (unsigned n=0;n<4;++n) {
    gui.c09SpeccyImagePath[n].clear();
    gui.c09BetaImagePath[n].clear();
  }
  gui.betaDOSInputStep = -1;
  Fl::remove_timeout(&Ep128EmuGUI::betaDOSInputCallback, (void*) &gui);
  Ep128EmuBetaMedia::removeTemporary(gui.betaDiskTemporaryDiskFile);
  gui.betaDiskTemporaryDiskFile.clear();
#else
  (void) gui;
#endif
}

#ifdef __APPLE__
#  define EP128EMU_ALT_KEY_TEXT  "⌥"
#else
#  define EP128EMU_ALT_KEY_TEXT  "Alt+"
#endif

#ifdef WIN32
#  include "win32_alt_firstpress.hpp"
// Diagnostics are opt-in and must never record ordinary typed input or filenames.


static void ep128emuWindowsGuiTrace(const char *stage, int eventCode,
                                    int keyCode, int modifiers)
{
  const char *enabled = std::getenv("EP128EMU_INPUT_TRACE");
  if (!enabled || std::strcmp(enabled, "1") != 0)
    return;
  wchar_t tmp[MAX_PATH + 1] = { 0 };
  DWORD n = GetTempPathW(MAX_PATH, tmp);
  if (n == 0 || n >= MAX_PATH)
    return;
  const std::wstring fileName(std::wstring(tmp) + L"ep128emu-input.log");
  std::FILE *f = _wfopen(fileName.c_str(), L"a");
  if (!f)
    return;
  std::fprintf(f,
               "ms=%lu stage=%s thread=%lu event=%d key=0x%X mod=0x%X "
               "winmsg=0x%X wparam=0x%llX lparam=0x%llX "
               "leftAlt=%d rightAlt=%d foreground=%p focus=%p\n",
               (unsigned long) GetTickCount(), stage,
               (unsigned long) GetCurrentThreadId(),
               eventCode, keyCode, modifiers,
               (unsigned int) fl_msg.message,
               (unsigned long long) uintptr_t(fl_msg.wParam),
               (unsigned long long) uintptr_t(fl_msg.lParam),
               int((GetKeyState(VK_LMENU) & 0x8000) != 0),
               int((GetKeyState(VK_RMENU) & 0x8000) != 0),
               (void *) GetForegroundWindow(), (void *) GetFocus());
  std::fclose(f);
}





static int ep128emuWindowsRecoverFirstAltKey(int eventCode, int keyCode)
{
  if (eventCode != FL_KEYDOWN && eventCode != FL_SHORTCUT)
    return keyCode;
  const HKL activeLayout = GetKeyboardLayout(0);
  const int result = ep128emuWin32RecoverFirstAltKey(
      keyCode, FL_Alt_L, unsigned(fl_msg.message),
      unsigned(fl_msg.wParam), (GetKeyState(VK_LMENU) & 0x8000) != 0,
      (GetKeyState(VK_RMENU) & 0x8000) != 0,
      (GetKeyState(VK_SHIFT) & 0x8000) != 0,
      int(VkKeyScanExW(L',', activeLayout)),
      int(VkKeyScanExW(L'.', activeLayout)));
  if (result != keyCode)
    ep128emuWindowsGuiTrace("ALT-FIRST-VK-RECOVERED", eventCode,
                            result, Fl::event_state());
  return result;
}
// Windows emits a left-Control message immediately before the extended
// right-Alt message on AltGr layouts. Their message timestamps are equal.
static bool ep128emuWindowsAltGrControlEdge(bool pressed)
{
  const UINT msg = fl_msg.message;
  if (fl_msg.wParam != VK_CONTROL || (fl_msg.lParam & 0x01000000L) ||
      (pressed ? (msg != WM_KEYDOWN && msg != WM_SYSKEYDOWN) :
                 (msg != WM_KEYUP && msg != WM_SYSKEYUP)))
    return false;
  const DWORD messageTime = DWORD(GetMessageTime());
  MSG next;
  if (!PeekMessageW(&next, NULL, 0, 0, PM_NOREMOVE) ||
      next.hwnd != fl_msg.hwnd || next.time != messageTime ||
      next.wParam != VK_MENU || !(next.lParam & 0x01000000L))
    return false;
  return pressed ? (next.message == WM_KEYDOWN ||
                    next.message == WM_SYSKEYDOWN) :
                   (next.message == WM_KEYUP || next.message == WM_SYSKEYUP);
}
#endif

struct Ep128EmuArchiveProgramDialogState {
  Fl_Window *window;
  Fl_Hold_Browser *browser;
  int selectedLine;
};

static void ep128emuArchiveProgramRunCallback(Fl_Widget *, void *userData)
{
  Ep128EmuArchiveProgramDialogState *state =
      reinterpret_cast<Ep128EmuArchiveProgramDialogState *>(userData);
  if (!state || !state->window || !state->browser)
    return;
  int n = state->browser->value();
  if (n < 1)
    return;
  state->selectedLine = n;
  state->window->hide();
}

static void ep128emuArchiveProgramCancelCallback(Fl_Widget *, void *userData)
{
  Ep128EmuArchiveProgramDialogState *state =
      reinterpret_cast<Ep128EmuArchiveProgramDialogState *>(userData);
  if (!state || !state->window)
    return;
  state->selectedLine = 0;
  state->window->hide();
}

struct Ep128EmuArchiveRunDialogState {
  Fl_Window *window;
  int choice;                 // 0 cancel, 1 current, 2 standard 128K
};

static void ep128emuArchiveRunChoiceCallback(Fl_Widget *, void *userData)
{
  Ep128EmuArchiveRunDialogState *state =
      reinterpret_cast<Ep128EmuArchiveRunDialogState *>(userData);
  if (!state || !state->window)
    return;
  state->window->hide();
}

static void ep128emuArchiveRunCurrentCallback(Fl_Widget *w, void *userData)
{
  Ep128EmuArchiveRunDialogState *state =
      reinterpret_cast<Ep128EmuArchiveRunDialogState *>(userData);
  if (!state)
    return;
  state->choice = 1;
  ep128emuArchiveRunChoiceCallback(w, userData);
}

static void ep128emuArchiveRunStandardCallback(Fl_Widget *w, void *userData)
{
  Ep128EmuArchiveRunDialogState *state =
      reinterpret_cast<Ep128EmuArchiveRunDialogState *>(userData);
  if (!state)
    return;
  state->choice = 2;
  ep128emuArchiveRunChoiceCallback(w, userData);
}

static void ep128emuArchiveRunCancelCallback(Fl_Widget *w, void *userData)
{
  Ep128EmuArchiveRunDialogState *state =
      reinterpret_cast<Ep128EmuArchiveRunDialogState *>(userData);
  if (!state)
    return;
  state->choice = 0;
  ep128emuArchiveRunChoiceCallback(w, userData);
}

static std::string ep128emuJoinPath(const std::string& directory,
                                    const char *fileName)
{
  std::string s(directory);
  if (!s.empty() && s[s.size() - 1] != '/' && s[s.size() - 1] != '\\')
    s += '/';
  s += fileName;
  return s;
}

#ifdef __APPLE__
// The existing epmakecfg owns ROM acquisition; launch it as a separate GUI
// process only after an explicit user choice. Never download inside the VM
// callback or rewrite stored configuration files without permission.
static bool ep128emuStartMacROMInstaller()
{
  uint32_t n=0;
  (void) _NSGetExecutablePath((char*)0,&n);
  if (n<2 || n>32768) return false;
  std::vector<char> binary(n+1,0);
  if (_NSGetExecutablePath(&binary[0],&n)!=0) return false;
  std::string helper(&binary[0]);
  size_t slash=helper.find_last_of('/');
  if (slash==std::string::npos) return false;
  helper.erase(slash+1);
  helper+="epmakecfg";
  if (access(helper.c_str(), X_OK)!=0) return false;
  const std::string root=Ep128Emu::getEp128EmuHomeDirectory();
  char *args[4]={const_cast<char*>(helper.c_str()),
                 const_cast<char*>("-r"),
                 const_cast<char*>(root.c_str()),(char*)0};
  pid_t pid=0;
  if (posix_spawn(&pid,helper.c_str(),(posix_spawn_file_actions_t*)0,
                 (posix_spawnattr_t*)0,args,environ)!=0) return false;
  // A successful spawn is NOT proof that firmware was downloaded. Wait for
  // the ROM-only helper to finish before applying a config at startup.
  int status=0;
  pid_t done;
  do { done=waitpid(pid,&status,0); } while (done<0 && errno==EINTR);
  return done==pid && WIFEXITED(status) && WEXITSTATUS(status)==0;
}

bool ep128emuOfferMacROMDownload()
{
  if (fl_choice("Standard-package ROM files are missing. Download the "
                "EP128Emu ROM package using epmakecfg?\n"
                "Existing ROMs and saved settings will be preserved.\n"
                "The full 72-ROM archive includes TVC and EXOS 2.4 ROMs.\n"
                "After installation, load the configuration again.",
                "Not now", "Download ROMs",(const char*)0)!=1)
    return false;
  if (ep128emuStartMacROMInstaller()) return true;
  fl_alert("Cannot start the bundled epmakecfg ROM installer.");
  return false;
}

static void ep128emuMenuMacROMDownload(Fl_Widget*, void*)
{
  const size_t missing=Ep128EmuMacROM::countMissingStandardROMs(
      Ep128Emu::getEp128EmuHomeDirectory());
  if (missing==0) {
    fl_message("All 72 standard-package ROMs are already installed.\n"
               "No download is necessary.");
    return;
  }
  (void) ep128emuOfferMacROMDownload();
}
#endif

#ifdef WIN32
// Win7-compatible ROM recovery; ask the user before elevation/network.
// The existing makecfg.exe -r reuses the original ROM unpacker and preserves
// all user configs/ROMs. Program Files needs elevated write permission.
static bool ep128emuStartWindowsROMInstaller()
{
  const std::string root = Ep128EmuWinInstall::programDirectory();
  if (root.empty()) return false;
  const std::string installer = root + "\\makecfg.exe";
  if (!Ep128EmuWinInstall::exists(installer)) return false;
  const std::wstring wideExe = Ep128EmuWinInstall::toWide(installer);
  const std::wstring wideRoot = Ep128EmuWinInstall::toWide(root);
  if (wideExe.empty() || wideRoot.empty()) return false;
  const std::wstring args = L"-r \"" + wideRoot + L"\"";
  SHELLEXECUTEINFOW info;
  ZeroMemory(&info, sizeof(info));
  info.cbSize = sizeof(info);
  info.fMask = SEE_MASK_NOCLOSEPROCESS;
  info.lpVerb = L"runas";
  info.lpFile = wideExe.c_str();
  info.lpParameters = args.c_str();
  info.lpDirectory = wideRoot.c_str();
  info.nShow = SW_SHOWNORMAL;
  if (!ShellExecuteExW(&info)) return false;
  if (info.hProcess) CloseHandle(info.hProcess);
  return true;
}

bool ep128emuOfferWindowsROMDownload()
{
  if (fl_choice("Standard-package ROM files are missing. Download the "
                "EP128Emu ROM archive using makecfg?\n"
                "Existing firmware and settings will be preserved.\n"
                "Administrator approval may be requested. Retry the "
                "configuration after installation.\n"
                "The full 72-ROM archive includes TVC and EXOS 2.4 ROMs.",
                "Not now", "Download ROMs",(const char*)0)!=1)
    return false;
  if (ep128emuStartWindowsROMInstaller()) return true;
  fl_alert("Could not start the ROM setup utility (makecfg.exe). "
           "The request may have been cancelled or permission denied.");
  return false;
}

static void ep128emuMenuWindowsROMDownload(Fl_Widget*, void*)
{
  // The manual action must not announce missing ROMs just because it was
  // selected. Check the installation root rather than the working directory.
  const std::string root=Ep128EmuWinInstall::programDirectory();
  const size_t missing=Ep128EmuStandardROMs::countMissingInstalled(
      root, '\\', [](const std::string& path) {
        return Ep128EmuWinInstall::exists(path);
      });
  if (missing==0) {
    fl_message("All 72 standard-package ROMs are already installed.\n"
               "No download is necessary.");
    return;
  }
  (void) ep128emuOfferWindowsROMDownload();
}
#endif

static bool ep128emuReadableFile(const std::string& fileName)
{
  std::FILE *f = Ep128Emu::fileOpen(fileName.c_str(), "rb");
  if (!f)
    return false;
  std::fclose(f);
  return true;
}

// Resolve a complete Standard 128K ROM set from configured roots.
// Availability and application must use the same selection.

static bool ep128emuFindArchiveStandard128KROMs(
    const std::string& guiROMDirectory,
    const Ep128Emu::EmulatorConfiguration& cfg,
    Ep128EmuArchiveStandard128::ROMSet& result)
{
  std::vector<std::string> dirs;
  dirs.push_back(guiROMDirectory);
  for (size_t i=0;i<68;i++) {
    if (cfg.memory.rom[i].file.empty()) continue;
    std::string parent, base;
    Ep128Emu::splitPath(cfg.memory.rom[i].file,parent,base);
    if (!parent.empty()) dirs.push_back(parent);
  }
  // Newer installation layout on all desktop platforms.
  dirs.push_back(ep128emuJoinPath(
      Ep128Emu::getEp128EmuHomeDirectory(),"roms"));
#ifdef __APPLE__
  // Legacy macOS distributions kept the firmware in Documents/ep128emu/roms.
  // This folder is an optional lookup only: nothing is written into it.
  if (const char *home=std::getenv("HOME")) {
    if (*home) dirs.push_back(std::string(home)+"/Documents/ep128emu/roms");
  }
#endif
  return Ep128EmuArchiveStandard128::resolve(
      dirs,ep128emuReadableFile,result);
}

struct Ep128EmuEnterpriseKey {
  int code;
  bool shift;
};

static bool ep128emuEnterpriseKeyForChar(char c, Ep128EmuEnterpriseKey& k)
{
  if (c >= 'a' && c <= 'z')
    c = char(c - 'a' + 'A');
  k.shift = false;
  switch (c) {
  case 'N': k.code = 0x00; return true;
  case 'B': k.code = 0x02; return true;
  case 'C': k.code = 0x03; return true;
  case 'V': k.code = 0x04; return true;
  case 'X': k.code = 0x05; return true;
  case 'Z': k.code = 0x06; return true;
  case 'H': k.code = 0x08; return true;
  case 'G': k.code = 0x0A; return true;
  case 'D': k.code = 0x0B; return true;
  case 'F': k.code = 0x0C; return true;
  case 'S': k.code = 0x0D; return true;
  case 'A': k.code = 0x0E; return true;
  case 'U': k.code = 0x10; return true;
  case 'Q': k.code = 0x11; return true;
  case 'Y': k.code = 0x12; return true;
  case 'R': k.code = 0x13; return true;
  case 'T': k.code = 0x14; return true;
  case 'E': k.code = 0x15; return true;
  case 'W': k.code = 0x16; return true;
  case '7': k.code = 0x18; return true;
  case '1': k.code = 0x19; return true;
  case '6': k.code = 0x1A; return true;
  case '4': k.code = 0x1B; return true;
  case '5': k.code = 0x1C; return true;
  case '3': k.code = 0x1D; return true;
  case '2': k.code = 0x1E; return true;
  case '8': k.code = 0x28; return true;
  case '9': k.code = 0x2A; return true;
  case '-': k.code = 0x2B; return true;
  case '0': k.code = 0x2C; return true;
  case 'J': k.code = 0x30; return true;
  case 'K': k.code = 0x32; return true;
  case ';': k.code = 0x33; return true;
  case 'L': k.code = 0x34; return true;
  case ':': k.code = 0x35; return true;
  case '\r':
  case '\n': k.code = 0x3E; return true;
  case 'M': k.code = 0x40; return true;
  case ',': k.code = 0x42; return true;
  case '/': k.code = 0x43; return true;
  case '.': k.code = 0x44; return true;
  case ' ': k.code = 0x46; return true;
  case 'I': k.code = 0x48; return true;
  case 'O': k.code = 0x4A; return true;
  case '@': k.code = 0x4B; return true;
  case 'P': k.code = 0x4C; return true;
  case '[': k.code = 0x4D; return true;
  case '"': k.code = 0x1E; k.shift = true; return true;
  default:
    break;
  }
  return false;
}

static int ep128emuFindMenuIndexByCallback(Fl_Menu_Bar *menuBar,
                                            Fl_Callback *callback)
{
  if (!menuBar || !callback || !menuBar->menu())
    return -1;
  const Fl_Menu_Item *items = menuBar->menu();
  const int n = menuBar->size();
  for (int i = 0; i < n; i++) {
    if (items[i].callback() == callback)
      return i;
  }
  return -1;
}

static std::string ep128emuMenuShortcutLabel(int key, int modifiers)
{
  const char *s = fl_shortcut_label(
      unsigned(ep128emuMakeFLTKShortcut(key, modifiers)));
  return (s ? std::string(s) : std::string(""));
}

static std::string ep128emuTimelineMenuLabel(const char *baseLabel,
                                              int key, int modifiers)
{
  std::string label(baseLabel);
  std::string shortcut;
#ifdef __APPLE__
  if (modifiers == 0 && key == FL_Home)
    shortcut = "Fn + ← / Home";
  else if (modifiers == 0 && key == FL_End)
    shortcut = "Fn + → / End";
  else
#endif
    shortcut = ep128emuMenuShortcutLabel(key, modifiers);

  if (!shortcut.empty())
    label += " (" + shortcut + ")";
  return label;
}

static std::string ep128emuCoarseTimelineMenuLabel(const char *baseLabel,
                                                    int key, int modifiers)
{
  std::string label(baseLabel);
  if (modifiers != 0)
    return label;
  std::string shortcut;
#ifdef __APPLE__
  if (key == FL_Left)
    shortcut = "⇧ ←";
  else if (key == FL_Right)
    shortcut = "⇧ →";
  else
#endif
    shortcut = ep128emuMenuShortcutLabel(key, FL_SHIFT);
  if (!shortcut.empty())
    label += " (" + shortcut + ")";
  return label;
}

static std::string ep128emuLowerExtension(const std::string& fileName)
{
  size_t slashPos = fileName.find_last_of("/\\");
  size_t dotPos = fileName.find_last_of('.');
  if (dotPos == std::string::npos ||
      (slashPos != std::string::npos && dotPos < slashPos))
    return std::string("");
  std::string ext = fileName.substr(dotPos);
  Ep128Emu::stringToLowerCase(ext);
  return ext;
}

static bool ep128emuFileHasRuntimeMemoryState(const Ep128Emu::File& f)
{
  return (f.hasChunkType(Ep128Emu::File::EP128EMU_CHUNKTYPE_MEMORY_STATE) ||
          f.hasChunkType(Ep128Emu::File::EP128EMU_CHUNKTYPE_ZXMEM_STATE) ||
          f.hasChunkType(Ep128Emu::File::EP128EMU_CHUNKTYPE_ZX_SNA_FILE) ||
          f.hasChunkType(Ep128Emu::File::EP128EMU_CHUNKTYPE_ZX_Z80_FILE) ||
          f.hasChunkType(Ep128Emu::File::EP128EMU_CHUNKTYPE_CPCMEM_STATE) ||
          f.hasChunkType(Ep128Emu::File::EP128EMU_CHUNKTYPE_CPC_SNA_FILE) ||
          f.hasChunkType(Ep128Emu::File::EP128EMU_CHUNKTYPE_TVCMEM_STATE));
}

static int ep128emuMachineType(Ep128Emu::VirtualMachine& vm)
{
  if (typeid(vm) == typeid(Ep128::Ep128VM))
    return 0;
  if (typeid(vm) == typeid(ZX128::ZX128VM))
    return 1;
  if (typeid(vm) == typeid(CPC464::CPC464VM))
    return 2;
  if (typeid(vm) == typeid(TVC64::TVC64VM))
    return 3;
  return -1;
}

static const char *ep128emuMachineShortName(Ep128Emu::VirtualMachine& vm)
{
  static const char *names[4] = { "EP", "ZX", "CPC", "TVC" };
  int n = ep128emuMachineType(vm);
  return (n >= 0 && n < 4 ? names[n] : "VM");
}

// Actual VM-owned expansion, not a potentially stale GUI toggle.
static const char *ep128emuSpectrumExpansionName(
    const Ep128Emu::VirtualMachine& vm)
{
  if (typeid(vm) != typeid(ZX128::ZX128VM)) return "";
  const ZX128::ZX128VM& zx=static_cast<const ZX128::ZX128VM&>(vm);
  if (zx.getBetaDiskForTesting()) return "Beta Disk / TR-DOS";
  if (zx.getSpeccyDOSForTesting()) return "SpeccyDOS";
  return "";
}

static std::string ep128emuHomeFilePath(const char *fileName)
{
  std::string s(Ep128Emu::getEp128EmuHomeDirectory());
#ifdef WIN32
  s += '\\';
#else
  s += '/';
#endif
  s += fileName;
  return s;
}

static void ep128emuFormatElapsed(char *buf, size_t bufSize, double t)
{
  if (!buf || bufSize < 1)
    return;
  if (t < 0.0)
    t = 0.0;
  unsigned long seconds = (unsigned long) t;
  unsigned long h = seconds / 3600UL;
  unsigned long m = (seconds / 60UL) % 60UL;
  unsigned long s = seconds % 60UL;
  if (h > 0UL)
    std::snprintf(buf, bufSize, "%02lu:%02lu:%02lu", h, m, s);
  else
    std::snprintf(buf, bufSize, "%02lu:%02lu", m, s);
}

static int ep128emuRecentMenuIndex(Fl_Widget *o)
{
  Fl_Menu_ *m = dynamic_cast<Fl_Menu_ *>(o);
  if (!m || !m->mvalue() || !m->mvalue()->label())
    return -1;
  const char *p = m->mvalue()->label();
  int n = 0;
  while (*p >= '0' && *p <= '9') {
    n = (n * 10) + int(*p - '0');
    p++;
  }
  return (n >= 1 && n <= 10 ? n - 1 : -1);
}

static bool ep128emuFileExists(const std::string& fileName)
{
  std::FILE *f = Ep128Emu::fileOpen(fileName.c_str(), "rb");
  if (!f)
    return false;
  std::fclose(f);
  return true;
}

static bool ep128emuIsCPCDiskImage(const std::string& fileName)
{
  unsigned char buf[34];
  std::FILE *f = std::fopen(fileName.c_str(), "rb");
  if (!f)
    return false;
  size_t n = std::fread(buf, 1, sizeof(buf), f);
  std::fclose(f);
  if (n < 34)
    return false;
  static const char h1[] = "MV - CPCEMU Disk-File";
  static const char h2[] = "EXTENDED CPC DSK File";
  return (std::memcmp(buf, h1, sizeof(h1) - 1) == 0 ||
          std::memcmp(buf, h2, sizeof(h2) - 1) == 0);
}

#ifdef LINUX_FLTK_VERSION
#  undef LINUX_FLTK_VERSION
#endif
#ifdef WIN32
#  define WIN32_LEAN_AND_MEAN   1
#  include <windows.h>
#else
#  include <unistd.h>
#  include <pthread.h>
#  include <spawn.h>
#  include <sys/wait.h>
#  include <cerrno>
#  ifdef __APPLE__
#    include <mach-o/dyld.h>
#  endif
#endif
#if defined(__linux) || defined(__linux__)
#  include <X11/Xlib.h>
#  if defined(FL_MAJOR_VERSION) && defined(FL_MINOR_VERSION) && \
      defined(FL_PATCH_VERSION)
#    define LINUX_FLTK_VERSION  ((FL_MAJOR_VERSION * 10000)     \
                                 + (FL_MINOR_VERSION * 100) + FL_PATCH_VERSION)
#    if (LINUX_FLTK_VERSION >= 10302)
#      include <X11/XKBlib.h>
#    endif
#  endif
#endif

#include <FL/x.H>

#ifndef WIN32
extern char **environ;
#endif

#ifdef WIN32
// Activate the target only after a user-initiated OLE drop has completed.
// Never activate during DragEnter/DragOver or the normal update loop.




static void ep128emuActivateWindowsDroppedFileWindow(
    Fl_Window *topLevelWindow, Fl_Window *displayWindow)
{
  // Never raise the emulator above a genuine modal file/setting dialog.
  if (!topLevelWindow || !topLevelWindow->shown() || Fl::modal())
    return;
  HWND h = reinterpret_cast<HWND>(fl_xid(topLevelWindow));
  if (!h || !IsWindow(h))
    return;
  if (IsIconic(h))
    ShowWindow(h, SW_RESTORE);
  (void) SetWindowPos(h, HWND_TOP, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
  (void) SetForegroundWindow(h);
  // FLTK's keyboard focus and Win32 foreground ownership are different.
  // The GL child needs focus to receive guest and application shortcuts.
  if (displayWindow && displayWindow->shown())
    displayWindow->take_focus();
}

static std::wstring ep128emuFFWide(const std::string& s)
{
  if(s.empty()) return std::wstring();
  int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.c_str(),-1,0,0);
  if(n<=0) return std::wstring();
  std::vector<wchar_t> out(static_cast<size_t>(n),L'\0');
  if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.c_str(),-1,&out[0],n))
    return std::wstring();
  return std::wstring(&out[0]);
}
static std::string ep128emuFFUTF8(const std::wstring& s)
{
  if(s.empty()) return std::string();
  int n=WideCharToMultiByte(CP_UTF8,0,s.c_str(),-1,0,0,0,0);
  if(n<=0) return std::string();
  std::vector<char> out(static_cast<size_t>(n),'\0');
  if(!WideCharToMultiByte(CP_UTF8,0,s.c_str(),-1,&out[0],n,0,0))
    return std::string();
  return std::string(&out[0]);
}
static std::wstring ep128emuFFQuote(const std::wstring& s)
{
  std::wstring out(L"\"");
  unsigned backslashes=0;
  for(size_t i=0;i<s.size();++i) {
    wchar_t c=s[i];
    if(c==L'\\') {++backslashes;continue;}
    if(c==L'\"') {
      out.append(size_t(backslashes*2U+1U),L'\\');
      out+=L'\"';backslashes=0;continue;
    }
    out.append(size_t(backslashes),L'\\');backslashes=0;out+=c;
  }
  out.append(size_t(backslashes*2U),L'\\');out+=L'\"';
  return out;
}
#endif

#ifdef WIN32
// Resolve the bundled relay WAV beside the executable, not process CWD.
// SND_NOSTOP prevents overlapped clicks.


static bool ep128emuPlayWindowsRelayClick()
{
  wchar_t exePath[32768];
  DWORD len = GetModuleFileNameW(NULL, exePath, 32768);
  if (!len || len >= 32768) return false;
  std::wstring path(exePath, len);
  size_t slash = path.find_last_of(L"/\\");
  if (slash == std::wstring::npos) return false;
  path.resize(slash + 1U);
  const std::wstring exeDir(path);
  path += L"EP_rele.wav";
  DWORD attrs = GetFileAttributesW(path.c_str());
  if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
    // Legacy Win7 portable layout places relay audio in resource/.
    // Keep Win64 installations (file beside EXE) and avoid a CWD lookup.
    path = exeDir + L"resource\\EP_rele.wav";
    attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY))
      return false;
  }
  return (PlaySoundW(path.c_str(), NULL,
          SND_FILENAME | SND_ASYNC | SND_NODEFAULT | SND_NOSTOP) != FALSE);
}
#endif

#ifdef WIN32
// Fully asynchronous host-only confirmation, independent of emulator audio.
// Windows packages use the EXE directory, older Win7 layouts resource/.
static bool ep128emuPlayWindowsScreenshotChime()
{
  wchar_t exePath[32768];
  const DWORD n = GetModuleFileNameW(NULL, exePath, 32768);
  if (!n || n >= 32768) return false;
  std::wstring path(exePath, n);
  const size_t slash = path.find_last_of(L"/\\");
  if (slash == std::wstring::npos) return false;
  path.resize(slash + 1U);
  const std::wstring exeDir(path);
  path += L"shot.wav";
  DWORD attrs = GetFileAttributesW(path.c_str());
  if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
    path = exeDir + L"resource\\shot.wav";
    attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY))
      return false;
  }
  return PlaySoundW(path.c_str(), NULL,
      SND_FILENAME | SND_ASYNC | SND_NODEFAULT | SND_NOSTOP) != FALSE;
}
#endif

static std::string findFFmpegExecutable()
{
#ifdef WIN32
  wchar_t modulePath[32768];
  DWORD n=GetModuleFileNameW(NULL,modulePath,32768);
  if(n==0||n>=32768) return std::string();
  std::wstring dir(modulePath,n);
  size_t slash=dir.find_last_of(L"/\\");
  if(slash==std::wstring::npos) return std::string();
  dir.resize(slash+1);
  dir+=L"ep128emu-ffmpeg.exe";
  DWORD attrs=GetFileAttributesW(dir.c_str());
  if(attrs==INVALID_FILE_ATTRIBUTES || (attrs&FILE_ATTRIBUTE_DIRECTORY))
    return std::string();
  return ep128emuFFUTF8(dir);
#elif defined(__APPLE__)
  uint32_t pathSize = 0;
  (void) _NSGetExecutablePath((char *) 0, &pathSize);
  if (pathSize > 1) {
    std::vector<char> executablePath(size_t(pathSize) + 1, '\0');
    if (_NSGetExecutablePath(&(executablePath.front()), &pathSize) == 0) {
      std::string p(&(executablePath.front()));
      size_t n = p.rfind("/Contents/MacOS/");
      if (n != std::string::npos) {
        std::string bundled =
            p.substr(0, n) + "/Contents/MacOS/ep128emu-ffmpeg";
        if (access(bundled.c_str(), X_OK) == 0)
          return bundled;
      }
    }
  }
  return std::string("");
#elif defined(__linux__)
  // Linux release uses the pinned source-built helper beside this actual
  // executable, never an unrelated system ffmpeg (which may lack x264).
  char executablePath[4096];
  ssize_t n = readlink("/proc/self/exe", executablePath,
                       sizeof(executablePath) - 1U);
  if (n <= 0 || size_t(n) >= sizeof(executablePath) - 1U)
    return std::string();
  executablePath[n] = '\0';
  std::string path(executablePath);
  size_t slash = path.find_last_of('/');
  if (slash == std::string::npos)
    return std::string();
  path.resize(slash + 1U);
  path += "ep128emu-ffmpeg";
  return (access(path.c_str(), X_OK) == 0 ? path : std::string());
#else
  return std::string();
#endif
}

static bool convertVideoCaptureToMP4(const std::string& inputFile,
                                     const std::string& outputFile,
                                     bool pixelGraphics,
                                     std::string& errorMessage)
{
  std::string ffmpegPath = findFFmpegExecutable();
  if (ffmpegPath.empty()) {
    errorMessage = "FFmpeg was not found. The temporary AVI file was preserved.";
    return false;
  }

  std::vector<std::string> args;
  args.push_back(ffmpegPath);
  args.push_back("-nostdin");
  args.push_back("-hide_banner");
  args.push_back("-loglevel");
  args.push_back("error");
#ifdef WIN32
  // MinGW minimal FFmpeg on Windows misdecodes the emulator's real
  // MSRLE palette when host CPU acceleration is enabled. The same
  // AVI is pixel-correct with -cpuflags 0 on both x86 and x64.
  args.push_back("-cpuflags");
  args.push_back("0");
#endif
  args.push_back("-y");
  args.push_back("-i");
  args.push_back(inputFile);
  args.push_back("-map");
  args.push_back("0:v:0");
  args.push_back("-map");
  args.push_back("0:a:0");
  args.push_back("-c:v");
  args.push_back("libx264");
  args.push_back("-preset");
  args.push_back("medium");
  args.push_back("-crf");
  args.push_back("18");
  args.push_back("-pix_fmt");
  args.push_back(pixelGraphics ? "yuv444p" : "yuv420p");
  args.push_back("-profile:v");
  args.push_back(pixelGraphics ? "high444" : "high");
  args.push_back("-c:a");
  args.push_back("aac");
  args.push_back("-b:a");
  args.push_back("128k");
  args.push_back("-fps_mode");
  args.push_back("passthrough");
  args.push_back("-movflags");
  args.push_back("+faststart");
  args.push_back(outputFile);

  std::vector<char *> argv;
  argv.reserve(args.size() + 1);
  for (size_t i = 0; i < args.size(); i++)
    argv.push_back(const_cast<char *>(args[i].c_str()));
  argv.push_back((char *) 0);

#ifdef WIN32
  std::wstring executable=ep128emuFFWide(ffmpegPath);
  std::wstring commandLine;
  for(size_t i=0;i<args.size();++i) {
    std::wstring arg=ep128emuFFWide(args[i]);
    if(arg.empty()) {
      errorMessage="Invalid UTF-8 video filename/argument. AVI preserved.";
      return false;
    }
    if(i) commandLine+=L' ';
    commandLine+=ep128emuFFQuote(arg);
  }
  std::vector<wchar_t> cmd(commandLine.begin(),commandLine.end());
  cmd.push_back(L'\0');
  STARTUPINFOW startup={};
  startup.cb=sizeof(startup);
  PROCESS_INFORMATION child={};
  if(!CreateProcessW(executable.c_str(),&cmd[0],NULL,NULL,FALSE,
                     CREATE_NO_WINDOW,NULL,NULL,&startup,&child)) {
    errorMessage="Could not start bundled FFmpeg. AVI preserved.";
    return false;
  }
  DWORD waited=WaitForSingleObject(child.hProcess,INFINITE);
  DWORD code=1;
  bool success=(waited==WAIT_OBJECT_0 &&
                GetExitCodeProcess(child.hProcess,&code) && code==0);
  CloseHandle(child.hThread);
  CloseHandle(child.hProcess);
  if(!success) {
    errorMessage="FFmpeg conversion failed. Temporary AVI preserved.";
    return false;
  }
  return true;
#else
  pid_t childPID = 0;
  int err = posix_spawn(&childPID, ffmpegPath.c_str(),
                        (posix_spawn_file_actions_t *) 0,
                        (posix_spawnattr_t *) 0,
                        &(argv.front()), environ);
  if (err != 0) {
    errorMessage = "Could not start FFmpeg. The temporary AVI file was preserved.";
    return false;
  }

  int status = 0;
  while (waitpid(childPID, &status, 0) < 0) {
    if (errno != EINTR) {
      errorMessage = "Could not wait for FFmpeg. The temporary AVI file was preserved.";
      return false;
    }
  }
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    errorMessage = "FFmpeg conversion failed. The temporary AVI file was preserved.";
    return false;
  }
  return true;
#endif
}

void Ep128EmuGUI::init_()
{
  flDisplay = (Ep128Emu::FLTKDisplay_ *) 0;
  emulatorWindow = dynamic_cast<Fl_Window *>(&display);
  flDisplay = dynamic_cast<Ep128Emu::FLTKDisplay_ *>(&display);
#ifdef WIN32
  mainThreadID = uintptr_t(GetCurrentThreadId());
#else
  mainThreadID = uintptr_t(pthread_self());
#endif
  displayMode = 0;
  pixelPerfectEnabled = false;
  snapshotRuntimeMemoryActive = false;
  pixelPerfectPreviousWidth = 768;
  pixelPerfectPreviousHeight = 576;
  pixelPerfectMenuScreenNum = -1;
  pixelPerfectMenuScreenScale = 0.0f;
  pixelPerfectMenuDisplayMode = -1;
  mouseXOffset = 0;
  mouseYOffset = 0;
  exitFlag = false;
  errorFlag = false;
  restartMachineType = -1;
  restartLoadType = 0;
  restartLoadFileName.clear();
  oldWindowWidth = -1;
  oldWindowHeight = -1;
  oldDisplayMode = 0;
  mainWindowPositionX = -32768;
  mainWindowPositionY = -32768;
  oldDemoStatus = -1;
  oldSpeedPercentage = 100;
  oldPauseFlag = true;
  runtimeHUDEnabled = true;
  tapeREMDisplayEnabled = true;
  basicHostCommandsEnabled = false;
  issue7ClockEnabled = false;
  issue7ClockProfileEnabled = false;
  turboExdosEnabled = turboExdosProfileEnabled = false;
  basicHostSpeedActive = false;
  // RELEASE-223: 2DFX expansion is opt-in. On a fresh profile or a legacy
  // profile without gui.a02Enabled the card must be absent. A persisted
  // setting (true OR false) still overrides this initialization on load.
  a02Enabled = false;
  a02ProfileEnabled = false;
  a02Profile122 = a02Model122 = false;
  a02StartupDemoOverride = false;
  a02ShowSprites = true;
  a02ShowNative = a02ShowBack = a02ShowFront = true;
  cbmMftEnabled = false;
  cbmMftProfileEnabled = false;
  cbmMftEOI = false;
  cbmMftPrinterEnabled = false;
  cbmPrinterSoundEnabled = false;
  escpPrinterFast = false;
  cbmMftPrinterDirectory = ".";
  cbmMftDiskProtect = true;
  cbmMftDrive8Enabled = true;
  for (unsigned i=0;i<3;++i) {
    cbmMftExtraEnabled[i]=false;
    cbmMftExtraProtect[i]=true;
  }
  cbmMftDiskDirectory = ".";
  cbmPrinterPreview = 0;
  cbm1541Debugger = 0;
  escpPrinterPreview = 0;
  escpPrinterRejected = escpPrinterLastCommitted = 0;
  a02LogoStatus = (Fl_Box *) 0;
  a02PowerLED = (Fl_Box *) 0;
  a02EngineActive = false;
  a02DebugWindow = (Fl_Window *) 0;
  a02DebugStatusText = (Fl_Box *) 0;
  for (int i = 0; i < 8; i++) a02DebugLEDs[i] = (Fl_Box *) 0;
  a02DebugLastStatus = -1;
  a02DebugLastEnabled = false;
  a02DebugLastEngine = false;
  diagnosticLoggingEnabled = false; // default OFF for legacy and new profiles
  showInformationalDialogs = false;
  betaDOSAutoEnterOnReset = false;
  betaDOSAutoEnterPolls = 0;
  tapeRelayClickEnabled = true;
  floppyStepTimingModel=0;
  floppyStepSoundEnabled=false;
  printerCaptureEnabled = false;
  printerCaptureOptInVersion = 0;
  printerOutputFormat = 0;
  printerOutputDirectory = ".";
  printerOutputFile = (std::FILE *) 0;
  printerAutoName = false;
  printerAutoPolls = 0;
  printerOverflowReported = 0U;
  tapeMotorSpinUpDelayMs = 1000;
#ifdef WIN32
  largeMenuEnabled = false;
#else
  largeMenuEnabled = true;
#endif
  rewindHistoryLimitMiB = Ep128Emu::RewindHistoryBudget::defaultMiB(
      Ep128Emu::RewindHistoryBudget::wideHost());
  rewindCaptureUserEnabled = true;
  measuredFPS = -1.0;
  statsFrameSequence = display.getFrameSequenceNumber();
  oldAudioRecordingFlag = false;
  oldVideoRecordingFlag = false;
  statsTimer.reset();
  audioRecordTimer.reset();
  videoRecordTimer.reset();
  oldTapeSampleRate = -1L;
  oldTapeSampleSize = -1;
  oldFloppyDriveLEDState = 0U;
  oldCbmDriveLEDState = 0xFFU;
  cbmQuickLoadPending = 0U;
  cbmColdResetEpochSeen = 0U;
  oldTapeRemoteState = 0xFFU;
  oldTapeMotorClickCount = 0U;
  oldForceTapeMotorOn = false;
  oldTapeReadOnlyFlag = false;
  oldTapePosition = -2L;
  functionKeyState = 0U;
  for (int i = 0; i < 4; ++i)
    functionKeyOwner[i] = 0;
  tapeButtonState = 0;
  oldTapeButtonState = -1;
  demoRecordFileName = "";
  demoRecordFile = (Ep128Emu::File *) 0;
  quickSnapshotFileName = "";
  updateDisplayEntered = false;
  debugWindowShowFlag = false;
  debugWindowOpenFlag = false;
  browseFileWindowShowFlag = false;
  guestFileIOPickerActive.store(false, std::memory_order_relaxed);
  browseFileStatus = 1;
  browseFileWindow = (Fl_Native_File_Chooser *) 0;
  windowToShow = (Fl_Window *) 0;
  diskConfigWindow = (Ep128EmuGUI_DiskConfigWindow *) 0;
  displaySettingsWindow = (Ep128EmuGUI_DisplayConfigWindow *) 0;
  keyboardConfigWindow = (Ep128EmuGUI_KbdConfigWindow *) 0;
  soundSettingsWindow = (Ep128EmuGUI_SoundConfigWindow *) 0;
  machineConfigWindow = (Ep128EmuGUI_MachineConfigWindow *) 0;
  debugWindow = (Ep128EmuGUI_DebugWindow *) 0;
  aboutWindow = (Ep128EmuGUI_AboutWindow *) 0;
  savedSpeedPercentage = 0U;
  mouseXScale = 1.0f;
  mouseYScale = 1.0f;
  mouseXMin = 0;
  mouseYMin = 0;
  prvMouseXPos = -32768;
  prvMouseYPos = -32768;
  prvMouseButtonState = 0xFF;
  std::string defaultDir_(".");
  snapshotDirectory = defaultDir_;
  demoDirectory = defaultDir_;
  soundFileDirectory = defaultDir_;
  videoFileDirectory.clear();
  videoCaptureOutputFileName = "";
  videoCaptureTempFileName = "";
  activeVideoCaptureFormat = -1;
  audioRecordFormat = 0;
  appShortcutPressedMask = 0U;
  for (int i = 0; i < EP_SC_COUNT; i++) {
    appShortcutStrings[i] = ep128emuAppShortcutDefault(i);
    appShortcutKeys[i] = 0;
    appShortcutModifiers[i] = 0;
    std::string canonical, error;
    (void) ep128emuParseAppShortcutForAction(i, appShortcutStrings[i],
                                    appShortcutKeys[i],
                                    appShortcutModifiers[i],
                                    canonical, error);
  }
  configDirectory = defaultDir_;
  loadFileDirectory = defaultDir_;
  tapeImageDirectory = defaultDir_;
  diskImageDirectory = defaultDir_;
  romImageDirectory = defaultDir_;
  speccyDOSMountedSDDPath.clear();
  c09GracefulMediaStop=false;
  betaDiskTemporaryDiskFile.clear();
  speccyDOSWriteProtect=false;
  betaDiskWriteProtect=false;
  for (unsigned n=0;n<4;++n) {
    c09SpeccyImagePath[n].clear();
    c09BetaImagePath[n].clear();
    c09SpeccyWriteProtect[n]=false;
    c09BetaWriteProtect[n]=false;
  }
  betaDOSInputStep = -1;
  betaDOSInputPressed = false;
  debuggerDirectory = defaultDir_;
  screenshotDirectory = defaultDir_;
  autoScreenshotDirectory.clear();
  screenshotSoundEnabled = true;
  screenshotFileName = "";
  screenshotSequence = 0U;
  for (int i = 0; i < 10; i++) {
    recentDiskImages[i].clear();
    recentTapeImages[i].clear();
    recentSnapshots[i].clear();
    recentConfigurations[i].clear();
  }
  dropPasteExpected = false;
  pendingDroppedFiles.clear();
  archiveTemporaryDirectory.clear();
  archiveAutoRunText.clear();
  archiveAutoRunPosition = 0;
  archiveAutoRunPhase = -1;
  archiveAutoRunKeyCode = -1;
  archiveAutoRunShift = false;
  archiveAutoRunPreviousSpeedPercentage = 100U;
  archiveAutoRunSpeedOverrideActive = false;
  archiveAutoRunKeyFrameStart = 0;
  guiConfig.createKey("gui.snapshotDirectory", snapshotDirectory);
  guiConfig.createKey("gui.demoDirectory", demoDirectory);
  guiConfig.createKey("gui.soundFileDirectory", soundFileDirectory);
  guiConfig.createKey("gui.videoFileDirectory", videoFileDirectory);
  guiConfig.createKey("gui.configDirectory", configDirectory);
  guiConfig.createKey("gui.loadFileDirectory", loadFileDirectory);
  guiConfig.createKey("gui.tapeImageDirectory", tapeImageDirectory);
  guiConfig.createKey("gui.diskImageDirectory", diskImageDirectory);
  // The original shared directory remains available for legacy configs and
  // the independent IDE/SD pickers. Empty per-drive entries use a neutral
  // profile folder, never a different controller's recent location.
  for (unsigned int family = 0;
       family < Ep128EmuDiskFolderHistory::FamilyCount; ++family) {
    for (unsigned int drive = 0;
         drive < Ep128EmuDiskFolderHistory::DrivesPerFamily; ++drive) {
      guiConfig.createKey(Ep128EmuDiskFolderHistory::configKey(family, drive),
                          diskImageFolderHistory.entry(family, drive));
    }
  }
  c09RememberedMedia.bind(guiConfig);
  guiConfig.createKey("gui.romImageDirectory", romImageDirectory);
  guiConfig.createKey("gui.debuggerDirectory", debuggerDirectory);
  guiConfig.createKey("gui.screenshotDirectory", screenshotDirectory);
  guiConfig.createKey("gui.autoScreenshotDirectory", autoScreenshotDirectory);
  guiConfig.createKey("gui.screenshotSoundEnabled", screenshotSoundEnabled);
  guiConfig.createKey("gui.mainWindowPositionX", mainWindowPositionX);
  guiConfig.createKey("gui.mainWindowPositionY", mainWindowPositionY);
  guiConfig.createKey("gui.runtimeHUDEnabled", runtimeHUDEnabled);
  guiConfig.createKey("gui.tapeREMDisplayEnabled", tapeREMDisplayEnabled);
  guiConfig.createKey("gui.basicHostCommandsEnabled", basicHostCommandsEnabled);
  guiConfig.createKey("gui.issue7ClockEnabled", issue7ClockProfileEnabled);
  guiConfig.createKey("gui.turboExdosEnabled", turboExdosProfileEnabled);
#ifdef ENABLE_A02_2DFX
  // Keep the expansion attachment choice in per-user gui_cfg.dat. Legacy
  // configs without this key start with the new OFF default. Explicitly
  // saved true/false values are preserved; non-2DFX binaries cannot rewrite it.
  guiConfig.createKey("gui.a02Enabled", a02ProfileEnabled);
  guiConfig.createKey("gui.a02Model122", a02Profile122);
#endif
  guiConfig.createKey("gui.cbmMftEnabled", cbmMftProfileEnabled);
  guiConfig.createKey("gui.cbmMftEOI", cbmMftEOI);
  guiConfig.createKey("gui.cbmMftPrinterEnabled", cbmMftPrinterEnabled);
  guiConfig.createKey("gui.cbmPrinterSoundEnabled", cbmPrinterSoundEnabled);
  guiConfig.createKey("gui.escpPrinterFast", escpPrinterFast);
  guiConfig.createKey("gui.cbmMftPrinterDirectory", cbmMftPrinterDirectory);
  guiConfig.createKey("gui.cbmMftDiskProtect", cbmMftDiskProtect);
  guiConfig.createKey("gui.cbmMftROMPath", cbmMftROMPath);
  guiConfig.createKey("gui.cbmMftDiskPath", cbmMftDiskPath);
  guiConfig.createKey("gui.cbmMftDiskDirectory", cbmMftDiskDirectory);
  guiConfig.createKey("gui.cbmMftDrive8Enabled", cbmMftDrive8Enabled);
  for (unsigned i=0;i<3;++i) {
    const char* names[] = {"gui.cbmMftDrive9", "gui.cbmMftDrive10", "gui.cbmMftDrive11"};
    const std::string key=names[i];
    guiConfig.createKey((key+"Enabled").c_str(), cbmMftExtraEnabled[i]);
    guiConfig.createKey((key+"Protect").c_str(), cbmMftExtraProtect[i]);
    guiConfig.createKey((key+"ROM").c_str(), cbmMftExtraROM[i]);
    guiConfig.createKey((key+"Disk").c_str(), cbmMftExtraDisk[i]);
  }
  guiConfig.createKey("gui.diagnosticLoggingEnabled", diagnosticLoggingEnabled);
  guiConfig.createKey("gui.showInformationalDialogs", showInformationalDialogs);
  guiConfig.createKey("gui.betaDOSAutoEnterOnReset", betaDOSAutoEnterOnReset);
  guiConfig.createKey("gui.tapeRelayClickEnabled", tapeRelayClickEnabled);
  guiConfig.createKey("gui.floppyStepTimingModel",floppyStepTimingModel);
  guiConfig.createKey("gui.floppyStepSoundEnabled",floppyStepSoundEnabled);
  guiConfig.createKey("gui.printerCaptureEnabled", printerCaptureEnabled);
  guiConfig.createKey("gui.printerCaptureOptInVersion",
                      printerCaptureOptInVersion);
  guiConfig.createKey("gui.printerOutputFormat", printerOutputFormat);
  guiConfig.createKey("gui.printerOutputDirectory", printerOutputDirectory);
  guiConfig.createKey("gui.tapeMotorSpinUpDelayMs", tapeMotorSpinUpDelayMs);
#ifdef WIN32
  guiConfig.createKey("gui.windowsLargeMenuEnabled", largeMenuEnabled);
#else
  guiConfig.createKey("gui.largeMenuEnabled", largeMenuEnabled);
#endif
  guiConfig.createKey("gui.rewindHistoryLimitMiB", rewindHistoryLimitMiB);
  guiConfig.createKey("gui.rewindCaptureUserEnabled",
                      rewindCaptureUserEnabled);
  guiConfig.createKey("gui.pixelPerfectEnabled", pixelPerfectEnabled);
  guiConfig.createKey("gui.pixelPerfectPreviousWidth", pixelPerfectPreviousWidth);
  guiConfig.createKey("gui.pixelPerfectPreviousHeight", pixelPerfectPreviousHeight);
  guiConfig.createKey("gui.audioRecordFormat", audioRecordFormat);
  for (int i = 0; i < EP_SC_COUNT; i++)
    guiConfig.createKey(ep128emuAppShortcutConfigKey(i), appShortcutStrings[i]);
  for (int i = 0; i < 10; i++) {
    char keyName[64];
    std::sprintf(keyName, "gui.recentDiskImage%d", i);
    guiConfig.createKey(keyName, recentDiskImages[i]);
    std::sprintf(keyName, "gui.recentTapeImage%d", i);
    guiConfig.createKey(keyName, recentTapeImages[i]);
    std::sprintf(keyName, "gui.recentSnapshot%d", i);
    guiConfig.createKey(keyName, recentSnapshots[i]);
    std::sprintf(keyName, "gui.recentConfiguration%d", i);
    guiConfig.createKey(keyName, recentConfigurations[i]);
  }
  browseFileWindow = new Fl_Native_File_Chooser();
  Fl::add_check(&fltkCheckCallback, (void *) this);
}

void Ep128EmuGUI::updateDisplay_windowTitle()
{
  // Machine/speed are fixed-width; the expansion field is present only when active.
  char speed[32];
  if (oldPauseFlag)
    std::snprintf(speed, sizeof(speed), "PAUSED");
  else
    std::snprintf(speed, sizeof(speed), "%d%%", int(oldSpeedPercentage));
  const char *metric = (const char *) 0;
#if defined(WIN32) || defined(__linux__)
  // Append the runtime metric after the machine/speed and optional expansion.
  metric = runtimeHUDEnabled ? runtimeStatusText.c_str() : "";
#endif
  const std::string versionLabel =
      std::string("ep128emu ") + EP128EMU_CUSTOM_VERSION;
  const std::string title = Ep128EmuTitle::format(
      versionLabel.c_str(), ep128emuMachineShortName(vm), speed,
      metric, ep128emuSpectrumExpansionName(vm));
  std::snprintf(&(windowTitleBuf[0]), sizeof(windowTitleBuf),
                "%s", title.c_str());
  // copy_label() forces the native caption to update even if the source
  // buffer address is unchanged between consecutive FPS/speed refreshes.
  mainWindow->copy_label(&(windowTitleBuf[0]));
}

void Ep128EmuGUI::updateDisplay_windowMode()
{
  if (((displayMode ^ oldDisplayMode) & 2) != 0) {
    if ((displayMode & 2) != 0) {
      if ((oldDisplayMode & 2) == 0) {
        mainWindowPositionX = mainWindow->x();
        mainWindowPositionY = mainWindow->y();
      }
      mainWindow->fullscreen();
    }
    else {
      mainWindow->fullscreen_off(mainWindowPositionX, mainWindowPositionY,
                                 config.display.width, config.display.height);
      restoreMainWindowPosition();
    }
  }
  resizeWindow(config.display.width, config.display.height);
  Fl::redraw();
  Fl::flush();
  int     newWindowWidth = mainWindow->w();
  int     newWindowHeight = mainWindow->h();
  if ((displayMode & 1) == 0) {
    int statusWidth = 360;
    int topRowMinWidth = 745;
#ifdef ENABLE_A02_2DFX
    // Borrow only the unused menu-to-disk horizontal space. The entire
    // disk/REM/logo block moves left as one: disk-to-REM gap is unchanged.
    // Keep at least 385 px for the native menu; top-row threshold stays 745.
    if (a02Enabled &&
        (typeid(vm) == typeid(Ep128::Ep128VM) ||
         typeid(vm) == typeid(TVC64::TVC64VM)) &&
        newWindowWidth >= topRowMinWidth)
      statusWidth = Ep128Emu::A02StatusLayout::groupWidth(newWindowWidth);
#endif
    statusDisplayGroup->resize(newWindowWidth - statusWidth,
                               (newWindowWidth >= topRowMinWidth ?
                                0 : (newWindowHeight - 30)),
                               statusWidth, 30);
    statusDisplayGroup->show();
    mainMenuBar->resize(0, 2, 380, getMenuBarHeight());
    mainMenuBar->show();


    diskStatusDisplayGroup->resize(statusDisplayGroup->x() + 2,
                                   statusDisplayGroup->y(), 30, 30);
    diskStatusDisplayGroup->show();
  }
  else {
    statusDisplayGroup->hide();
    mainMenuBar->hide();
    diskStatusDisplayGroup->hide();
  }
  oldWindowWidth = -1;
  oldWindowHeight = -1;
  oldDisplayMode = displayMode;
  if (pixelPerfectEnabled && (displayMode & 2) == 0)
    resizePixelPerfectWindow();
  mainWindow->cursor(!(displayMode & 1) ? FL_CURSOR_DEFAULT : FL_CURSOR_NONE);
  mainWindow->redraw();
  mainMenuBar->redraw();
  diskStatusDisplayGroup->redraw();
  updateRecordingStatusDisplay();
  statusDisplayGroup->redraw();
}

void Ep128EmuGUI::updateDisplay_windowSize()
{
  int     newWindowWidth = mainWindow->w();
  int     newWindowHeight = mainWindow->h();
  int     viewportHeight = newWindowHeight;
#if defined(WIN32) && defined(EP128EMU_WINPACING)
  // Driver-specific diagnostic workaround, not a default crop. Software
  // display and explicitly selected legacy pacing keep exact geometry.
  const char *oneRow = std::getenv("EP128EMU_WIN_VSYNC_VIEWPORT");
  if (oneRow && oneRow[0] == '1' && !oneRow[1] && Ep128Emu::winPacingEnabled() &&
      displayMode == 3 && config.display.bufferingMode == 2 && viewportHeight > 1 &&
      dynamic_cast<Fl_Gl_Window *>(emulatorWindow))
    viewportHeight--;
#endif
  if (newWindowWidth != oldWindowWidth || newWindowHeight != oldWindowHeight ||
      ((displayMode & 1) != 0 && emulatorWindow->h() != viewportHeight)) {
    if ((displayMode & 1) == 0) {
      int statusWidth = 360;
      int topRowMinWidth = 745;
#ifdef ENABLE_A02_2DFX
      // Match updateDisplay_windowMode(), including the 385px menu reserve.
      if (a02Enabled &&
          (typeid(vm) == typeid(Ep128::Ep128VM) ||
           typeid(vm) == typeid(TVC64::TVC64VM)) &&
          newWindowWidth >= topRowMinWidth)
        statusWidth = Ep128Emu::A02StatusLayout::groupWidth(newWindowWidth);
#endif
      int h = newWindowHeight - (newWindowWidth >= topRowMinWidth ?
                                 30 : 60);
      emulatorWindow->resize(0, 30, newWindowWidth, h);
      if ((displayMode & 2) == 0) {
        config.display.width = newWindowWidth;
        config.display.height = h;
      }
      statusDisplayGroup->resize(newWindowWidth - statusWidth,
                                 (newWindowWidth >= topRowMinWidth ?
                                  0 : (newWindowHeight - 30)),
                                 statusWidth, 30);
      mainMenuBar->resize(0, 2, 380, getMenuBarHeight());
      diskStatusDisplayGroup->resize(statusDisplayGroup->x() + 2,
                                     statusDisplayGroup->y(), 30, 30);
    }
    else {
      emulatorWindow->resize(0, 0, newWindowWidth, viewportHeight);
      if ((displayMode & 2) == 0) {
        config.display.width = newWindowWidth;
        config.display.height = newWindowHeight;
      }
    }
    oldWindowWidth = newWindowWidth;
    oldWindowHeight = newWindowHeight;
    mainWindow->redraw();
    mainMenuBar->redraw();
    diskStatusDisplayGroup->redraw();
    updateRecordingStatusDisplay();
    statusDisplayGroup->redraw();
  }
  {
    // update mouse coordinate translation parameters
    float w = float(emulatorWindow->w());
    float h = float(emulatorWindow->h());
    mouseXOffset = 0;
    mouseYOffset = 0;
    if (pixelPerfectEnabled) {
      int rx, ry, rw, rh;
      getPixelPerfectDisplayRect(rx, ry, rw, rh);
      mouseXOffset = rx;
      mouseYOffset = ry;
      w = float(rw);
      h = float(rh);
      mouseXScale = (384.0f / w) * float(config.mouse.sensitivityX);
      mouseYScale = (288.0f / h) * float(config.mouse.sensitivityY);
    }
    else if ((w * config.display.pixelAspectRatio / h) < 1.333333f) {
      // aspect ratio < 4:3, using full window width
      mouseXScale = 384.0f / w;
      mouseYScale = mouseXScale / config.display.pixelAspectRatio;
      mouseXScale *= float(config.mouse.sensitivityX);
      mouseYScale *= float(config.mouse.sensitivityY);
    }
    else {
      // aspect ratio >= 4:3, using full window height
      mouseYScale = 288.0f / h;
      mouseXScale = mouseYScale * config.display.pixelAspectRatio;
      mouseYScale *= float(config.mouse.sensitivityY);
      mouseXScale *= float(config.mouse.sensitivityX);
    }
    mouseXMin = int(w * (displayMode == 3 ? 24.0f : 16.0f) / 384.0f + 0.5f);
    mouseYMin = int(h * (displayMode == 3 ? 24.0f : 16.0f) / 288.0f + 0.5f);
    prvMouseXPos = -32768;
    prvMouseYPos = -32768;
  }
}

void Ep128EmuGUI::getPixelPerfectDisplayRect(int& x, int& y, int& w, int& h)
{
  float ppu = 1.0f;
  Fl_Gl_Window *glw = emulatorWindow->as_gl_window();
  if (glw && pixelPerfectEnabled) {
    ppu = glw->pixels_per_unit();
    if (ppu < 1.0f)
      ppu = 1.0f;
  }
  int physicalW = int(float(emulatorWindow->w()) * ppu + 0.5f);
  int physicalH = int(float(emulatorWindow->h()) * ppu + 0.5f);
  int scale = physicalW / 768;
  int sy = physicalH / 576;
  if (sy < scale)
    scale = sy;
  if (scale < 1)
    scale = 1;
  int targetPhysicalW = 768 * scale;
  int targetPhysicalH = 576 * scale;
  w = int(float(targetPhysicalW) / ppu + 0.5f);
  h = int(float(targetPhysicalH) / ppu + 0.5f);
  x = (emulatorWindow->w() - w) >> 1;
  y = (emulatorWindow->h() - h) >> 1;
}

void Ep128EmuGUI::getPixelPerfectWindowSize(float ppu, int& w, int& h)
{
  int screenNum = Fl::screen_num(mainWindow->x(), mainWindow->y(),
                                 mainWindow->w(), mainWindow->h());
  if (screenNum < 0)
    screenNum = 0;
  int sx, sy, sw, sh;
  Fl::screen_work_area(sx, sy, sw, sh, screenNum);

  if (ppu < 1.0f)
    ppu = 1.0f;

  int nativeFrameExtraHeight = 0;
#ifdef __APPLE__
  nativeFrameExtraHeight = ep128emuGetMacOSWindowFrameExtraHeight(mainWindow);
#endif

  w = 768;
  h = 576;
  for (int scale = 16; scale >= 1; scale--) {
    int tmpW = int(float(768 * scale) / ppu + 0.5f);
    int tmpH = int(float(576 * scale) / ppu + 0.5f);
    int chrome = ((displayMode & 1) == 0 ?
                  (tmpW >= 745 ? 30 : 60) : 0);
    if (tmpW <= sw &&
        (tmpH + chrome + nativeFrameExtraHeight) <= sh) {
      w = tmpW;
      h = tmpH;
      break;
    }
  }
}

void Ep128EmuGUI::updatePixelPerfectMenuLabel(bool force)
{
  if (!mainMenuBar)
    return;

  int screenNum = Fl::screen_num(mainWindow->x(), mainWindow->y(),
                                 mainWindow->w(), mainWindow->h());
  if (screenNum < 0)
    screenNum = 0;

  float screenScale = Fl::screen_scale(screenNum);
#ifdef __APPLE__
  screenScale = ep128emuGetMacOSBackingScale(mainWindow);
#endif
  if (screenScale < 1.0f)
    screenScale = 1.0f;

  if (!force &&
      screenNum == pixelPerfectMenuScreenNum &&
      screenScale == pixelPerfectMenuScreenScale &&
      displayMode == pixelPerfectMenuDisplayMode)
    return;

  int w = 0, h = 0;
  getPixelPerfectWindowSize(screenScale, w, h);

  const int menuIndex = ep128emuFindMenuIndexByCallback(
      mainMenuBar, &menuCallback_Options_DpyPixelPerfect);
  if (menuIndex >= 0) {
    char label[96];
    std::snprintf(label, sizeof(label),
                  "Set size to %dx%d (Pixel Perfect)", w, h);
    mainMenuBar->replace(menuIndex, label);
    mainMenuBar->redraw();
  }

  pixelPerfectMenuScreenNum = screenNum;
  pixelPerfectMenuScreenScale = screenScale;
  pixelPerfectMenuDisplayMode = displayMode;
}

void Ep128EmuGUI::resizePixelPerfectWindow()
{
  if (!pixelPerfectEnabled || (displayMode & 2) != 0)
    return;

  float ppu = 1.0f;
  Fl_Gl_Window *glw = emulatorWindow->as_gl_window();
  if (glw) {
    ppu = glw->pixels_per_unit();
    if (ppu < 1.0f)
      ppu = 1.0f;
  }

  int bestW = 0, bestH = 0;
  getPixelPerfectWindowSize(ppu, bestW, bestH);
  mainWindowPositionX = mainWindow->x();
  mainWindowPositionY = mainWindow->y();
  resizeWindow(bestW, bestH);
  restoreMainWindowPosition();
  updatePixelPerfectMenuLabel(true);
}

void Ep128EmuGUI::applyPixelPerfectDisplayState(bool remapHighRes_)
{
#ifdef __APPLE__
  Fl_Gl_Window *glw = emulatorWindow->as_gl_window();
  if (glw) {
    bool needHighRes = pixelPerfectEnabled;
    bool isHighRes = (glw->shown() && glw->pixels_per_unit() > 1.5f);
    Fl::use_high_res_GL(needHighRes ? 1 : 0);
    if (remapHighRes_ && glw->shown() && needHighRes != isHighRes) {
      glw->hide();
      Fl::check();
      glw->show();
      Fl::check();
      glw->take_focus();
    }
  }
#endif

  Ep128Emu::VideoDisplay::DisplayParameters dp(display.getDisplayParameters());
  if (dp.pixelPerfect != pixelPerfectEnabled) {
    dp.pixelPerfect = pixelPerfectEnabled;
    display.setDisplayParameters(dp);
  }

  if (pixelPerfectEnabled)
    resizePixelPerfectWindow();
  oldWindowWidth = -1;
  oldWindowHeight = -1;
  emulatorWindow->redraw();
  syncRecordingStatusState();
  updateRecordingStatusDisplay();
  updateMenu();
}

void Ep128EmuGUI::updateRuntimeStatusDisplay(
    const Ep128Emu::VMThread::VMThreadStatus& status)
{
#if defined(__APPLE__)
  char statusLabel[96];
  Ep128EmuRewindStatus::format(
      statusLabel, sizeof(statusLabel), status.isPaused,
      status.rewindUnavailableReason, status.rewindTimelinePosition,
      status.rewindTimelineLength, measuredFPS, false, status.issue7ClockValue);
  ep128emuSetMacOSTitlebarStatus(
      mainWindow, statusLabel,
      runtimeHUDEnabled && ((displayMode & 1) == 0));
#elif defined(WIN32) || defined(__linux__)
  // The caption metric follows the same read-only VMThread status on Win
  // and Linux. No unsynchronized GUI read of CPC/ZX media/controller state.
  char statusLabel[128];
  Ep128EmuRewindStatus::format(
      statusLabel, sizeof(statusLabel), status.isPaused,
      status.rewindUnavailableReason, status.rewindTimelinePosition,
      status.rewindTimelineLength, measuredFPS, true, status.issue7ClockValue);
  if (runtimeStatusText != statusLabel) {
    runtimeStatusText = statusLabel;
    updateDisplay_windowTitle();
  }
#else
  (void) status;
#endif
}

#ifdef ENABLE_A02_2DFX
void Ep128EmuGUI::updateA02DebugPanel()
{
  if (!a02DebugWindow || !a02DebugWindow->shown())
    return;
  const bool attached = a02Enabled &&
      (typeid(vm) == typeid(Ep128::Ep128VM) ||
       typeid(vm) == typeid(TVC64::TVC64VM));
  uint8_t status = 0xFF;
  bool engine = false;
  if (attached && typeid(vm) == typeid(Ep128::Ep128VM)) {
    const Ep128::Ep128VM& ep = static_cast<const Ep128::Ep128VM&>(vm);
    status = ep.getA02StatusSnapshot();
    engine = ep.getA02EngineActive();
  }
  else if (attached && typeid(vm) == typeid(TVC64::TVC64VM)) {
    const TVC64::TVC64VM& tvc = static_cast<const TVC64::TVC64VM&>(vm);
    status = tvc.getA02StatusSnapshot();
    engine = tvc.getA02EngineActive();
  }
  if (a02DebugLastStatus == int(status) &&
      a02DebugLastEnabled == attached && a02DebugLastEngine == engine)
    return;
  a02DebugLastStatus = int(status);
  a02DebugLastEnabled = attached;
  a02DebugLastEngine = engine;

  char caption[128];
  if (attached)
    std::snprintf(caption, sizeof(caption),
                  "IN F8h (248): %02X    Engine: %s", unsigned(status),
                  (engine ? "ON" : "OFF"));
  else
    std::snprintf(caption, sizeof(caption),
                  "IN F8h (248): --    2DFX detached");
  a02DebugStatusText->copy_label(caption);
  for (int i = 0; i < 8; i++) {
    const int bit = 7 - i;
    const bool asserted = attached && ((status & (1u << bit)) == 0);
    Fl_Box *led = a02DebugLEDs[i];
    if (!led) continue;
    led->color(asserted ? fl_rgb_color(38, 159, 95)
                        : fl_rgb_color(88, 90, 92));
    led->redraw();
  }
}
#endif

void Ep128EmuGUI::updateRecordingStatusDisplay()
{
  // Reserve left-hand space for disk, REM1/REM2 and demo P/R indicators.
  const int sx = statusDisplayGroup->x();
  const int sy = statusDisplayGroup->y();
  const int y0 = sy + 5;
  int x0 = sx + 151;
#ifdef ENABLE_A02_2DFX
  // When recording, the logo/tape description is hidden. Both recording
  // timers fit immediately after the REM/demo indicators; a single recorder
  // never competes with the tape clock at the common 406..472 widths.
  if (a02Enabled && a02LogoStatus)
    x0 = sx + Ep128Emu::A02StatusLayout::recordStartX();
#endif

#ifdef ENABLE_A02_2DFX
  if (a02LogoStatus && a02PowerLED) {
    a02LogoStatus->hide();
    a02PowerLED->hide();
    // Restore the original disk/REM gap: disk ends at x32; REM starts x38.
    // The optional demo P/R indicator occupies a narrow dedicated slot
    // between REM2 and 2DFX, never painted over the logo or REM text.
    remCaptionDisplay->label("REM:");
    remCaptionDisplay->resize(sx + Ep128Emu::A02StatusLayout::remCaptionX(),
                              sy + 5, 30, 20);
    rem1StatusDisplay->resize(sx + Ep128Emu::A02StatusLayout::rem1LedX(),
                              sy + 10, 11, 11);
    rem1NumberDisplay->resize(sx + Ep128Emu::A02StatusLayout::rem1NumberX(),
                              sy + 5, 11, 20);
    rem2StatusDisplay->resize(sx + Ep128Emu::A02StatusLayout::rem2LedX(),
                              sy + 10, 11, 11);
    rem2NumberDisplay->resize(sx + Ep128Emu::A02StatusLayout::rem2NumberX(),
                              sy + 5, 11, 20);
    if (a02Enabled)
      demoStatusDisplay2->resize(sx + Ep128Emu::A02StatusLayout::demoBadgeX(),
          sy + 5, Ep128Emu::A02StatusLayout::demoBadgeWidth(), 20);
    else
      demoStatusDisplay2->resize(sx + 131, sy + 5, 14, 20);

    if (a02Enabled) {
      // REM2 ends x119, demo x121..133, logo x134..186, LED x189..200.
      // The black clock remains right-anchored; 100 FLTK units matches the
      // original emulator and returns another 10 units to tape information.
      a02LogoStatus->resize(sx + Ep128Emu::A02StatusLayout::logoX(),
                            sy + 5, Ep128Emu::A02StatusLayout::logoWidth(), 20);
      a02PowerLED->resize(sx + Ep128Emu::A02StatusLayout::powerLedX(),
                          sy + 10, 11, 11);
      a02PowerLED->color(a02EngineActive ?
          fl_rgb_color(38, 159, 95) : fl_rgb_color(88, 90, 92));
      // Recording timers take precedence over logo/LED, as before.
      if (!oldVideoRecordingFlag && !oldAudioRecordingFlag) {
        a02LogoStatus->show();
        a02PowerLED->show();
      }
      const int groupWidth = statusDisplayGroup->w();
      const int counterStart = Ep128Emu::A02StatusLayout::counterX(groupWidth);
      tapeInfoDisplay->resize(sx + Ep128Emu::A02StatusLayout::tapeInfoX(), y0,
          Ep128Emu::A02StatusLayout::tapeInfoWidth(groupWidth), 20);
      tapeInfoDisplay->align(Fl_Align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE |
                                    FL_ALIGN_CLIP));
      tapePositionDisplay->resize(sx + counterStart, y0,
          Ep128Emu::A02StatusLayout::counterWidth(), 20);
      tapePositionDisplay->align(Fl_Align(FL_ALIGN_RIGHT | FL_ALIGN_INSIDE |
                                        FL_ALIGN_CLIP));
      tapeStatusDisplay->resize(sx + counterStart + 4, y0, 20, 20);
      tapeStatusDisplay->align(Fl_Align(FL_ALIGN_CENTER | FL_ALIGN_INSIDE));
    }
    else {
      tapeInfoDisplay->align(Fl_Align(FL_ALIGN_CENTER | FL_ALIGN_INSIDE));
      tapeInfoDisplay->resize(sx + 151, y0, 106, 20);
      tapePositionDisplay->resize(sx + 258, y0, 100, 20);
      tapeStatusDisplay->resize(sx + 258, y0, 20, 20);
    }
  }
#endif

  videoRecordStatusDisplay->hide();
  audioRecordStatusDisplay->hide();

  if (!oldVideoRecordingFlag && !oldAudioRecordingFlag) {
    tapeInfoDisplay->show();
    tapePositionDisplay->show();
    mainWindow->redraw();
    return;
  }

  tapeInfoDisplay->hide();

  if (oldVideoRecordingFlag && oldAudioRecordingFlag) {
    // Two compact recording timers retain the disk/REM/demo slots.
    // Hide tape position only while both recorders are active.
    tapePositionDisplay->hide();

    videoRecordStatusDisplay->resize(x0, y0, 102, 20);
    videoRecordLabelDisplay->resize(x0 + 2, y0, 43, 20);
    videoRecordTimeDisplay->resize(x0 + 44, y0, 56, 20);

    audioRecordStatusDisplay->resize(x0 + 105, y0, 102, 20);
    audioRecordLabelDisplay->resize(x0 + 107, y0, 43, 20);
    audioRecordTimeDisplay->resize(x0 + 149, y0, 56, 20);

    videoRecordStatusDisplay->show();
    audioRecordStatusDisplay->show();
  }
  else {
    // Below 760px of combined menu+status space, one timer occupies the
    // same compact slot as the tape clock. Never draw two counters on top.
    if (a02Enabled && statusDisplayGroup->w() < 370)
      tapePositionDisplay->hide();
    else
      tapePositionDisplay->show();
    Fl_Group *g = (oldVideoRecordingFlag ?
                   videoRecordStatusDisplay : audioRecordStatusDisplay);
    Fl_Box *l = (oldVideoRecordingFlag ?
                 videoRecordLabelDisplay : audioRecordLabelDisplay);
    Fl_Box *t = (oldVideoRecordingFlag ?
                 videoRecordTimeDisplay : audioRecordTimeDisplay);
    g->resize(x0, y0, 105, 20);
    l->resize(x0 + 2, y0, 45, 20);
    t->resize(x0 + 48, y0, 55, 20);
    g->show();
  }
  mainWindow->redraw();
}

void Ep128EmuGUI::syncRecordingStatusState()
{
  bool newAudioRecordingFlag = (config.sound.file.length() > 0);
  bool newVideoRecordingFlag = (activeVideoCaptureFormat >= 0);
  bool changed = false;

  if (newAudioRecordingFlag != oldAudioRecordingFlag) {
    oldAudioRecordingFlag = newAudioRecordingFlag;
    if (oldAudioRecordingFlag) {
      audioRecordTimer.reset();
      audioRecordTimeDisplay->label("00:00");
    }
    changed = true;
  }

  if (newVideoRecordingFlag != oldVideoRecordingFlag) {
    oldVideoRecordingFlag = newVideoRecordingFlag;
    if (oldVideoRecordingFlag) {
      videoRecordTimer.reset();
      videoRecordTimeDisplay->label("00:00");
    }
    changed = true;
  }

  if (changed)
    updateRecordingStatusDisplay();
}




static void c10RenderFloppyDriveLEDs(
    Fl_Box *driveALEDDisplay, Fl_Box *driveBLEDDisplay,
    Fl_Box *driveCLEDDisplay, Fl_Box *driveDLEDDisplay,
    uint32_t& oldFloppyDriveLEDState, uint32_t newFloppyDriveLEDState)
{
  if (newFloppyDriveLEDState != oldFloppyDriveLEDState) {
    oldFloppyDriveLEDState = newFloppyDriveLEDState;
    // FLTK color (5*8*5 RGB) = 56 + 8*R(0..4) + G(0..7) + 40*B(0..4)
    static const unsigned char ledColors_[64] = {
       56,  92,  63,  87,  128,  92,  63,  87,
       56,  92,  63,  87,  128, 128, 128, 128,
      236,  92,  63,  87,  128,  92,  63,  87,
      236,  92,  63,  87,  128, 128, 128, 128,
      236, 236, 236, 236,  236, 236, 236, 236,
      236, 236, 236, 236,  236, 236, 236, 236,
      239, 239, 239, 239,  239, 239, 239, 239,
      239, 239, 239, 239,  239, 239, 239, 239
    };
    driveALEDDisplay->color(
        Fl_Color(ledColors_[newFloppyDriveLEDState & 0x0FU]));
    driveALEDDisplay->redraw();
    driveBLEDDisplay->color(
        Fl_Color(ledColors_[(newFloppyDriveLEDState >> 8) & 0x0FU]));
    driveBLEDDisplay->redraw();
    driveCLEDDisplay->color(
        Fl_Color(ledColors_[(newFloppyDriveLEDState >> 16) & 0x3FU]));
    driveCLEDDisplay->redraw();
    driveDLEDDisplay->color(
        Fl_Color(ledColors_[(newFloppyDriveLEDState >> 24) & 0x3FU]));
    driveDLEDDisplay->redraw();
  }
}

void Ep128EmuGUI::updateDisplay(double t)
{
#ifdef WIN32
  uintptr_t currentThreadID = uintptr_t(GetCurrentThreadId());
#else
  uintptr_t currentThreadID = uintptr_t(pthread_self());
#endif
  if (currentThreadID != mainThreadID) {
    Ep128Emu::Timer::wait(t * 0.5);
    return;
  }
  if(cbm1541Debugger)cbm1541Debugger->poll();
  if (browseFileWindowShowFlag | debugWindowShowFlag) {
    // Native panels pump nested events; never enter show recursively.
    if (browseFileWindowShowFlag && !nativePickerGate.showing()) {
      browseFileStatus = showNativeFileChooser();
      browseFileWindowShowFlag = false;
    }
    if (debugWindowShowFlag) {
      debugWindow->show();
      debugWindowShowFlag = false;
    }
  }
  if (windowToShow) {
    windowToShow->show();
    windowToShow = (Fl_Window *) 0;
  }
  if (flDisplay->haveFramesPending())
    t = t * 0.5;
  if (updateDisplayEntered) {
    // if re-entering this function:
    Fl::wait(t);
    return;
  }
  updateDisplayEntered = true;
  Ep128Emu::VMThread::VMThreadStatus  vmThreadStatus(vmThread);
  // Pause may also originate from debugger/error paths or worker startup.
  // The explicit Pause menu still fences and drains the in-flight frame.
  flDisplay->setPresentationPaused(vmThreadStatus.isPaused);
  if (vmThreadStatus.threadStatus != 0) {
    exitFlag = true;
    if (vmThreadStatus.threadStatus < 0)
      errorFlag = true;
  }
  if (displayMode != oldDisplayMode) {
    updateDisplay_windowMode();
  }
  else if (mainWindow->w() != oldWindowWidth ||
           mainWindow->h() != oldWindowHeight) {
    updateDisplay_windowSize();
  }
  updatePixelPerfectMenuLabel();
#ifdef ENABLE_A02_2DFX
  if (!exitFlag && (typeid(vm) == typeid(Ep128::Ep128VM) || typeid(vm) == typeid(TVC64::TVC64VM))) {
    const bool attached = typeid(vm) == typeid(Ep128::Ep128VM) ? static_cast<const Ep128::Ep128VM&>(vm).getA02Enabled() : static_cast<const TVC64::TVC64VM&>(vm).getA02Enabled();
    if (attached != a02Enabled) {
      a02Enabled = attached;
      if (!a02StartupDemoOverride)
        a02ProfileEnabled = attached;
      updateMenu();
      oldWindowWidth = -1;
      updateDisplay_windowSize();
      mainWindow->redraw();
    }
  }
#endif
#ifdef ENABLE_A02_2DFX
  if (!exitFlag && (typeid(vm) == typeid(Ep128::Ep128VM) ||
                    typeid(vm) == typeid(TVC64::TVC64VM))) {
    const bool newer = typeid(vm) == typeid(Ep128::Ep128VM) ?
      static_cast<const Ep128::Ep128VM&>(vm).getA02Model122() :
      static_cast<const TVC64::TVC64VM&>(vm).getA02Model122();
    if (newer != a02Model122) { a02Model122 = newer; updateMenu(); }
  }
#endif
  syncRecordingStatusState();
#ifdef ENABLE_A02_2DFX
  if (!exitFlag && a02Enabled && a02PowerLED) {
    bool active = false;
    if (typeid(vm) == typeid(Ep128::Ep128VM))
      active = static_cast<const Ep128::Ep128VM&>(vm).getA02EngineActive();
    else if (typeid(vm) == typeid(TVC64::TVC64VM))
      active = static_cast<const TVC64::TVC64VM&>(vm).getA02EngineActive();
    if (active != a02EngineActive) {
      a02EngineActive = active;
      a02PowerLED->color(active ? fl_rgb_color(38, 159, 95)
                                : fl_rgb_color(88, 90, 92));
      a02PowerLED->redraw();
    }
  }
#endif
#ifdef ENABLE_A02_2DFX
  updateA02DebugPanel();
#endif
  if (vmThreadStatus.isPaused != oldPauseFlag) {
    oldPauseFlag = vmThreadStatus.isPaused;
    updateDisplay_windowTitle();
  }
  if (basicHostSpeedActive != vmThreadStatus.basicHostSpeedActive) {
    basicHostSpeedActive = vmThreadStatus.basicHostSpeedActive;
    updateMenu();
  }
  if (typeid(vm) == typeid(Ep128::Ep128VM) &&
      issue7ClockEnabled != (vmThreadStatus.issue7ClockValue != 0)) {
    issue7ClockEnabled = (vmThreadStatus.issue7ClockValue != 0);
    if (machineConfigWindow->shown()) machineConfigWindow->updateAdvancedControls();
  }
  if (typeid(vm) == typeid(Ep128::Ep128VM) &&
      turboExdosEnabled != vmThreadStatus.turboExdosEnabled) {
    turboExdosEnabled = vmThreadStatus.turboExdosEnabled;
    if (machineConfigWindow->shown()) machineConfigWindow->updateAdvancedControls();
  }
  {
    const int nextFrameIndex = ep128emuFindMenuIndexByCallback(
        mainMenuBar, &menuCallback_Machine_NextFrame);
    if (nextFrameIndex >= 0) {
      Fl_Menu_Item *nextFrameItem = const_cast<Fl_Menu_Item *>(
          mainMenuBar->menu() + nextFrameIndex);
      // Even at the latest recorded position, Next must simulate one
      // new emulated frame. Only forward travel within recorded history
      // remains restricted by the recorded-future boundary.
      if (oldPauseFlag)
        nextFrameItem->activate();
      else
        nextFrameItem->deactivate();
    }
  }
  {
    const int previousFrameIndex = ep128emuFindMenuIndexByCallback(
        mainMenuBar, &menuCallback_Machine_PreviousFrame);
    if (previousFrameIndex >= 0) {
      Fl_Menu_Item *previousFrameItem = const_cast<Fl_Menu_Item *>(
          mainMenuBar->menu() + previousFrameIndex);
      if (oldPauseFlag && vmThreadStatus.rewindFramesAvailable > 0 &&
          !oldAudioRecordingFlag && !oldVideoRecordingFlag)
        previousFrameItem->activate();
      else
        previousFrameItem->deactivate();
    }
  }
  {
    const int previous100Index = ep128emuFindMenuIndexByCallback(
        mainMenuBar, &menuCallback_Machine_Previous100);
    if (previous100Index >= 0) {
      Fl_Menu_Item *previous100Item = const_cast<Fl_Menu_Item *>(
          mainMenuBar->menu() + previous100Index);
      if (oldPauseFlag && vmThreadStatus.rewindFramesAvailable > 0 &&
          !oldAudioRecordingFlag && !oldVideoRecordingFlag)
        previous100Item->activate();
      else
        previous100Item->deactivate();
    }
  }
  {
    const int next100Index = ep128emuFindMenuIndexByCallback(
        mainMenuBar, &menuCallback_Machine_Next100);
    if (next100Index >= 0) {
      Fl_Menu_Item *next100Item = const_cast<Fl_Menu_Item *>(
          mainMenuBar->menu() + next100Index);
      if (oldPauseFlag &&
          vmThreadStatus.rewindTimelinePosition <
              vmThreadStatus.rewindTimelineLength)
        next100Item->activate();
      else
        next100Item->deactivate();
    }
  }
  {
    const int oldestFrameIndex = ep128emuFindMenuIndexByCallback(
        mainMenuBar, &menuCallback_Machine_OldestFrame);
    if (oldestFrameIndex >= 0) {
      Fl_Menu_Item *oldestFrameItem = const_cast<Fl_Menu_Item *>(
          mainMenuBar->menu() + oldestFrameIndex);
      if (oldPauseFlag && vmThreadStatus.rewindFramesAvailable > 0 &&
          !oldAudioRecordingFlag && !oldVideoRecordingFlag)
        oldestFrameItem->activate();
      else
        oldestFrameItem->deactivate();
    }
  }
  {
    const int latestFrameIndex = ep128emuFindMenuIndexByCallback(
        mainMenuBar, &menuCallback_Machine_LatestFrame);
    if (latestFrameIndex >= 0) {
      Fl_Menu_Item *latestFrameItem = const_cast<Fl_Menu_Item *>(
          mainMenuBar->menu() + latestFrameIndex);
      if (oldPauseFlag &&
          vmThreadStatus.rewindTimelinePosition <
              vmThreadStatus.rewindTimelineLength)
        latestFrameItem->activate();
      else
        latestFrameItem->deactivate();
    }
  }
  int   newDemoStatus = (vmThreadStatus.isDemoRecordingPending ? 3 :
                         (vmThreadStatus.isRecordingDemo ?
                          2 : (vmThreadStatus.isPlayingDemo ? 1 : 0)));
  if (newDemoStatus != oldDemoStatus) {
    Fl_Menu_Item& m = getMenuItem(0);   // "File/Stop demo (" EP128EMU_ALT_KEY_TEXT "K)"
    if (newDemoStatus == 0) {
      if (oldDemoStatus >= 2)
        closeDemoFile(false);
      demoStatusDisplay1->hide();
      demoStatusDisplay2->hide();
      m.deactivate();
    }
    else {
      // Compact demo P/R badge follows the disk and REM indicators.
      // Keep the verbose "Demo:" label hidden to avoid overlap.
      demoStatusDisplay1->hide();
      demoStatusDisplay2->show();
      if (newDemoStatus == 1) {
        demoStatusDisplay2->labelcolor(Fl_Color(6));
        demoStatusDisplay2->label("P");
        demoStatusDisplay2->tooltip("Demo playback");
      }
      else if (newDemoStatus == 3) {
        demoStatusDisplay2->labelcolor(Fl_Color(3));
        demoStatusDisplay2->label("W");
        demoStatusDisplay2->tooltip("Waiting for FILE: channels to close");
      }
      else {
        demoStatusDisplay2->labelcolor(Fl_Color(1));
        demoStatusDisplay2->label("R");
        demoStatusDisplay2->tooltip("Demo recording");
      }
      m.activate();
    }
    oldDemoStatus = newDemoStatus;
    mainWindow->redraw();
  }
  if (vmThreadStatus.tapeSampleRate != oldTapeSampleRate ||
      vmThreadStatus.tapeSampleSize != oldTapeSampleSize ||
      vmThreadStatus.tapeReadOnly != oldTapeReadOnlyFlag) {
    oldTapeSampleRate = vmThreadStatus.tapeSampleRate;
    oldTapeSampleSize = vmThreadStatus.tapeSampleSize;
    oldTapeReadOnlyFlag = vmThreadStatus.tapeReadOnly;
    if (vmThreadStatus.tapeSampleRate < 1L || vmThreadStatus.tapeSampleSize < 1) {
      tapeInfoDisplay->label("Tape: none");
      tapeInfoDisplay->tooltip("No tape image selected");
    }
    else {
      char fullInfo[128];
      char shortInfo[64];
      std::snprintf(fullInfo, sizeof(fullInfo), "Tape: %ldHz %dbit %s",
                    vmThreadStatus.tapeSampleRate, vmThreadStatus.tapeSampleSize,
                    (vmThreadStatus.tapeReadOnly ? "RO" : "RW"));
      std::snprintf(shortInfo, sizeof(shortInfo), "%gk/%db %s",
                    double(vmThreadStatus.tapeSampleRate) / 1000.0,
                    vmThreadStatus.tapeSampleSize,
                    (vmThreadStatus.tapeReadOnly ? "RO" : "RW"));
      tapeInfoDisplay->copy_label(shortInfo);
      tapeInfoDisplay->copy_tooltip(fullInfo);
    }
    mainWindow->redraw();
  }
  if (tapeButtonState != oldTapeButtonState ||
      oldForceTapeMotorOn != config.tape.forceMotorOn) {
    oldTapeButtonState = tapeButtonState;
    oldForceTapeMotorOn = config.tape.forceMotorOn;
    tapeStatusDisplay->tooltip(oldForceTapeMotorOn ?
      "Tape motor FORCE ON (REM overridden)" : "Tape Play/Record state");
    switch (tapeButtonState) {
    case 1:
      tapeStatusDisplay->labelcolor(Fl_Color(6));
      tapeStatusDisplay->label(oldForceTapeMotorOn ? "P*" : "P");
      break;
    case 2:
      tapeStatusDisplay->labelcolor(Fl_Color(1));
      tapeStatusDisplay->label(oldForceTapeMotorOn ? "R*" : "R");
      break;
    default:
      tapeStatusDisplay->labelcolor(Fl_Color(6));
      tapeStatusDisplay->label(oldForceTapeMotorOn ? "*" : "");
      break;
    }
    tapePositionDisplay->redraw();
    tapeStatusDisplay->redraw();
  }
  long  newTapePosition = long(vmThreadStatus.tapePosition * 10.0 + 0.25);
  newTapePosition = (newTapePosition >= 0L ? newTapePosition : -1L);
  if (newTapePosition != oldTapePosition) {
    oldTapePosition = newTapePosition;
    if (newTapePosition >= 0L) {
      char  tmpBuf[256];
      int   h, m, s, ds;
      ds = int(newTapePosition % 10L);
      s = int((newTapePosition / 10L) % 60L);
      m = int((newTapePosition / 600L) % 60L);
      h = int((newTapePosition / 36000L) % 100L);
      std::snprintf(&(tmpBuf[0]), sizeof(tmpBuf),
                    "%02d:%02d:%02d.%d", h, m, s, ds);
      tapePositionDisplay->copy_label(&(tmpBuf[0]));
    }
    else
      tapePositionDisplay->label("--:--:--.-");
    tapePositionDisplay->redraw();
    tapeStatusDisplay->redraw();
  }
  // The PLAY/REC motor engagements use the original native sound.
  // STOP relay edges are mixed by the VM's host PCM output.
  const uint32_t newRelayCount = vmThreadStatus.tapeMotorClickCount;
  if (newRelayCount > oldTapeMotorClickCount &&
      tapeRelayClickEnabled && config.vm.speedPercentage == 100U &&
      !archiveAutoRunSpeedOverrideActive && !cbmQuickLoadPending &&
      !vmThreadStatus.basicHostSpeedActive &&
      !vmThreadStatus.isPaused && !vmThreadStatus.isPlayingDemo) {
#ifdef __APPLE__
    ep128emuPlayMacOSRelayClick();
#elif defined(WIN32)
    (void) ep128emuPlayWindowsRelayClick();
#endif
  }
  oldTapeMotorClickCount = newRelayCount;
  // Round LEDs show the independent DAVE REM outputs (not FORCE motor).
  if (oldTapeRemoteState != vmThreadStatus.tapeRemoteState) {
    oldTapeRemoteState = vmThreadStatus.tapeRemoteState;
    rem1StatusDisplay->color((oldTapeRemoteState & 1U) ?
                             fl_rgb_color(38, 159, 95) :
                             fl_rgb_color(225, 228, 230));
    rem2StatusDisplay->color((oldTapeRemoteState & 2U) ?
                             fl_rgb_color(38, 159, 95) :
                             fl_rgb_color(225, 228, 230));
    rem1StatusDisplay->redraw();
    rem2StatusDisplay->redraw();
  }
  c10RenderFloppyDriveLEDs(
      driveALEDDisplay, driveBLEDDisplay, driveCLEDDisplay,
      driveDLEDDisplay, oldFloppyDriveLEDState,
      vmThreadStatus.floppyDriveLEDState);
  syncCbmMftColdReset(vmThreadStatus.cbmColdResetEpoch);
  // Only the VM-thread status snapshot owns the IEC indicator. Preserve all
  // four EXDOS/IDE LEDs and the existing 30px group; no extra VM lock.
  const uint8_t cbmLED = vmThreadStatus.cbmDriveLEDState;
  if (cbmLED != oldCbmDriveLEDState) {
    const bool powered=(cbmLED & 0xAAU)!=0;
    const int x=diskStatusDisplayGroup->x(), y=diskStatusDisplayGroup->y();
    Fl_Box* legacy[]={driveALEDDisplay,driveBLEDDisplay,driveCLEDDisplay,driveDLEDDisplay};
    Fl_Box* units[]={cbmDrive8LED,cbmDrive9LED,cbmDrive10LED,cbmDrive11LED};
    for (unsigned i=0;i<4;++i) {
      legacy[i]->resize(x+(powered?3:6),y+2+7*int(i),powered?10:18,5);
      const unsigned state=(cbmLED>>(i*2))&3U;
      units[i]->resize(x+15,y+2+7*int(i),12,5);
      if (state&2U) {
        units[i]->color((state&1U)?FL_RED:fl_rgb_color(38,159,95));
        units[i]->show();
      } else units[i]->hide();
      units[i]->redraw();
    }
    diskStatusDisplayGroup->redraw();
    oldCbmDriveLEDState=cbmLED;
  }
  // Generation-qualified status from the worker prevents a previous
  // success/failure from being attributed to a newly requested load.
  if (cbmQuickLoadPending &&
      vmThreadStatus.cbmQuickLoadGeneration == cbmQuickLoadPending &&
      vmThreadStatus.cbmQuickLoadState >= Ep128EmuCbmQuickLoad::Complete) {
    cbmQuickLoadPending = 0U;
    updateMenu();
    if (vmThreadStatus.cbmQuickLoadState == Ep128EmuCbmQuickLoad::Failed)
      errorMessage("CBM-MFT driver not verified. Check BASIC and FILE:/TAPE: I/O.");
  }
  double statsElapsed = statsTimer.getRealTime();
  if (statsElapsed >= 0.5) {
    // Refresh only the visible CBM tab, never hash guest RAM in the
    // normal closed-dialog hot path. The query never mutates guest state.
    if (diskConfigWindow && diskConfigWindow->shown())
      diskConfigWindow->pollCbmMftActiveControls();
    uint64_t currentFrameSequence = display.getFrameSequenceNumber();
    uint64_t frameDelta = currentFrameSequence - statsFrameSequence;
    statsFrameSequence = currentFrameSequence;
    measuredFPS = double(frameDelta) / statsElapsed;
    statsTimer.reset();

    if (oldVideoRecordingFlag) {
      char elapsed[32];
      ep128emuFormatElapsed(elapsed, sizeof(elapsed),
                            vmThreadStatus.videoCaptureDurationSeconds);
      videoRecordTimeDisplay->copy_label(elapsed);
      videoRecordTimeDisplay->redraw();
      videoRecordStatusDisplay->redraw();
    }
    if (oldAudioRecordingFlag) {
      char elapsed[32];
      ep128emuFormatElapsed(elapsed, sizeof(elapsed),
                            audioRecordTimer.getRealTime());
      audioRecordTimeDisplay->copy_label(elapsed);
      audioRecordTimeDisplay->redraw();
      audioRecordStatusDisplay->redraw();
    }

    int32_t newSpeedPercentage = int32_t(vmThreadStatus.speedPercentage + 0.5f);
    if (newSpeedPercentage != oldSpeedPercentage) {
      oldSpeedPercentage = newSpeedPercentage;
      updateDisplay_windowTitle();
    }
  }
  // Publish one complete status after FPS sampling. A separate FPS-only
  // titlebar write would temporarily erase the programmable clock field.
  updateRuntimeStatusDisplay(vmThreadStatus);
  // A machine switch uses VMThread::quit(false) and exits this GUI before
  // spawning the requested next machine. Once threadStatus reports exit,
  // never try to re-lock that VM from this (or a nested modal) UI update.
  // The old unconditional printer poll recursively reopened the same error
  // dialog while the previous Enterprise VM was shutting down.
  // ESC/P is serviced by the FLTK printer timer even inside menus.
  // Text and RAW file output keep the main-loop native chooser path.
  if (!exitFlag && printerOutputFormat!=2) pollPrinterOutput();
  // Menu state is synchronized only outside the nested FLTK menu loop.
  if(cbmPrinterSoundEnabled && typeid(vm)==typeid(Ep128::Ep128VM) && !cbmPrinterAudio.ready()) {
    cbmPrinterSoundEnabled=false;
    updateMenu();
  }
  Fl::wait(t);
  updateDisplayEntered = false;
}

void Ep128EmuGUI::errorMessage(const char *msg)
{
  Ep128EmuDiagnostic::event("GUI_ERROR",msg);
  Fl::lock();
  while (errorMessageWindow->shown()) {
    Fl::unlock();
    updateDisplay();
    Fl::lock();
  }
  if (msg)
    errorMessageText->copy_label(msg);
  else
    errorMessageText->label("");
  errorMessageWindow->set_modal();
  windowToShow = errorMessageWindow;
  while (true) {
    Fl::unlock();
    try {
      updateDisplay();
    }
    catch (...) {
    }
    Fl::lock();
    if (windowToShow != errorMessageWindow && !errorMessageWindow->shown()) {
      errorMessageText->label("");
      Fl::unlock();
      break;
    }
  }
}

Fl_Menu_Item& Ep128EmuGUI::getMenuItem(int n)
{
  const char  *s = (char *) 0;
  switch (n) {
  case 0:
    s = "File/Stop demo (" EP128EMU_ALT_KEY_TEXT "K)";
    break;
  case 1:
    s = "File/Record audio/Stop";
    break;
  case 2:
    s = "File/Record video/Stop";
    break;
  case 3:
    s = "Machine/Speed/No limit";
    break;
  case 4:
    s = "Options/Process priority/Idle";
    break;
  case 5:
    s = "Options/Process priority/Below normal";
    break;
  case 6:
    s = "Options/Process priority/Normal";
    break;
  case 7:
    s = "Options/Process priority/Above normal";
    break;
  case 8:
    s = "Options/Process priority/High";
    break;
  default:
    throw Ep128Emu::Exception("internal error: invalid menu item number");
  }
  return *(const_cast<Fl_Menu_Item *>(mainMenuBar->find_item(s)));
}

int Ep128EmuGUI::getMenuItemIndex(int n)
{
  const Fl_Menu_Item  *tmp = &(getMenuItem(n));
  return int(tmp - mainMenuBar->menu());
}

int Ep128EmuGUI::getMenuBarHeight() const
{
#ifdef __APPLE__
  return (largeMenuEnabled ? 30 : 26);
#else
  return 30;
#endif
}

void Ep128EmuGUI::applyMenuSize()
{
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  int menuTextSize = FL_NORMAL_SIZE;
  int menuLineSpacing = 4;
#ifdef __APPLE__
  if (largeMenuEnabled) {
    // Retina/HiDPI mode retained from the accepted enlarged-menu baseline.
    float menuDpiH = 96.0f;
    float menuDpiV = 96.0f;
    Fl::screen_dpi(menuDpiH, menuDpiV, 0);
    float menuDpi = (menuDpiH > menuDpiV ? menuDpiH : menuDpiV);
    menuTextSize = int((16.0f * menuDpi / 96.0f) + 0.5f);
    if (menuTextSize < 18)
      menuTextSize = 18;
    else if (menuTextSize > 22)
      menuTextSize = 22;
    menuLineSpacing = int((7.0f * menuDpi / 96.0f) + 0.5f);
    if (menuLineSpacing < 8)
      menuLineSpacing = 8;
    else if (menuLineSpacing > 12)
      menuLineSpacing = 12;
  }
#else


  if (largeMenuEnabled) {
    menuTextSize = 18;
    menuLineSpacing = 6;
  }
#endif

  Fl::menu_linespacing(menuLineSpacing);
  mainMenuBar->textsize(menuTextSize);
  mainMenuBar->resize(mainMenuBar->x(), mainMenuBar->y(),
                      mainMenuBar->w(), getMenuBarHeight());

  const char *selectedPath =
      (largeMenuEnabled ? "Options/Display/Menu size/Large"
                        : "Options/Display/Menu size/Standard");
  const Fl_Menu_Item *selected = mainMenuBar->find_item(selectedPath);
  if (selected)
    const_cast<Fl_Menu_Item *>(selected)->setonly();

  mainMenuBar->redraw();
  if (mainWindow)
    mainWindow->redraw();
#endif
}

void Ep128EmuGUI::applyTapeREMDisplay()
{
  const bool show = tapeREMDisplayEnabled &&
                    typeid(vm) == typeid(Ep128::Ep128VM);
  Fl_Widget *widgets[] = { remCaptionDisplay, rem1StatusDisplay,
    rem1NumberDisplay, rem2StatusDisplay, rem2NumberDisplay };
  for (size_t i = 0; i < sizeof(widgets) / sizeof(widgets[0]); ++i) {
    if (show) widgets[i]->show();
    else widgets[i]->hide();
  }
  const Fl_Menu_Item *m = mainMenuBar->find_item(
      "Options/Display/Tape REM indicators");
  if (m) {
    if (show) const_cast<Fl_Menu_Item *>(m)->set();
    else const_cast<Fl_Menu_Item *>(m)->clear();
  }
  statusDisplayGroup->redraw();
  mainMenuBar->redraw();
}

void Ep128EmuGUI::applyRewindHistoryLimit()
{
  const bool wide = Ep128Emu::RewindHistoryBudget::wideHost();
  rewindHistoryLimitMiB = Ep128Emu::RewindHistoryBudget::normalizeMiB(
      rewindHistoryLimitMiB, wide);
  vmThread.setRewindHistoryLimit(
      Ep128Emu::RewindHistoryBudget::bytes(rewindHistoryLimitMiB, wide));
  vmThread.setRewindCaptureUserEnabled(rewindCaptureUserEnabled);
  const Fl_Menu_Item *captureItem = mainMenuBar->find_item(
      "Machine/Frame Navigation/Record frame history");
  if (captureItem) {
    if (rewindCaptureUserEnabled)
      const_cast<Fl_Menu_Item *>(captureItem)->set();
    else
      const_cast<Fl_Menu_Item *>(captureItem)->clear();
  }

  char path[96];
  std::snprintf(path, sizeof(path),
                "Machine/Frame Navigation/History size/%d MiB",
                rewindHistoryLimitMiB);
  const Fl_Menu_Item *selected = mainMenuBar->find_item(path);
  if (selected)
    const_cast<Fl_Menu_Item *>(selected)->setonly();
  if (mainMenuBar)
    mainMenuBar->redraw();
}

void Ep128EmuGUI::createMenus()
{
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  applyMenuSize();
#endif
#if defined(LINUX_FLTK_VERSION) && (LINUX_FLTK_VERSION >= 10302)
  {
    // work around broken auto-repeat on Linux
    Bool    supportedReturn = False;
    (void) XkbSetDetectableAutoRepeat(fl_display, True, &supportedReturn);
  }
#endif
  int     iconNum = (typeid(vm) == typeid(Ep128::Ep128VM) ?
                     0 : (typeid(vm) == typeid(ZX128::ZX128VM) ?
                          1 : (typeid(vm) == typeid(CPC464::CPC464VM) ?
                               2 : 3)));
  Ep128Emu::setWindowIcon(mainWindow, iconNum);
  Ep128Emu::setWindowIcon(diskConfigWindow->window, iconNum);
  Ep128Emu::setWindowIcon(displaySettingsWindow->window, iconNum);
  Ep128Emu::setWindowIcon(keyboardConfigWindow->window, iconNum);
  Ep128Emu::setWindowIcon(machineConfigWindow->window, iconNum);
  Ep128Emu::setWindowIcon(aboutWindow->window, 10);
  Ep128Emu::setWindowIcon(errorMessageWindow, 12);
  // hide configuration widgets that are not useful on the given machine
  // or emulator build
#ifdef ENABLE_SDEXT
  if (iconNum >= 1 && iconNum <= 2)     // Spectrum or CPC
#endif
  {
    machineConfigWindow->vmEnableSDExtValuator->hide();
    machineConfigWindow->vmEnableFileIOValuator->resize(30, 248, 250, 25);
    machineConfigWindow->sdExtROMFileNameValuator->hide();
    machineConfigWindow->sdExtROMFileNameButton->hide();
    machineConfigWindow->sdExtROMEjectButton->hide();
#ifndef ENABLE_SDEXT
    diskConfigWindow->ideConfigGroup->label("IDE");
    diskConfigWindow->sdCardImageGroup->hide();
#endif
  }
#ifdef ENABLE_SDEXT
  if (iconNum != 0) {
    machineConfigWindow->vmEnableSDRTCValuator->hide();
    machineConfigWindow->vmEnableSDExtValuator->resize(215, 248, 155, 25);
  }
#else
  machineConfigWindow->vmEnableSDRTCValuator->hide();
#endif
  if (iconNum != 0) {                   // not Enterprise
    machineConfigWindow->advancedConfigurationGroup->hide();
    machineConfigWindow->vmConfigurationTabs->remove(*machineConfigWindow->advancedConfigurationGroup);
    remCaptionDisplay->hide();
    rem1StatusDisplay->hide();
    rem1NumberDisplay->hide();
    rem2StatusDisplay->hide();
    rem2NumberDisplay->hide();
    machineConfigWindow->vmCPUFrequencyValuator->deactivate();
    machineConfigWindow->vmSoundClockFrequencyValuator->deactivate();
    machineConfigWindow->enableMemoryTimingValuator->hide();
  }
#ifdef ENABLE_RESID
  if (iconNum != 0 && iconNum != 3) {
#else
  {
#endif
    machineConfigWindow->sidConfigurationGroup->deactivate();
    machineConfigWindow->sidConfigurationGroup->hide();
    machineConfigWindow->vmConfigurationTabs->remove(
        *(machineConfigWindow->sidConfigurationGroup));
  }
  if (typeid(vm) != typeid(Ep128::Ep128VM)) {
    machineConfigWindow->cbmConfigurationGroup->hide();
    machineConfigWindow->vmConfigurationTabs->remove(*machineConfigWindow->cbmConfigurationGroup);
    diskConfigWindow->cbmDiskGroup->hide();
    diskConfigWindow->diskConfigTabs->remove(*diskConfigWindow->cbmDiskGroup);
  }
  mainMenuBar->add("File/Configuration/Load from ASCII file (" EP128EMU_ALT_KEY_TEXT "Q)",
                   (char *) 0, &menuCallback_File_LoadConfig, (void *) this);
  mainMenuBar->add("File/Configuration/Load from binary file (" EP128EMU_ALT_KEY_TEXT "L)",
                   (char *) 0, &menuCallback_File_LoadFile, (void *) this);
  mainMenuBar->add("File/Configuration/Save as ASCII file",
                   (char *) 0, &menuCallback_File_SaveConfig, (void *) this);
  mainMenuBar->add("File/Configuration/Save",
                   (char *) 0, &menuCallback_File_SaveMainCfg, (void *) this);
  mainMenuBar->add("File/Configuration/Revert",
                   (char *) 0, &menuCallback_File_RevertCfg, (void *) this);
#ifdef __APPLE__
  mainMenuBar->add("File/Configuration/Download missing system ROMs...",
                   (char *) 0, &ep128emuMenuMacROMDownload, (void *) this);
#endif
#ifdef WIN32
  mainMenuBar->add("File/Configuration/Download missing system ROMs...",
                   (char *) 0, &ep128emuMenuWindowsROMDownload, (void *) this);
#endif
  mainMenuBar->add("File/Save snapshot (" EP128EMU_ALT_KEY_TEXT "S)",
                   (char *) 0, &menuCallback_File_SaveSnapshot, (void *) this);
  mainMenuBar->add("File/Load snapshot (" EP128EMU_ALT_KEY_TEXT "L)",
                   (char *) 0, &menuCallback_File_LoadSnapshot, (void *) this);
  mainMenuBar->add("File/Recent/Disk images/(empty)", (char *) 0,
                   (Fl_Callback *) 0, (void *) this, FL_MENU_INACTIVE);
  mainMenuBar->add("File/Recent/Tape images/(empty)", (char *) 0,
                   (Fl_Callback *) 0, (void *) this, FL_MENU_INACTIVE);
  mainMenuBar->add("File/Recent/Snapshots/(empty)", (char *) 0,
                   (Fl_Callback *) 0, (void *) this, FL_MENU_INACTIVE);
  mainMenuBar->add("File/Recent/Configurations/(empty)", (char *) 0,
                   (Fl_Callback *) 0, (void *) this, FL_MENU_INACTIVE);
  mainMenuBar->add("File/Recent/Clear all", (char *) 0,
                   &menuCallback_RecentClearAll, (void *) this);
  mainMenuBar->add("File/Quick snapshot/Set file name",
                   (char *) 0, &menuCallback_File_QSFileName, (void *) this);
  mainMenuBar->add("File/Quick snapshot/Save",
                   (char *) 0, &menuCallback_File_QSSave, (void *) this);
  mainMenuBar->add("File/Quick snapshot/Load",
                   (char *) 0, &menuCallback_File_QSLoad, (void *) this);
  mainMenuBar->add("File/Record demo",
                   (char *) 0, &menuCallback_File_RecordDemo, (void *) this);
  if (typeid(vm) == typeid(Ep128::Ep128VM)) {
    mainMenuBar->add("File/Record demo series...",
                     (char *) 0, &menuCallback_File_RecordDemoSeries, (void *) this);
    mainMenuBar->add("File/Load demo series...",
                     (char *) 0, &menuCallback_File_LoadDemoSeries, (void *) this);
  }
  mainMenuBar->add("File/Stop demo (" EP128EMU_ALT_KEY_TEXT "K)",
                   (char *) 0, &menuCallback_File_StopDemo, (void *) this);
  mainMenuBar->add("File/Load demo (" EP128EMU_ALT_KEY_TEXT "L)",
                   (char *) 0, &menuCallback_File_LoadFile, (void *) this);
  mainMenuBar->add("File/Record audio/Start...",
                   (char *) 0, &menuCallback_File_RecordSound, (void *) this);
  mainMenuBar->add("File/Record audio/Stop",
                   (char *) 0, &menuCallback_File_StopSndRecord, (void *) this);
  mainMenuBar->add("File/Record video/Start...",
                   (char *) 0, &menuCallback_File_RecordVideo, (void *) this);
  mainMenuBar->add("File/Record video/Stop",
                   (char *) 0, &menuCallback_File_StopAVIRecord, (void *) this);
  mainMenuBar->add("File/Save screenshot (F12:auto)",
                   (char *) 0, &menuCallback_File_Screenshot, (void *) this);
  mainMenuBar->add("File/Save screenshot as...",
                   (char *) 0, &menuCallback_File_ScreenshotAs, (void *) this);
  mainMenuBar->add("File/Automatic screenshot folder/Choose...",
                   (char *) 0, &menuCallback_File_AutoScreenshotFolder,
                   (void *) this);
  mainMenuBar->add("File/Automatic screenshot folder/Use Pictures folder",
                   (char *) 0, &menuCallback_File_AutoScreenshotDefault,
                   (void *) this);
  mainMenuBar->add("File/Quit (Shift+F12)",
                   (char *) 0, &menuCallback_File_Quit, (void *) this);
  mainMenuBar->add("Machine/Speed/No limit",
                   (char *) 0, &menuCallback_Machine_FullSpeed, (void *) this);
  mainMenuBar->add("Machine/Speed/10% (" EP128EMU_ALT_KEY_TEXT "1)",
                   (char *) 0, &menuCallback_Machine_Speed_10, (void *) this);
  mainMenuBar->add("Machine/Speed/25% (" EP128EMU_ALT_KEY_TEXT "2)",
                   (char *) 0, &menuCallback_Machine_Speed_25, (void *) this);
  mainMenuBar->add("Machine/Speed/50% (" EP128EMU_ALT_KEY_TEXT "3)",
                   (char *) 0, &menuCallback_Machine_Speed_50, (void *) this);
  mainMenuBar->add("Machine/Speed/100% (" EP128EMU_ALT_KEY_TEXT "4, " EP128EMU_ALT_KEY_TEXT "E)",
                   (char *) 0, &menuCallback_Machine_Speed_100, (void *) this);
  mainMenuBar->add("Machine/Speed/200% (" EP128EMU_ALT_KEY_TEXT "5)",
                   (char *) 0, &menuCallback_Machine_Speed_200, (void *) this);
  mainMenuBar->add("Machine/Speed/400% (" EP128EMU_ALT_KEY_TEXT "6)",
                   (char *) 0, &menuCallback_Machine_Speed_400, (void *) this);

#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  mainMenuBar->add("Machine/Emulated machine/Enterprise",
                   (char *) 0, &menuCallback_Machine_RestartAsEP, (void *) this);
  mainMenuBar->add("Machine/Emulated machine/ZX Spectrum",
                   (char *) 0, &menuCallback_Machine_RestartAsZX, (void *) this);
  mainMenuBar->add("Machine/Emulated machine/Amstrad CPC",
                   (char *) 0, &menuCallback_Machine_RestartAsCPC, (void *) this);
  mainMenuBar->add("Machine/Emulated machine/Videoton TVC",
                   (char *) 0, &menuCallback_Machine_RestartAsTVC, (void *) this);
#endif
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  if (iconNum == 1) { // Spectrum ROM/controller selections only
    mainMenuBar->add("Machine/SpeccyDOS/SpeccyDOS 4.2 - WD1770 (bundled ROM)",
                     (char *) 0, &menuCallback_Machine_SpeccyDOSBundled1770, (void *) this);
    mainMenuBar->add("Machine/SpeccyDOS/SpeccyDOS 4.2 - WD1772 (bundled ROM)",
                     (char *) 0, &menuCallback_Machine_SpeccyDOSBundled1772, (void *) this);
    mainMenuBar->add("Machine/SpeccyDOS/Load external SpeccyDOS 4.x ROM...",
                     (char *) 0, &menuCallback_Machine_SpeccyDOSROM, (void *) this);
    mainMenuBar->add("Machine/SpeccyDOS/Magic button (NMI)",
                     (char *) 0, &menuCallback_Machine_DiskMagic, (void *) this);
    mainMenuBar->add("Machine/SpeccyDOS/Disable SpeccyDOS",
                     (char *) 0, &menuCallback_Machine_SpeccyDOSDisable, (void *) this);
    mainMenuBar->add("Machine/Beta Disk/Enable TR-DOS 5.03",
                     (char *) 0, &menuCallback_Machine_BetaDiskBundled503, (void *) this);
    mainMenuBar->add("Machine/Beta Disk/Enable TR-DOS 5.04T",
                     (char *) 0, &menuCallback_Machine_BetaDiskBundled504, (void *) this);
    mainMenuBar->add("Machine/Beta Disk/Enable TR-DOS 6.04",
                     (char *) 0, &menuCallback_Machine_BetaDiskBundled604, (void *) this);
    mainMenuBar->add("Machine/Beta Disk/Load external 16K TR-DOS ROM...",
                     (char *) 0, &menuCallback_Machine_BetaDiskROM, (void *) this);
    mainMenuBar->add("Machine/Beta Disk/Magic button (NMI)",
                     (char *) 0, &menuCallback_Machine_DiskMagic, (void *) this);
    mainMenuBar->add("Machine/Beta Disk/Disable Beta Disk",
                     (char *) 0, &menuCallback_Machine_BetaDiskDisable, (void *) this);
  }
#endif
  if (iconNum == 0) {
    mainMenuBar->add("Machine/CBM-MFT/Load CBM-MFT driver", (char *) 0, &menuCallback_CbmMftQuickLoad, this);
    mainMenuBar->add("Machine/Printer/Capture printer output",
                     (char *) 0, &menuCallback_Machine_PrinterCapture,
                     (void *) this, FL_MENU_TOGGLE);
    mainMenuBar->add("Machine/Printer/Output extension/Text (.txt)",
                     (char *) 0, &menuCallback_Machine_PrinterFormatText,
                     (void *) this, FL_MENU_RADIO);
    mainMenuBar->add("Machine/Printer/Output extension/RAW (.raw)",
                     (char *) 0, &menuCallback_Machine_PrinterFormatRaw,
                     (void *) this, FL_MENU_RADIO);
    mainMenuBar->add("Machine/Printer/Printer Preview",
                     (char *) 0, &menuCallback_Machine_PrinterPreview, (void *) this);
    mainMenuBar->add("Machine/Printer/Fast printing", (char *) 0, &menuCallback_Machine_PrinterFast, (void *) this, FL_MENU_TOGGLE);
    mainMenuBar->add("Machine/Printer/Save next BASIC listing to working directory",
                     (char *) 0, &menuCallback_Machine_PrinterAutoListing,
                     (void *) this);
    mainMenuBar->add("Machine/Printer/New file on next print",
                     (char *) 0, &menuCallback_Machine_PrinterNewFile,
                     (void *) this);
  }



#ifdef WIN32
  const int tapeOpenMenuShortcut = FL_ALT | 't';
#else
  const int tapeOpenMenuShortcut = 0;
#endif
  mainMenuBar->add("Machine/Tape/Select image file (" EP128EMU_ALT_KEY_TEXT "T)",
                   tapeOpenMenuShortcut,
                   &menuCallback_Machine_OpenTape, (void *) this);
  mainMenuBar->add("Machine/Tape/Force motor on",
                   (char *) 0, &menuCallback_Machine_TapeForce,
                   (void *) this, FL_MENU_TOGGLE);
  if (iconNum == 0) {
    mainMenuBar->add("Machine/Tape/Motor spin-up/0 ms (off)",
                     (char *) 0, &menuCallback_Machine_TapeSpin0,
                     (void *) this, FL_MENU_RADIO);
    mainMenuBar->add("Machine/Tape/Motor spin-up/500 ms",
                     (char *) 0, &menuCallback_Machine_TapeSpin500,
                     (void *) this, FL_MENU_RADIO);
    mainMenuBar->add("Machine/Tape/Motor spin-up/1000 ms",
                     (char *) 0, &menuCallback_Machine_TapeSpin1000,
                     (void *) this, FL_MENU_RADIO);
    mainMenuBar->add("Machine/Tape/Motor spin-up/1500 ms",
                     (char *) 0, &menuCallback_Machine_TapeSpin1500,
                     (void *) this, FL_MENU_RADIO);
  }
  mainMenuBar->add("Machine/Tape/Play (" EP128EMU_ALT_KEY_TEXT "P)",
                   (char *) 0, &menuCallback_Machine_TapePlay, (void *) this);
  mainMenuBar->add("Machine/Tape/Stop (" EP128EMU_ALT_KEY_TEXT "O)",
                   (char *) 0, &menuCallback_Machine_TapeStop, (void *) this);
  mainMenuBar->add("Machine/Tape/Record",
                   (char *) 0, &menuCallback_Machine_TapeRecord, (void *) this);
  mainMenuBar->add("Machine/Tape/Rewind/To beginning of tape (" EP128EMU_ALT_KEY_TEXT "R)",
                   (char *) 0, &menuCallback_Machine_TapeRewind, (void *) this);
  mainMenuBar->add("Machine/Tape/Rewind/To previous marker (" EP128EMU_ALT_KEY_TEXT ",)",
                   (char *) 0, &menuCallback_Machine_TapePrvCP, (void *) this);
  mainMenuBar->add("Machine/Tape/Rewind/By 10 seconds",
                   (char *) 0, &menuCallback_Machine_TapeBwd10s, (void *) this);
  mainMenuBar->add("Machine/Tape/Rewind/By 60 seconds",
                   (char *) 0, &menuCallback_Machine_TapeBwd60s, (void *) this);
  mainMenuBar->add("Machine/Tape/Fast forward/To next marker (" EP128EMU_ALT_KEY_TEXT ".)",
                   (char *) 0, &menuCallback_Machine_TapeNxtCP, (void *) this);
  mainMenuBar->add("Machine/Tape/Fast forward/By 10 seconds",
                   (char *) 0, &menuCallback_Machine_TapeFwd10s, (void *) this);
  mainMenuBar->add("Machine/Tape/Fast forward/By 60 seconds",
                   (char *) 0, &menuCallback_Machine_TapeFwd60s, (void *) this);
  mainMenuBar->add("Machine/Tape/Marker/Add",
                   (char *) 0, &menuCallback_Machine_AddCP, (void *) this);
  mainMenuBar->add("Machine/Tape/Marker/Delete nearest",
                   (char *) 0, &menuCallback_Machine_DeleteCP, (void *) this);
  mainMenuBar->add("Machine/Tape/Marker/Delete all",
                   (char *) 0, &menuCallback_Machine_DeleteCPs, (void *) this);
  mainMenuBar->add("Machine/Tape/Close",
                   (char *) 0, &menuCallback_Machine_TapeClose, (void *) this);
  mainMenuBar->add("Machine/Reset/Reset",
                   (char *) 0, &menuCallback_Machine_Reset, (void *) this);
  mainMenuBar->add("Machine/Reset/Force reset",
                   (char *) 0, &menuCallback_Machine_ColdReset, (void *) this);
  mainMenuBar->add("Machine/Reset/Reset clock frequencies",
                   (char *) 0, &menuCallback_Machine_ResetFreqs, (void *) this);
  mainMenuBar->add("Machine/Reset/Reset machine configuration (Shift+F11)",
                   (char *) 0, &menuCallback_Machine_ResetAll, (void *) this);
  mainMenuBar->add("Machine/Quick configuration/Load config 1 (PageDown)",
                   (char *) 0, &menuCallback_Machine_QuickCfgL1, (void *) this);
  mainMenuBar->add("Machine/Quick configuration/Load config 2 (PageUp)",
                   (char *) 0, &menuCallback_Machine_QuickCfgL2, (void *) this);
  mainMenuBar->add("Machine/Quick configuration/Save config 1",
                   (char *) 0, &menuCallback_Machine_QuickCfgS1, (void *) this);
  mainMenuBar->add("Machine/Quick configuration/Save config 2",
                   (char *) 0, &menuCallback_Machine_QuickCfgS2, (void *) this);
  if (typeid(vm) == typeid(ZX128::ZX128VM))
    mainMenuBar->add("Machine/NMI",
                     (char *) 0, &menuCallback_Machine_NMI, (void *) this);
  mainMenuBar->add("Machine/Toggle pause",
                   (char *) 0, &menuCallback_Machine_Pause, (void *) this);
  mainMenuBar->add("Machine/Frame Navigation/1 frame backward",
                   (char *) 0,
                   &menuCallback_Machine_PreviousFrame, (void *) this);
  mainMenuBar->add("Machine/Frame Navigation/1 frame forward",
                   (char *) 0,
                   &menuCallback_Machine_NextFrame, (void *) this);
  mainMenuBar->add("Machine/Frame Navigation/100 frames backward",
                   (char *) 0,
                   &menuCallback_Machine_Previous100, (void *) this);
  mainMenuBar->add("Machine/Frame Navigation/100 frames forward",
                   (char *) 0,
                   &menuCallback_Machine_Next100, (void *) this);
  mainMenuBar->add("Machine/Frame Navigation/Oldest frame",
                   (char *) 0,
                   &menuCallback_Machine_OldestFrame, (void *) this);
  mainMenuBar->add("Machine/Frame Navigation/Latest frame",
                   (char *) 0,
                   &menuCallback_Machine_LatestFrame, (void *) this);
  mainMenuBar->add("Machine/Frame Navigation/Record frame history",
                   (char *) 0,
                   &menuCallback_Machine_RewindCapture, (void *) this);
  {
    int n = mainMenuBar->find_index(
        "Machine/Frame Navigation/Record frame history");
    if (n >= 0)
      mainMenuBar->mode(n, FL_MENU_TOGGLE);
  }
  mainMenuBar->add("Machine/Frame Navigation/History size/16 MiB",
                   (char *) 0,
                   &menuCallback_Machine_RewindHistory16, (void *) this);
  mainMenuBar->add("Machine/Frame Navigation/History size/32 MiB",
                   (char *) 0,
                   &menuCallback_Machine_RewindHistory32, (void *) this);
  mainMenuBar->add("Machine/Frame Navigation/History size/64 MiB",
                   (char *) 0,
                   &menuCallback_Machine_RewindHistory64, (void *) this);
  if (Ep128Emu::RewindHistoryBudget::wideHost()) {
    mainMenuBar->add("Machine/Frame Navigation/History size/128 MiB",
                     (char *) 0,
                     &menuCallback_Machine_RewindHistory128, (void *) this);
    mainMenuBar->add("Machine/Frame Navigation/History size/256 MiB",
                     (char *) 0,
                     &menuCallback_Machine_RewindHistory256, (void *) this);
  }
  {
    const char *paths[] = {
      "Machine/Frame Navigation/History size/16 MiB",
      "Machine/Frame Navigation/History size/32 MiB",
      "Machine/Frame Navigation/History size/64 MiB",
      "Machine/Frame Navigation/History size/128 MiB",
      "Machine/Frame Navigation/History size/256 MiB"
    };
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
      int n = mainMenuBar->find_index(paths[i]);
      if (n >= 0)
        mainMenuBar->mode(n, FL_MENU_RADIO);
    }
    applyRewindHistoryLimit();
  }
  {
    int n = ep128emuFindMenuIndexByCallback(
        mainMenuBar, &menuCallback_Machine_NextFrame);
    if (n >= 0)
      const_cast<Fl_Menu_Item *>(mainMenuBar->menu() + n)->deactivate();
    n = ep128emuFindMenuIndexByCallback(
        mainMenuBar, &menuCallback_Machine_PreviousFrame);
    if (n >= 0)
      const_cast<Fl_Menu_Item *>(mainMenuBar->menu() + n)->deactivate();
    n = ep128emuFindMenuIndexByCallback(
        mainMenuBar, &menuCallback_Machine_Previous100);
    if (n >= 0)
      const_cast<Fl_Menu_Item *>(mainMenuBar->menu() + n)->deactivate();
    n = ep128emuFindMenuIndexByCallback(
        mainMenuBar, &menuCallback_Machine_Next100);
    if (n >= 0)
      const_cast<Fl_Menu_Item *>(mainMenuBar->menu() + n)->deactivate();
    n = ep128emuFindMenuIndexByCallback(
        mainMenuBar, &menuCallback_Machine_OldestFrame);
    if (n >= 0)
      const_cast<Fl_Menu_Item *>(mainMenuBar->menu() + n)->deactivate();
    n = ep128emuFindMenuIndexByCallback(
        mainMenuBar, &menuCallback_Machine_LatestFrame);
    if (n >= 0)
      const_cast<Fl_Menu_Item *>(mainMenuBar->menu() + n)->deactivate();
  }
#ifdef ENABLE_A02_2DFX
  // 2DFX belongs immediately above Machine/Configure, not under Options.
  if (iconNum == 0 || iconNum == 3) {
    mainMenuBar->add("Machine/2DFX/Enabled", FL_ALT | 'x',
                     &menuCallback_Machine_TwoDFX, (void *) this,
                     FL_MENU_TOGGLE);
    mainMenuBar->add("Machine/2DFX/1.1.4", 0,
                     &menuCallback_A02Model114, (void *) this, FL_MENU_RADIO);
    mainMenuBar->add("Machine/2DFX/1.2.2", 0,
                     &menuCallback_A02Model122, (void *) this, FL_MENU_RADIO);
    const int idx = mainMenuBar->find_index("Machine/2DFX/Enabled");
    if (idx >= 0 && a02Enabled)
      const_cast<Fl_Menu_Item *>(mainMenuBar->menu() + idx)->set();
  }
#endif
  mainMenuBar->add("Machine/Configure... (Shift+F10)",
                   (char *) 0, &menuCallback_Machine_Configure, (void *) this);
  mainMenuBar->add("Options/Display/Set size to 384x288",
                   (char *) 0, &menuCallback_Options_DpySize1, (void *) this);
  mainMenuBar->add("Options/Display/Set size to 768x576",
                   (char *) 0, &menuCallback_Options_DpySize2, (void *) this);
  mainMenuBar->add("Options/Display/Set size to 1152x864",
                   (char *) 0, &menuCallback_Options_DpySize3, (void *) this);
  mainMenuBar->add("Options/Display/Set size to Pixel Perfect",
                   (char *) 0, &menuCallback_Options_DpyPixelPerfect,
                   (void *) this);
  updatePixelPerfectMenuLabel(true);
  mainMenuBar->add("Options/Display/Cycle display mode",
                   (char *) 0, &menuCallback_Options_DpyMode, (void *) this);
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  mainMenuBar->add("Options/Display/Menu size/Standard",
                   (char *) 0, &menuCallback_Options_MenuSizeStandard,
                   (void *) this);
  mainMenuBar->add("Options/Display/Menu size/Large",
                   (char *) 0, &menuCallback_Options_MenuSizeLarge,
                   (void *) this);
  {
    int n = mainMenuBar->find_index("Options/Display/Menu size/Standard");
    if (n >= 0)
      mainMenuBar->mode(n, FL_MENU_RADIO);
    n = mainMenuBar->find_index("Options/Display/Menu size/Large");
    if (n >= 0)
      mainMenuBar->mode(n, FL_MENU_RADIO);
    applyMenuSize();
  }
#endif
  mainMenuBar->add("Options/Display/Configure... (Shift+F9)",
                   (char *) 0, &menuCallback_Options_DpyConfig, (void *) this);
  mainMenuBar->add("Options/Notifications/Show informational dialogs",
                   (char *) 0, &menuCallback_Options_InformationDialogs,
                   (void *) this, FL_MENU_TOGGLE);
  mainMenuBar->add("Options/Diagnostics/Enable diagnostic logging",
                   (char *) 0, &menuCallback_Options_DiagToggle,
                   (void *) this, FL_MENU_TOGGLE);
  mainMenuBar->add("Options/Diagnostics/Copy log file path",
                   (char *) 0, &menuCallback_Options_DiagPath,
                   (void *) this);
  if (iconNum == 0) {
    mainMenuBar->add("Options/Display/Tape REM indicators", (char *) 0,
                     &menuCallback_Options_TapeREMDisplay, (void *) this,
                     FL_MENU_TOGGLE | (tapeREMDisplayEnabled ? FL_MENU_VALUE : 0));
  }
  applyTapeREMDisplay();
  mainMenuBar->add("Options/Display/Runtime status display",
                   (char *) 0, &menuCallback_Options_RuntimeHUD, (void *) this);
  {
    int n = mainMenuBar->find_index("Options/Display/Runtime status display");
    if (n >= 0) {
      mainMenuBar->mode(n, FL_MENU_TOGGLE);
      if (runtimeHUDEnabled)
        const_cast<Fl_Menu_Item *>(mainMenuBar->menu() + n)->set();
    }
  }
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  if (iconNum == 0) {
    mainMenuBar->add("Options/Sound/Tape remote relay click",
                     (char *) 0, &menuCallback_Options_TapeRelayClick,
                     (void *) this, FL_MENU_TOGGLE);
  }
#endif
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  mainMenuBar->add("Options/Sound/Screenshot confirmation sound", (char *) 0,
                   &menuCallback_File_ScreenshotSound, (void *) this,
                   FL_MENU_TOGGLE | (screenshotSoundEnabled ? FL_MENU_VALUE : 0));
#endif
  if (iconNum==0)
    mainMenuBar->add("Options/Sound/Floppy step click (timed mode)",(char*)0,
                     &menuCallback_Options_FloppyStepSound,(void*)this,FL_MENU_TOGGLE);
  if (iconNum==0)
    mainMenuBar->add("Options/Sound/Printer sound (CBM-MFT and Epson)", (char *) 0,
                     &menuCallback_Options_CbmPrinterSound, (void *) this,
                     FL_MENU_TOGGLE);
  mainMenuBar->add("Options/Sound/Increase volume",
                   (char *) 0, &menuCallback_Options_SndIncVol, (void *) this);
  mainMenuBar->add("Options/Sound/Decrease volume",
                   (char *) 0, &menuCallback_Options_SndDecVol, (void *) this);




#ifdef WIN32
  const int soundConfigMenuShortcut = FL_ALT | 'u';
#else
  const int soundConfigMenuShortcut = 0;
#endif
  mainMenuBar->add("Options/Sound/Configure... (" EP128EMU_ALT_KEY_TEXT "U)",
                   soundConfigMenuShortcut,
                   &menuCallback_Options_SndConfig, (void *) this);
  if (iconNum != 1) {                   // not Spectrum
    mainMenuBar->add("Options/Disk/Remove floppy/Drive A", (char *) 0,
                     &menuCallback_Options_FloppyRmA, (void *) this);
    mainMenuBar->add("Options/Disk/Remove floppy/Drive B", (char *) 0,
                     &menuCallback_Options_FloppyRmB, (void *) this);
    mainMenuBar->add("Options/Disk/Remove floppy/Drive C", (char *) 0,
                     &menuCallback_Options_FloppyRmC, (void *) this);
    mainMenuBar->add("Options/Disk/Remove floppy/Drive D", (char *) 0,
                     &menuCallback_Options_FloppyRmD, (void *) this);
    mainMenuBar->add("Options/Disk/Remove floppy/All drives", (char *) 0,
                     &menuCallback_Options_FloppyRmv, (void *) this);
    mainMenuBar->add("Options/Disk/Replace floppy/Drive A", (char *) 0,
                     &menuCallback_Options_FloppyRpA, (void *) this);
    mainMenuBar->add("Options/Disk/Replace floppy/Drive B", (char *) 0,
                     &menuCallback_Options_FloppyRpB, (void *) this);
    mainMenuBar->add("Options/Disk/Replace floppy/Drive C", (char *) 0,
                     &menuCallback_Options_FloppyRpC, (void *) this);
    mainMenuBar->add("Options/Disk/Replace floppy/Drive D", (char *) 0,
                     &menuCallback_Options_FloppyRpD, (void *) this);
    mainMenuBar->add("Options/Disk/Replace floppy/All drives", (char *) 0,
                     &menuCallback_Options_FloppyRpl, (void *) this);
  }
  if(iconNum==0){
    mainMenuBar->add("Options/Disk/Head step timing/Fast (legacy)",(char*)0,
                     &menuCallback_Options_FloppyTimingFast,(void*)this,FL_MENU_RADIO);
    mainMenuBar->add("Options/Disk/Head step timing/WD1770",(char*)0,
                     &menuCallback_Options_FloppyTiming1770,(void*)this,FL_MENU_RADIO);
    mainMenuBar->add("Options/Disk/Head step timing/WD1772",(char*)0,
                     &menuCallback_Options_FloppyTiming1772,(void*)this,FL_MENU_RADIO);
  }
  // Keep the shared floppy activity panel for Spectrum too. Machine type
  // only controls which legacy disk menu actions are listed above.
  mainMenuBar->add("Options/Disk/Configure... (" EP128EMU_ALT_KEY_TEXT "D)", (char *) 0,
                   &menuCallback_Options_FloppyCfg, (void *) this);
  mainMenuBar->add("Options/Process priority/Idle",
                   (char *) 0, &menuCallback_Options_PPriority, (void *) this);
  mainMenuBar->add("Options/Process priority/Below normal",
                   (char *) 0, &menuCallback_Options_PPriority, (void *) this);
  mainMenuBar->add("Options/Process priority/Normal",
                   (char *) 0, &menuCallback_Options_PPriority, (void *) this);
  mainMenuBar->add("Options/Process priority/Above normal",
                   (char *) 0, &menuCallback_Options_PPriority, (void *) this);
  mainMenuBar->add("Options/Process priority/High",
                   (char *) 0, &menuCallback_Options_PPriority, (void *) this);
  mainMenuBar->add("Options/Keyboard map (" EP128EMU_ALT_KEY_TEXT "I)",
                   (char *) 0, &menuCallback_Options_KbdConfig, (void *) this);
  mainMenuBar->add("Options/Application shortcuts...",
                   (char *) 0, &menuCallback_Options_AppShortcuts,
                   (void *) this);
  mainMenuBar->add("Options/Set working directory (" EP128EMU_ALT_KEY_TEXT "F)",
                   (char *) 0, &menuCallback_Options_FileIODir, (void *) this);
  if (typeid(vm) == typeid(Ep128::Ep128VM)) {
    mainMenuBar->add("Options/Default device/FILE:", (char *) 0,
                     &menuCallback_Options_DefaultFILE, (void *) this);
    mainMenuBar->add("Options/Default device/DISK:", (char *) 0,
                     &menuCallback_Options_DefaultDISK, (void *) this);
  }
  mainMenuBar->add("Debug/Start debugger (" EP128EMU_ALT_KEY_TEXT "B)",
                   (char *) 0, &menuCallback_Debug_OpenDebugger, (void *) this);
  mainMenuBar->add("Debug/Enter POKE...", (char *) 0,
                   &menuCallback_Debug_EnterPoke, (void *) this);
  if(iconNum==0)
    mainMenuBar->add("Debug/1541 drive debugger...", (char*)0,
                     &menuCallback_Debug_Cbm1541, this);

#ifdef ENABLE_A02_2DFX
  // Host presentation diagnostics are not machine configuration.
  if (iconNum == 0 || iconNum == 3) {
    mainMenuBar->add(iconNum == 0 ? "Debug/2DFX/Show NICK video" : "Debug/2DFX/Show TVC video", 0,
                     &menuCallback_Machine_TwoDFXNative, (void *) this,
                     FL_MENU_TOGGLE | FL_MENU_VALUE);
    mainMenuBar->add("Debug/2DFX/Show Background 2DPT", 0,
                     &menuCallback_Machine_TwoDFXBack, (void *) this,
                     FL_MENU_TOGGLE | FL_MENU_VALUE);
    mainMenuBar->add("Debug/2DFX/Show Sprites", 0,
                     &menuCallback_Machine_TwoDFXSprites, (void *) this,
                     FL_MENU_TOGGLE | FL_MENU_VALUE);
    mainMenuBar->add("Debug/2DFX/Show Foreground 2DPT", 0,
                     &menuCallback_Machine_TwoDFXFront, (void *) this,
                     FL_MENU_TOGGLE | FL_MENU_VALUE);
    mainMenuBar->add("Debug/2DFX/Status LEDs...", 0,
                     &menuCallback_Machine_TwoDFXDebug, (void *) this);
  }
#endif
  mainMenuBar->add("Help/About",
                   (char *) 0, &menuCallback_Help_About, (void *) this);
  refreshApplicationShortcutMenus();
  // "File/Record video/Stop"
  getMenuItem(2).deactivate();
  // "Machine/Speed/No limit"
  mainMenuBar->mode(getMenuItemIndex(3), FL_MENU_TOGGLE);
  // "Options/Process priority/Idle"
  // "Options/Process priority/Below normal"
  // "Options/Process priority/Normal"
  // "Options/Process priority/Above normal"
  // "Options/Process priority/High"
  for (int i = 4; i <= 8; i++)
    mainMenuBar->mode(getMenuItemIndex(i), FL_MENU_RADIO);
#if !defined(WIN32) && !defined(__APPLE__)
  // TODO: implement process priority setting on other non-Windows platforms
  for (int i = 4; i <= 8; i++)
    getMenuItem(i).deactivate();
#endif
  updateMenu();
}

#ifdef WIN32
static void ep128emuWinDropDispatch(void *userData,const std::string& files)
{
  reinterpret_cast<Ep128EmuGUI *>(userData)->queueWindowsDroppedFiles(files);
}

void Ep128EmuGUI::queueWindowsDroppedFiles(const std::string& files)
{
  pendingDroppedFiles=files;
  Fl::remove_timeout(&droppedFileCallback,(void *)this);
  Fl::add_timeout(0.001,&droppedFileCallback,(void *)this);
}
#endif

void Ep128EmuGUI::run()
{
  std::string startupError;
  config.setErrorCallback(&errorMessageCallback, (void *) this);
  // set initial window size from saved configuration
  flDisplay->setFLTKEventCallback(&handleFLTKEvent, (void *) this);
  mainWindow->resizable((Fl_Widget *) 0);
  emulatorWindow->color(47, 47);
  resizeWindow(config.display.width, config.display.height);
  updateDisplay_windowTitle();
  // create menu bar
  createMenus();
  // load GUI configuration before showing the main window, so a saved
  // desktop position can be restored without a visible jump from (0, 0).
  try {
    Ep128Emu::File  f("gui_cfg.dat", true);
    try {
      guiConfig.registerChunkType(f);
      f.processAllChunks();
    }
    catch (std::exception& e) {
      startupError = e.what();
      c09RememberedMedia.clear(); // reject partially loaded media records
      cbmMftProfileEnabled = false; // never attach from a partially read profile
      cbmMftPrinterEnabled = false;
      cbmPrinterSoundEnabled = false;
    }
  }
  catch (...) {
  }
  // Older profiles shared audio and video output history.
  if (videoFileDirectory.empty())
    videoFileDirectory = soundFileDirectory.empty() ? "." : soundFileDirectory;
#ifdef WIN32


  if (screenshotDirectory.empty() || screenshotDirectory == ".") {
    const wchar_t *home = _wgetenv(L"USERPROFILE");
    if (home && *home) {
      std::wstring pictures(home);
      pictures += L"\\Pictures";
      DWORD attributes = GetFileAttributesW(pictures.c_str());
      const bool valid = (attributes != INVALID_FILE_ATTRIBUTES &&
                          (attributes & FILE_ATTRIBUTE_DIRECTORY));
      screenshotDirectory = ep128emuFFUTF8(valid ? pictures : std::wstring(home));
    }
  }
#else
  // Finder starts applications with a launch-dependent working directory.
  // Migrate the legacy "." screenshot default to a writable user location.
  if (screenshotDirectory.empty() || screenshotDirectory == ".") {
    const char *home = std::getenv("HOME");
    if (home && home[0]) {
      std::string pictures = std::string(home) + "/Pictures";
      struct stat st;
      screenshotDirectory = (::stat(pictures.c_str(), &st) == 0 &&
                             S_ISDIR(st.st_mode) ? pictures : std::string(home));
    }
  }
#endif
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  // Apply the persisted menu-size choice before the main window is shown.
  applyMenuSize();
#endif
  if (cbmPrinterSoundEnabled && typeid(vm)==typeid(Ep128::Ep128VM))
    cbmPrinterSoundEnabled=prepareCbmPrinterAudio();
#ifdef ENABLE_A02_2DFX
  // The VM is initially paused, but its hardware constructor attaches the
  // card. Apply the loaded preference before any window or GUI callback
  // can synchronize the old attachment back into the saved setting.
  // Fresh profiles retain the constructor's GUI OFF default.
  if (vmThread.lock(0x7FFFFFFF) != 0)
    throw Ep128Emu::Exception("Cannot lock VM for initial 2DFX configuration");
  try {
    a02Enabled = a02ProfileEnabled;
    // A restored card owns its model, attachment and resource RAM.
    // Legacy demos also keep their protected bus without a card chunk.
    if (typeid(vm) == typeid(Ep128::Ep128VM)) {
      Ep128::Ep128VM& ep = static_cast<Ep128::Ep128VM&>(vm);
      a02StartupDemoOverride = ep.getIsPlayingDemo();
      if (a02StartupDemoOverride || ep.hasA02SnapshotState()) {
        a02Enabled = ep.getA02Enabled();
        a02Model122 = ep.getA02Model122();
      } else {
        a02Model122 = a02Profile122;
        ep.setA02Model122(a02Model122);
        ep.setA02Enabled(a02Enabled);
      }
    }
    else if (typeid(vm) == typeid(TVC64::TVC64VM)) {
      TVC64::TVC64VM& tvc = static_cast<TVC64::TVC64VM&>(vm);
      a02StartupDemoOverride = tvc.getIsPlayingDemo();
      if (a02StartupDemoOverride || tvc.getA02SnapshotStatePresent()) {
        a02Enabled = tvc.getA02Enabled();
        a02Model122 = tvc.getA02Model122();
      }
      else {
        a02Model122 = a02Profile122;
        tvc.setA02Model122(a02Model122);
        if(tvc.getTVC256Enabled())a02Enabled=false;
        tvc.setA02Enabled(a02Enabled);
      }
    }
  }
  catch (...) {
    vmThread.unlock();
    throw;
  }
  vmThread.unlock();
#endif
  cbmMftEnabled = cbmMftProfileEnabled;
  if (typeid(vm) == typeid(Ep128::Ep128VM) && cbmMftEnabled &&
      vm.getIsPlayingDemo()) {
    // The IEC bus cannot coexist with playback; do not change the profile.
    cbmMftEnabled = false;
  }
  if (typeid(vm) == typeid(Ep128::Ep128VM) && cbmMftEnabled) {
    try { applyCbmMftEnabled(true); }
    catch (const std::exception& e) {
      cbmMftEnabled = cbmMftProfileEnabled = false;
      if (!startupError.empty()) startupError += "\n\n";
      startupError += std::string("CBM-MFT: ") + e.what();
    }
  }
  // Legacy builds silently opted users into printer interception. Ignore
  // their saved TRUE until explicitly enabled under the new opt-in policy.
  if (printerCaptureOptInVersion < 1) {
    printerCaptureEnabled = false;
    printerCaptureOptInVersion = 1;
  }
  // Turn on the persisted log only after loading the existing GUI profile.
  // The pre-VM OpenGL probe has been kept in memory for this moment.
  if (!Ep128EmuDiagnostic::configure(diagnosticLoggingEnabled)) {
    diagnosticLoggingEnabled = false;
    if (startupError.empty())
      startupError = "Cannot write diagnostic log in user profile.";
  }
  if (diagnosticLoggingEnabled) {
    Ep128EmuDiagnostic::event("APP","ep128emu " EP128EMU_CUSTOM_VERSION);
    Ep128EmuDiagnostic::event("MACHINE",ep128emuMachineShortName(vm));
  }
  updateMenu();
  // Apply persisted display and rewind preferences.
  applyTapeREMDisplay();
  applyRewindHistoryLimit();
  if (printerOutputFormat < 0 || printerOutputFormat > 2)
    printerOutputFormat = 0;
#ifdef WIN32



  if (printerOutputDirectory.empty() || printerOutputDirectory == ".") {
    const wchar_t *home = _wgetenv(L"USERPROFILE");
    if (home && *home) {
      std::wstring documents(home);
      documents += L"\\Documents";
      DWORD attrs = GetFileAttributesW(documents.c_str());
      const bool exists = (attrs != INVALID_FILE_ATTRIBUTES &&
                           (attrs & FILE_ATTRIBUTE_DIRECTORY));
      printerOutputDirectory = ep128emuFFUTF8(
          exists ? documents : std::wstring(home));
    }
  }
#endif
  if(floppyStepTimingModel<0||floppyStepTimingModel>2)floppyStepTimingModel=0;
  if (tapeMotorSpinUpDelayMs != 0 && tapeMotorSpinUpDelayMs != 500 &&
      tapeMotorSpinUpDelayMs != 1000 && tapeMotorSpinUpDelayMs != 1500)
    tapeMotorSpinUpDelayMs = 1000;
  {
    // Historical default migrations. Always migrate only an exact known
    // built-in pair so a user-customized mapping is never overwritten.
    if (appShortcutStrings[EP_SC_PREVIOUS_FRAME] == "Option+Shift+N" &&
        appShortcutStrings[EP_SC_NEXT_FRAME] == "Option+N") {
      appShortcutStrings[EP_SC_PREVIOUS_FRAME] = "Comma";
      appShortcutStrings[EP_SC_NEXT_FRAME] = "Period";
    }


    if (appShortcutStrings[EP_SC_PREVIOUS_FRAME] == "Comma" &&
        appShortcutStrings[EP_SC_NEXT_FRAME] == "Period") {
      appShortcutStrings[EP_SC_PREVIOUS_FRAME] = "Left";
      appShortcutStrings[EP_SC_NEXT_FRAME] = "Right";
    }

    std::string values[EP_SC_COUNT];
    for (int i = 0; i < EP_SC_COUNT; i++)
      values[i] = appShortcutStrings[i];
    std::string shortcutError;
    // Keep old custom bindings if either newly added default collides.
    const char *nmiDefaults[] = { "Ctrl+Shift+N", "Ctrl+Alt+N", "Ctrl+Shift+F8", "Ctrl+Shift+F7" };
    const char *spriteDefaults[] = { "Ctrl+Shift+X", "Ctrl+Alt+X", "Ctrl+Shift+F6", "Ctrl+Shift+F5" };
    const bool nmiDefault = values[EP_SC_ZX_NMI] == ep128emuAppShortcutDefault(EP_SC_ZX_NMI);
    const bool spriteDefault = values[EP_SC_2DFX_SPRITES] == ep128emuAppShortcutDefault(EP_SC_2DFX_SPRITES);
    bool shortcutOK = false;
    for (size_t n = 0; n < (nmiDefault ? 4U : 1U) && !shortcutOK; ++n) {
      if (nmiDefault) values[EP_SC_ZX_NMI] = nmiDefaults[n];
      for (size_t x = 0; x < (spriteDefault ? 4U : 1U); ++x) {
        if (spriteDefault) values[EP_SC_2DFX_SPRITES] = spriteDefaults[x];
        if (setApplicationShortcuts(values, shortcutError)) { shortcutOK = true; break; }
      }
    }
    if (!setApplicationShortcuts(values, shortcutError)) {
      resetApplicationShortcuts();
      if (!startupError.empty())
        startupError += "\n\n";
      startupError += "Invalid saved application shortcut settings; defaults restored.\n";
      startupError += shortcutError;
    }
  }
  refreshRecentMenus();
#ifdef __APPLE__
  if (pixelPerfectEnabled && emulatorWindow->as_gl_window())
    Fl::use_high_res_GL(1);
#endif
  updateMenu();
  {
    const Fl_Menu_Item *m =
        mainMenuBar->find_item("Options/Display/Runtime status display");
    if (m) {
      Fl_Menu_Item *mm = const_cast<Fl_Menu_Item *>(m);
      if (runtimeHUDEnabled)
        mm->set();
      else
        mm->clear();
    }
  }
  updateDisplay_windowTitle();
  restoreMainWindowPosition();
  // Native window-close must take the same SDD durability path as File/Quit.
  // Without a callback FLTK hides mainWindow immediately, bypassing it.
  mainWindow->callback(&menuCallback_File_Quit, (void *) this);
#ifdef ENABLE_A02_2DFX
  if ((typeid(vm) == typeid(Ep128::Ep128VM) ||
       typeid(vm) == typeid(TVC64::TVC64VM)) && !a02LogoStatus) {
    static Fl_Pixmap logoPixmap(ep128emuA02LogoXPM);
    statusDisplayGroup->begin();
    a02LogoStatus = new Fl_Box(statusDisplayGroup->x() + 148,
                               statusDisplayGroup->y() + 5, 52, 20);
    a02LogoStatus->image(&logoPixmap);
    a02LogoStatus->tooltip("2DFX expansion (Machine/2DFX/Enabled)");
    a02PowerLED = new Fl_Box(0, 0, 11, 11);
    a02PowerLED->box(FL_OVAL_BOX);
    a02PowerLED->tooltip(
        "2DFX engine: green after OUT F8h,50h / F9h,01h or FFh;"
        " off after F9h,00h or machine RESET");
    statusDisplayGroup->end();
    updateRecordingStatusDisplay();
  }
#endif
#ifdef WIN32
  const int windowsMachineIcon =
      (typeid(vm) == typeid(Ep128::Ep128VM) ? 0 :
       (typeid(vm) == typeid(ZX128::ZX128VM) ? 1 :
        (typeid(vm) == typeid(CPC464::CPC464VM) ? 2 : 3)));
  // Must precede showing the first window: FLTK settings windows have no
  // per-window AppUserModelID, and otherwise split into a second taskbar
  // group when the main HWND receives its machine-specific identity.
  (void) Ep128EmuWinTaskbar::setProcessMachineIdentity(windowsMachineIcon);
#endif
  mainWindow->show();
#ifdef WIN32
  // Keep the accepted EP/ZX/CPC/TVC pinned-taskbar and Alt-Tab icon behavior.
  Ep128Emu::setWindowsTaskbarMachineIcon(mainWindow, windowsMachineIcon);
#endif
#ifdef __APPLE__
  // The machine-specific FLTK window icons are already configured above.
  // Set the macOS Dock icon once Cocoa has created the actual main window.
  ep128emuSetMacOSMachineDockIcon(
      typeid(vm) == typeid(Ep128::Ep128VM) ? 0 :
      (typeid(vm) == typeid(ZX128::ZX128VM) ? 1 :
       (typeid(vm) == typeid(CPC464::CPC464VM) ? 2 : 3)));
  ep128emuSetMacOSTitlebarStatus(mainWindow, "FPS  --.-", runtimeHUDEnabled);
#endif
  emulatorWindow->show();
#ifdef WIN32


  (void) Ep128EmuWinDrop::attach(
      reinterpret_cast<void *>(fl_xid(mainWindow)),
      reinterpret_cast<void *>(fl_xid(emulatorWindow)),
      &ep128emuWinDropDispatch,(void *)this);
#endif
  updatePixelPerfectMenuLabel(true);
  if (pixelPerfectEnabled) {
    // High-resolution GL was selected before the initial show() above.
    // Do not immediately hide/show the just-created Cocoa GL child: on an
    // external non-Retina 4K display pixels_per_unit() legitimately remains
    // 1.0, which previously looked like a failed high-res switch and could
    // crash FLTK while recreating the startup GL context.
    applyPixelPerfectDisplayState(false);
  }
  vmThread.lock(0x7FFFFFFF);
  vmThread.setUserData((void *) this);
  vmThread.setErrorCallback(&errorMessageCallback);
  vmThread.setProcessCallback(&pollJoystickInput);
  vm.setFileNameCallback(&fileNameCallback, (void *) this);
  vm.setBreakPointCallback(&Ep128EmuGUI_DebugWindow::breakPointCallback,
                           (void *) debugWindow);
  // Protected by the already-held VMThread lock. Enterprise only.
  if (typeid(vm) == typeid(Ep128::Ep128VM)) {
    Ep128::Ep128VM& ep = static_cast<Ep128::Ep128VM&>(vm);
    ep.setBasicHostCommandsEnabled(basicHostCommandsEnabled);
    issue7ClockEnabled = ep.applyIssue7ClockProfile(issue7ClockProfileEnabled);
    turboExdosEnabled = ep.applyTurboExdosProfile(turboExdosProfileEnabled);
    updateMenu();
    ep.setTapeMotorSpinUpDelayMs(getEffectiveTapeMotorSpinUpDelayMs());
    // 100 ms acoustic gate: real manual REM gap measured 29-32 ms, while
    // actual long motor pauses exceed 800 ms. Never delay raw motor OFF.
    // Sound-only debounce is independent of machine speed. The GUI already
    // suppresses relay playback when not at 100%; bypassing this filter at
    // other speeds could leave a stale zero-delay setting at the first header.
    ep.setTapeRelayReleaseDelayMs(100U);
    ep.setPrinterCaptureEnabled(printerCaptureEnabled);
    if(!ep.setFloppyStepTimingModel(unsigned(floppyStepTimingModel)))
      floppyStepTimingModel=int(ep.getFloppyStepTimingModel());
    applyFloppyStepSoundLocked();
    applyTapeRelaySoundLocked();
  }
  applyEmulatorConfiguration();
  vmThread.unlock();
  // run emulation
  vmThread.pause(false);
  if(typeid(vm)==typeid(Ep128::Ep128VM))
    Fl::add_timeout(0.025,&cbmPrinterServiceTimeout,(void*)this);
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  // After a machine switch the new FLTK/GL display exists but may not own
  // keyboard focus. This also affects the first Alt combination on Windows.
  // Restore the focus once on startup, not repeatedly (dialogs must retain
  // their own focus when deliberately opened).
#ifdef WIN32
  // Separate Win32 foreground ownership from FLTK widget focus. On a
  // user-initiated restart, the old process grants this new process
  // foreground activation rights before exiting.
  HWND topLevel = (HWND) fl_xid(mainWindow);
  if (topLevel && GetForegroundWindow() != topLevel)
    (void) SetForegroundWindow(topLevel);
#endif
  emulatorWindow->take_focus();
#endif
  // Never enter the modal error/updateDisplay loop before the OpenGL child
  // window has been shown and initialized. Startup configuration validation
  // can legitimately fail (for example after shortcut migration), and the
  // old early errorMessage() path could ask FLTK to create a Cocoa GL context
  // before the window was ready.
  if (!startupError.empty())
    errorMessage(startupError.c_str());
  do {
    updateDisplay();
  } while (mainWindow->shown() && !exitFlag);
  Fl::remove_timeout(&cbmPrinterServiceTimeout,(void*)this);
  updateCbmPrinterAudio(false);
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  // Cancel the GUI-owned timer and restore the original floppy controls
  // before the emulator window and per-machine resources are destroyed.
  c09DiskPanelClose_(false);
#endif
#ifdef WIN32
  Ep128EmuWinDrop::detach();
#endif
  if ((displayMode & 2) == 0) {
    mainWindowPositionX = mainWindow->x();
    mainWindowPositionY = mainWindow->y();
  }
  // close windows and stop emulation thread
  shutdownCbm1541Debugger();
  browseFileWindowShowFlag = false;
  windowToShow = (Fl_Window *) 0;
  if (errorMessageWindow->shown())
    errorMessageWindow->hide();
  debugWindowShowFlag = false;
  if (debugWindow->shown())
    debugWindow->hide();
  if (debugWindowOpenFlag) {
    debugWindowOpenFlag = false;
    unlockVMThread();
  }
  updateDisplay();
  Fl::unlock();
  vmThread.quit(true);
  Fl::lock();
  captureRememberedZXMedia(); // final sync after worker join, before config save
#if defined(WIN32) && defined(EP128EMU_WINPERF_PROFILE)
  if (diagnosticLoggingEnabled) {
    const Ep128Emu::AudioOutput_PortAudio *pa =
        dynamic_cast<const Ep128Emu::AudioOutput_PortAudio *>(&audioOutput);
    if (pa) {
      for (unsigned i=0; i<4; i++) {
        const std::string summary=pa->getWinPerfSummary(i);
        if (!summary.empty())
          Ep128EmuDiagnostic::event("WINPERF_AUDIO",summary.c_str());
      }
    }
  }
#endif
  if (mainWindow->shown())
    mainWindow->hide();
  updateDisplay();
  if (errorFlag)
    errorMessage("exiting due to a fatal error");
  // if still recording a demo, stop now, and write file
  try {
    vm.stopDemo();
  }
  catch (std::exception& e) {
    errorMessage(e.what());
  }
  closeDemoFile(false);
  Fl::remove_timeout(&archiveAutoRunCallback, (void *) this);
  Fl::remove_timeout(&screenshotNoticeTimeout, (void *) this);
  try {
    restoreArchiveAutoRunSpeed();
  }
  catch (std::exception& e) {
    errorMessage(e.what());
  }
  Ep128EmuArchiveDrop::removeTemporaryDirectory(archiveTemporaryDirectory);
  archiveTemporaryDirectory.clear();
  Ep128EmuDiagnostic::event("APP","Emulator session ended");
  // save GUI configuration
  try {
    Ep128Emu::File  f;
    guiConfig.saveState(f);
    f.writeFile("gui_cfg.dat", true);
  }
  catch (std::exception& e) {
    errorMessage(e.what());
  }
}

void Ep128EmuGUI::restoreMainWindowPosition()
{
  int xPos = mainWindowPositionX;
  int yPos = mainWindowPositionY;
  int screenX = 0;
  int screenY = 0;
  int screenW = 0;
  int screenH = 0;

  if (xPos <= -32000 || yPos <= -32000) {
    Fl::screen_work_area(screenX, screenY, screenW, screenH);
    xPos = screenX + ((screenW - mainWindow->w()) >> 1);
    yPos = screenY + ((screenH - mainWindow->h()) >> 1);
  }
  else {
    int screenNum = Fl::screen_num(xPos, yPos,
                                   mainWindow->w(), mainWindow->h());
    if (screenNum < 0)
      screenNum = 0;
    Fl::screen_work_area(screenX, screenY, screenW, screenH, screenNum);
  }

  if (mainWindow->w() <= screenW) {
    if (xPos < screenX)
      xPos = screenX;
    if ((xPos + mainWindow->w()) > (screenX + screenW))
      xPos = screenX + screenW - mainWindow->w();
  }
  else
    xPos = screenX;
  if (mainWindow->h() <= screenH) {
    if (yPos < screenY)
      yPos = screenY;
    if ((yPos + mainWindow->h()) > (screenY + screenH))
      yPos = screenY + screenH - mainWindow->h();
  }
  else
    yPos = screenY;

  mainWindowPositionX = xPos;
  mainWindowPositionY = yPos;
  mainWindow->position(xPos, yPos);
}

void Ep128EmuGUI::positionAuxiliaryWindow(Fl_Window *w)
{
  if (w == (Fl_Window *) 0)
    return;
  int screenNum = Fl::screen_num(mainWindow->x(), mainWindow->y(),
                                 mainWindow->w(), mainWindow->h());
  if (screenNum < 0)
    screenNum = 0;
  int screenX = 0;
  int screenY = 0;
  int screenW = 0;
  int screenH = 0;
  Fl::screen_work_area(screenX, screenY, screenW, screenH, screenNum);

  const int auxiliaryWindowGap = 12;
  int xPos = mainWindow->x() - w->w() - auxiliaryWindowGap;
  int yPos = mainWindow->y() + ((mainWindow->h() - w->h()) >> 1);

  if (w->w() <= screenW) {
    // Prefer the left side of the emulator. If that would place the
    // auxiliary window outside the visible work area, use the right side
    // when possible; only then fall back to clamping at the screen edge.
    if (xPos < screenX) {
      int rightPos = mainWindow->x() + mainWindow->w() + auxiliaryWindowGap;
      if ((rightPos + w->w()) <= (screenX + screenW))
        xPos = rightPos;
      else
        xPos = screenX;
    }
    if ((xPos + w->w()) > (screenX + screenW))
      xPos = screenX + screenW - w->w();
  }
  else
    xPos = screenX;
  if (w->h() <= screenH) {
    if (yPos < screenY)
      yPos = screenY;
    if ((yPos + w->h()) > (screenY + screenH))
      yPos = screenY + screenH - w->h();
  }
  else
    yPos = screenY;
  w->position(xPos, yPos);
}

void Ep128EmuGUI::resizeWindow(int w, int h)
{
  if ((displayMode & 2) == 0) {
    config.display.width = w;
    config.display.height = h;
    if ((displayMode & 1) == 0)
      h += (w >= 745 ? 30 : 60);
#ifdef __APPLE__
    ep128emuResizeMacOSWindowExact(mainWindow, mainWindow->x(), mainWindow->y(),
                                   w, h);
#else
    mainWindow->resize(mainWindow->x(), mainWindow->y(), w, h);
#endif
    if ((displayMode & 1) == 0)
      mainWindow->size_range(384, 348,
                             (pixelPerfectEnabled ? 6144 : 1536),
                             (pixelPerfectEnabled ? 4668 : 1182));
    else
      mainWindow->size_range(384, 288,
                             (pixelPerfectEnabled ? 6144 : 1536),
                             (pixelPerfectEnabled ? 4608 : 1152));
  }
  mainWindow->cursor(!(displayMode & 1) ? FL_CURSOR_DEFAULT : FL_CURSOR_NONE);
}

void Ep128EmuGUI::sendMouseEvent(bool enableButtons, bool mouseWheelEvent)
{
  int xPos = Fl::event_x() - mouseXOffset;
  int yPos = Fl::event_y() - mouseYOffset;
  int contentW = emulatorWindow->w() - (mouseXOffset << 1);
  int contentH = emulatorWindow->h() - (mouseYOffset << 1);
  if (!pixelPerfectEnabled) {
    contentW = emulatorWindow->w();
    contentH = emulatorWindow->h();
  }
  uint8_t edgeFlags = (xPos < (contentW - mouseXMin) ? 0x00 : 0x08)
                      | (xPos >= mouseXMin ? 0x00 : 0x04)
                      | (yPos < (contentH - mouseYMin) ? 0x00 : 0x02)
                      | (yPos >= mouseYMin ? 0x00 : 0x01);
  xPos = int(float(xPos) * mouseXScale + 0.5f);
  yPos = int(float(yPos) * mouseYScale + 0.5f);
  uint8_t buttonState = 0x00;
  uint8_t mouseWheelEvents = 0x00;
  if (enableButtons) {
    int     tmp = Fl::event_buttons();
    if (tmp & FL_BUTTONS) {
      buttonState = ((tmp & FL_BUTTON(FL_LEFT_MOUSE)) ? 0x01 : 0x00)
                    | ((tmp & FL_BUTTON(FL_RIGHT_MOUSE)) ? 0x02 : 0x00)
                    | ((tmp & FL_BUTTON(FL_MIDDLE_MOUSE)) ? 0x04 : 0x00)
                    | ((tmp & FL_BUTTON(4)) ? 0x08 : 0x00)
                    | ((tmp & FL_BUTTON(5)) ? 0x10 : 0x00);
    }
  }
  if (mouseWheelEvent) {
    int     dX = Fl::event_dx();
    int     dY = Fl::event_dy();
    if (dY < 0)
      mouseWheelEvents = mouseWheelEvents | 0x01;
    else if (dY > 0)
      mouseWheelEvents = mouseWheelEvents | 0x02;
    if (dX < 0)
      mouseWheelEvents = mouseWheelEvents | 0x04;
    else if (dX > 0)
      mouseWheelEvents = mouseWheelEvents | 0x08;
  }
  int     dX =
      (EP128EMU_EXPECT(prvMouseXPos != -32768) ? (prvMouseXPos - xPos) : 0);
  int     dY =
      (EP128EMU_EXPECT(prvMouseYPos != -32768) ? (prvMouseYPos - yPos) : 0);
  prvMouseXPos = xPos;
  prvMouseYPos = yPos;
  if (edgeFlags) {
    // if the pointer is near the edges of the emulator window:
#if defined(__linux) || defined(__linux__) || defined(WIN32)
    if (displayMode == 3 && Fl::focus() == emulatorWindow) {
      // in full screen mode with no menu bar, if the emulator window has the
      // focus, then warp the pointer to the center of the screen
      prvMouseXPos = -32768;
      prvMouseYPos = -32768;
#  ifdef WIN32
      SetCursorPos(emulatorWindow->w() >> 1, emulatorWindow->h() >> 1);
#  else
      XWarpPointer(fl_display, None, fl_xid(emulatorWindow), 0, 0, 0, 0,
                   emulatorWindow->w() >> 1, emulatorWindow->h() >> 1);
      XSync(fl_display, False);
#  endif
      prvMouseXPos = -32768;
      prvMouseYPos = -32768;
    }
    else
#endif
    {
      // otherwise, simulate fast motion towards the edges
      if ((edgeFlags & 0x04) && dX < 16)
        dX = 16;
      else if ((edgeFlags & 0x08) && dX > -16)
        dX = -16;
      if ((edgeFlags & 0x01) && dY < 16)
        dY = 16;
      else if ((edgeFlags & 0x02) && dY > -16)
        dY = -16;
    }
  }
  if ((dX | dY | int(mouseWheelEvents)) == 0 &&
      buttonState == prvMouseButtonState) {
    return;
  }
  dX = (dX > -128 ? (dX < 127 ? dX : 127) : -128);
  dY = (dY > -128 ? (dY < 127 ? dY : 127) : -128);
  prvMouseButtonState = buttonState;
  vmThread.setMouseState(int8_t(dX), int8_t(dY), buttonState, mouseWheelEvents);
}

// FLTK's pulldown grabs input and can consume the guest's pending key-up
// without delivering FL_UNFOCUS. Release guest ownership before tracking
// starts, not only after a menu item is selected (Escape also closes it).
int Ep128EmuMenuBar::handle(int event)
{
  bool tracking = false;
  if (menu() && menu()->text) {
    tracking = (event == FL_PUSH);
    if (event == FL_SHORTCUT && visible_r()) {
      const Fl_Menu_Item *item = menu()->find_shortcut(0, true);
      tracking = (item && item->submenu());
    }
  }
  if (!tracking || !parent() || !parent()->user_data())
    return Fl_Menu_Bar::handle(event);
  Fl_Widget_Tracker tracker(this);
  Ep128EmuGUI::handleFLTKEvent(parent()->user_data(), FL_UNFOCUS);
  if (tracker.deleted()) return 1;
  const int result = Fl_Menu_Bar::handle(event);
  // Menu navigation can also consume a cancelled F-key's release. Reuse
  // the existing focus-return reconciliation after tracking, including ESC.
  // The chosen callback is allowed to destroy this widget.
  if (!tracker.deleted() && parent() && parent()->user_data())
    Ep128EmuGUI::handleFLTKEvent(parent()->user_data(), FL_FOCUS);
  return result;
}
typedef char Ep128EmuMenuBarSameSize[
    sizeof(Ep128EmuMenuBar) == sizeof(Fl_Menu_Bar) ? 1 : -1];

bool Ep128EmuGUI::isGuestAltKey(int key)
{
  // X11 commonly reports ISO_Level3_Shift (0xFE03) instead of Alt_R.
  return ((key == FL_Alt_R || key == 0xFE03) &&
          typeid(vm) == typeid(Ep128::Ep128VM) &&
          config.convertKeyCode(key) == 0x3F);
}

bool Ep128EmuGUI::guestAltChord()
{
  // Ownership covers backends which report only a combined modifier bit.
  // The key-state query also protects the shortcut path after refocusing
  // with the key still held, without reasserting a cancelled guest key.
  return ((isGuestAltKey(FL_Alt_R) &&
           (guestAltKeyOwners.count(FL_Alt_R) || Fl::get_key(FL_Alt_R))) ||
          (isGuestAltKey(0xFE03) &&
           guestAltKeyOwners.count(0xFE03) != 0));
}

int Ep128EmuGUI::handleFLTKEvent(void *userData, int event)
{
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(userData));
#ifdef WIN32
  // Only Alt-related FLTK delivery and focus transitions, never guest text.
  if (event == FL_KEYDOWN || event == FL_KEYUP || event == FL_SHORTCUT) {
    const int k = Fl::event_key();
    if (Fl::event_alt() || k == 't' || k == 'u' ||
        k == FL_Alt_L || k == FL_Alt_R)
      ep128emuWindowsGuiTrace("FLTK-EVENT", event, k,
                              Fl::event_state());
  }
  else if (event == FL_FOCUS || event == FL_UNFOCUS) {
    ep128emuWindowsGuiTrace("FOCUS-EVENT", event, 0, 0);
  }
#endif
  switch (event) {
  case FL_FOCUS:
    // The release may have happened in a different window. Do not retain
    // cancelled ownership for keys that are no longer physically held.
    for (int i = 0; i < 4; ++i) {
      if (gui_.functionKeyOwner[i] == -3 && !Fl::get_key(FL_F + 9 + i))
        gui_.functionKeyOwner[i] = 0;
    }
    return 1;
  case FL_UNFOCUS:
    // Existing focus-loss keyboard reset cancels guest and host actions.
    // Keep a held physical F key consumed until release, so a settings
    // window or synchronous callback cannot cause a second activation.
    for (int i = 0; i < 4; ++i) {
      if (gui_.functionKeyOwner[i] != 0)
        gui_.functionKeyOwner[i] = Fl::get_key(FL_F + 9 + i) ? -3 : 0;
    }
    gui_.guestAltKeyOwners.clear();
    gui_.functionKeyState = 0U;
    gui_.appShortcutPressedMask = 0U;
    Fl::remove_timeout(&Ep128EmuGUI::nextFrameRepeatCallback, (void *) &gui_);
    Fl::remove_timeout(&Ep128EmuGUI::previousFrameRepeatCallback,
                       (void *) &gui_);
    try {
      gui_.vmThread.resetKeyboard();
    }
    catch (std::exception& e) {
      gui_.errorMessage(e.what());
    }
    return 1;
  case FL_DND_ENTER:
#ifdef __APPLE__
    ep128emuRememberMacOSDragSourceApplication();
#endif
    return 1;
  case FL_DND_DRAG:
    return 1;
  case FL_DND_RELEASE:
#ifdef __APPLE__
    // In case FL_DND_ENTER arrived after macOS already activated ep128emu,
    // keep the earliest non-self frontmost application that was observed.
    ep128emuRememberMacOSDragSourceApplication();
#endif
    gui_.dropPasteExpected = true;
    return 1;
  case FL_DND_LEAVE:
    gui_.dropPasteExpected = false;
#ifdef __APPLE__
    ep128emuClearRememberedMacOSDragSourceApplication();
#endif
    return 1;
  case FL_PASTE:
    if (gui_.dropPasteExpected) {
      gui_.dropPasteExpected = false;
      if (Fl::event_text() && Fl::event_length() > 0) {
        gui_.pendingDroppedFiles.assign(Fl::event_text(),
                                        size_t(Fl::event_length()));
        Fl::remove_timeout(&droppedFileCallback, userData);
        Fl::add_timeout(0.001, &droppedFileCallback, userData);
      }
      return 1;
    }
    return 0;
  case FL_ENTER:
  case FL_LEAVE:
    return 1;
  case FL_MOVE:
    gui_.sendMouseEvent(false, false);
    return 1;
  case FL_MOUSEWHEEL:
    gui_.sendMouseEvent(true, true);
    return 1;
  case FL_PUSH:
  case FL_DRAG:
    gui_.emulatorWindow->take_focus();
  case FL_RELEASE:
    gui_.sendMouseEvent(true, false);
    return 1;
  case FL_KEYUP:
  case FL_KEYDOWN:
    {
      int   keyCode = Fl::event_key();
#ifdef WIN32
      keyCode = ep128emuWindowsRecoverFirstAltKey(event, keyCode);
#endif
      bool  isKeyPress = (event == FL_KEYDOWN);
      int guestKeyCode = keyCode;
      int physicalOwner = -1;
#ifdef __APPLE__
      const Ep128EmuMacKey::Event nativeKey =
          ep128emuMacOSGuestKeyEvent(keyCode, isKeyPress);
      if (nativeKey.physical >= 0) {
        // Disjoint from FLTK keysym owners, including the guest Alt key.
        physicalOwner = 0x10000 + nativeKey.physical;
        auto& owners = gui_.guestAltKeyOwners;
        auto it = owners.find(physicalOwner);
        if (it != owners.end()) {
          if (!isKeyPress) {
            const int n = it->second;
            owners.erase(it);
            bool stillHeld = false;
            for (const auto& owner : owners)
              if (owner.second == n) stillHeld = true;
            if (n >= 0 && !stillHeld) {
              try { gui_.vmThread.setKeyboardState(uint8_t(n), false); }
              catch (std::exception& e) { gui_.errorMessage(e.what()); }
            }
          }
          return 1; // release or repeated press belongs to the original key
        }
        guestKeyCode = nativeKey.key;
        if (nativeKey.hungarian && typeid(gui_.vm) == typeid(TVC64::TVC64VM)) {
          // Apply the native Hungarian TVC positions only if the affected
          // legacy stock bindings are intact. No saved profile mutation.
          const int expected[][2] = {
            {'y',0x12},{'z',0x06},{'-',0x2b},{'/',0x43},
            {'`',0x4b},{FL_Escape,0x1f},{FL_End,0x38}
          };
          bool stock = gui_.config.convertKeyCode(FL_Iso_Key) < 0;
          for (const auto& binding : expected)
            if (gui_.config.convertKeyCode(binding[0]) != binding[1])
              stock = false;
          // Preserve user-defined alternate bindings in the affected rows.
          for (const auto& binding : expected) {
            const int alternate = gui_.config.keyboard[binding[1]][1];
            if (alternate >= 0 &&
                !(binding[1] == 0x38 &&
                  (alternate == FL_End ||
                   alternate == FL_Print)))
              stock = false;
          }
          if (stock)
            guestKeyCode = Ep128EmuMacKey::tvcHungarianKey(
                unsigned(nativeKey.physical), guestKeyCode);
        }
      }
#endif
#ifdef WIN32
      if (keyCode == FL_Control_L && gui_.isGuestAltKey(FL_Alt_R) &&
          ep128emuWindowsAltGrControlEdge(isKeyPress))
        return 1;
#endif

      // F9-F12 share physical keys between legacy Shift actions,
      // configurable actions and guest input. Route releases and repeats
      // by the original owner, before either modifier-sensitive dispatcher.
      // 0: idle; -1: legacy Shift; -2: app; -3: consumed/cancelled;
      // positive: guest key code + 1 (the original keyboard mapping).
      const int functionIndex = keyCode - (FL_F + 9);
      int *functionOwner = (functionIndex >= 0 && functionIndex < 4 ?
                           &gui_.functionKeyOwner[functionIndex] : 0);
      // Route guest Alt before any configurable, fixed or menu shortcut.
      // Keep the original guest key until key-up, even if Alt was released
      // first, another modifier went down, or the mapping changed meanwhile.
      std::map<int, int>::iterator guestOwner =
          gui_.guestAltKeyOwners.find(keyCode);
      if (guestOwner != gui_.guestAltKeyOwners.end() ||
          gui_.isGuestAltKey(keyCode) ||
          (isKeyPress && (!functionOwner || *functionOwner == 0) &&
           gui_.guestAltChord())) {
        int guestKey = -1;
        if (guestOwner != gui_.guestAltKeyOwners.end()) {
          if (!isKeyPress) {
            guestKey = guestOwner->second;
            gui_.guestAltKeyOwners.erase(guestOwner);
          }
        }
        else if (isKeyPress) {
          guestKey = gui_.config.convertKeyCode(guestKeyCode);
          gui_.guestAltKeyOwners[physicalOwner >= 0 ? physicalOwner : keyCode] = guestKey;
        }
        if (guestKey >= 0) {
          try {
            gui_.vmThread.setKeyboardState(uint8_t(guestKey), isKeyPress);
          }
          catch (std::exception& e) {
            gui_.errorMessage(e.what());
          }
        }
        return 1;
      }

      if (functionOwner) {
        if (!isKeyPress) {
          const int owner = *functionOwner;
          *functionOwner = 0;
          if (owner == -1)
            gui_.functionKeyState &= ~(uint32_t(1U) << functionIndex);
          else if (owner == -2)
            (void) gui_.handleApplicationShortcut(keyCode, false);
          else if (owner > 0) {
            try {
              gui_.vmThread.setKeyboardState(uint8_t(owner - 1), false);
            }
            catch (std::exception& e) {
              gui_.errorMessage(e.what());
            }
          }
          return 1;
        }
        if (*functionOwner != 0)
          return 1;             // physical repeat, not a new shortcut
        *functionOwner = -2;    // reserve before potentially reentrant callback
      }

      if (gui_.handleApplicationShortcut(keyCode, isKeyPress))
        return 1;
      if (functionOwner)
        *functionOwner = -3;    // consumed unless assigned below

#ifdef ENABLE_A02_2DFX
      // Option+X toggles only the installed EP/TVC expansion. Consume
      // both press and release to avoid leaking X into the guest VM.
      if ((keyCode == 'x' || keyCode == 'X') && Fl::event_alt() &&
          !Fl::event_shift()) {
        const Fl_Menu_Item *mi =
            gui_.mainMenuBar->find_item("Machine/2DFX/Enabled");
        if (mi) {
          if (isKeyPress) {
            Fl_Menu_Item *item = const_cast<Fl_Menu_Item *>(mi);
            if (item->value()) item->clear(); else item->set();
            gui_.menuCallback_Machine_TwoDFX((Fl_Widget *) 0, userData);
          }
          return 1;
        }
      }
#endif
      // Configurable application shortcuts are dispatched above before any
      // event can reach the emulated keyboard. The remaining code handles
      // legacy fixed shortcuts that are not configurable yet.

      bool  altShortcutPress = false;
      if (Fl::event_alt() && keyCode >= 0x31 && keyCode <= 0x36) {
        // Alt+1..Alt+6 select the six fixed speed presets in menu order.
        // Handle these directly so they can never leak digits into the VM.
        if (isKeyPress) {
          switch (keyCode) {
          case 0x31:
            gui_.menuCallback_Machine_Speed_10((Fl_Widget *) 0, userData);
            break;
          case 0x32:
            gui_.menuCallback_Machine_Speed_25((Fl_Widget *) 0, userData);
            break;
          case 0x33:
            gui_.menuCallback_Machine_Speed_50((Fl_Widget *) 0, userData);
            break;
          case 0x34:
            gui_.menuCallback_Machine_Speed_100((Fl_Widget *) 0, userData);
            break;
          case 0x35:
            gui_.menuCallback_Machine_Speed_200((Fl_Widget *) 0, userData);
            break;
          case 0x36:
            gui_.menuCallback_Machine_Speed_400((Fl_Widget *) 0, userData);
            break;
          }
        }
        return 1;
      }
      if (Fl::event_alt() && (keyCode == 0x61 || keyCode == 0x76)) {
        // Dedicated recording shortcuts.  Shift selects Stop so Start/Stop
        // stay on the same mnemonic key: A = audio, V = video.
        if (isKeyPress) {
          if (keyCode == 0x61) {
            if (Fl::event_shift())
              gui_.menuCallback_File_StopSndRecord((Fl_Widget *) 0, userData);
            else
              gui_.menuCallback_File_RecordSound((Fl_Widget *) 0, userData);
          }
          else {
            if (Fl::event_shift())
              gui_.menuCallback_File_StopAVIRecord((Fl_Widget *) 0, userData);
            else
              gui_.menuCallback_File_RecordVideo((Fl_Widget *) 0, userData);
          }
        }
        return 1;
      }

      if (isKeyPress && Fl::event_alt()) {
        if (keyCode == 0x2C || keyCode == 0x2E) {
          altShortcutPress = true;
        }
        else if (keyCode >= 0x61 && keyCode <= 0x77) {
          static const unsigned char altKeyMap_[0x17] = {
             0, 24, 25, 26,  0, 28,  0,  0, 30,  0, 31, 32,
             0,  0, 33, 34, 35, 36, 37, 38, 39,  0,  0
          };
          altShortcutPress = bool(altKeyMap_[keyCode - 0x61]);
        }
      }

      bool legacyShiftFunctionShortcut =
          (Fl::event_shift() &&
           keyCode >= (FL_F + 9) && keyCode <= (FL_F + 12));
      if (!altShortcutPress && !legacyShiftFunctionShortcut) {
        // A native printable key that was not owned by the guest on
        // key-down must not release an unrelated key after modifier changes.
        if (physicalOwner >= 0 && !isKeyPress)
          return 1;
        int   n = gui_.config.convertKeyCode(guestKeyCode);
        if (n >= 0 && (gui_.functionKeyState == 0U || !isKeyPress)) {
          if (physicalOwner >= 0 && isKeyPress)
            gui_.guestAltKeyOwners[physicalOwner] = n;
          if (functionOwner)
            *functionOwner = n + 1;
          try {
#ifdef WIN32
            if (keyCode == FL_Shift_L || keyCode == FL_Shift_R) {
              // work around FLTK bug
              int   tmp = gui_.config.convertKeyCode(FL_Shift_L);
              if (tmp >= 0)
                gui_.vmThread.setKeyboardState(
                    uint8_t(tmp), (GetKeyState(VK_LSHIFT) < 0));
              tmp = gui_.config.convertKeyCode(FL_Shift_R);
              if (tmp >= 0)
                gui_.vmThread.setKeyboardState(
                    uint8_t(tmp), (GetKeyState(VK_RSHIFT) < 0));
            }
            else
#endif
            {
              gui_.vmThread.setKeyboardState(uint8_t(n), isKeyPress);
            }
          }
          catch (std::exception& e) {
            gui_.errorMessage(e.what());
          }
          if (gui_.functionKeyState == 0U || isKeyPress)
            return 1;
        }
      }
      int   n = -1;
      switch (keyCode) {
      case (FL_F + 9):
      case (FL_F + 10):
      case (FL_F + 11):
      case (FL_F + 12):
        if (Fl::event_shift()) {
          n = 4 + keyCode - (FL_F + 9);
          // Set ownership before the callback (which can change focus).
          *functionOwner = -1;
        }
        break;
      case FL_Page_Down:
        n = 12;
        break;
      case FL_Page_Up:
        n = 13;
        break;
      case FL_Alt_L:
        n = 14;
        break;
      case FL_Alt_R:
        n = 15;
        break;
      case (FL_KP + '0'):
      case (FL_KP + '1'):
      case (FL_KP + '3'):
      case (FL_KP + '4'):
        n = 16 + (keyCode - (FL_KP + '0'));
        break;
      case 0x2C:                // ','
        n = 20;
        break;
      case 0x2E:                // '.'
        n = 21;
        break;
      default:                  // 'A' to 'W'
        if (keyCode >= 0x61 && keyCode <= 0x77) {
          // E/H/W are configurable; G/J/M/N/V have separate or no mapping
          static const unsigned char altKeyMap_[0x17] = {
             0, 24, 25, 26,  0, 28,  0,  0, 30,  0, 31, 32,
             0,  0, 33, 34, 35, 36, 37, 38, 39,  0,  0
          };
          n = int(altKeyMap_[keyCode - 0x61]) - 1;
        }
        break;
      }
      if (n >= 20) {
        if (isKeyPress && !Fl::event_alt())
          n = -1;
      }
      if (n >= 0) {
        uint32_t  bitMask = 1U << (unsigned char) (n < 12 ? (n & 3) : (n - 8));
        bool      wasPressed = bool(gui_.functionKeyState & bitMask);
        if (isKeyPress != wasPressed) {
          if (isKeyPress)
            gui_.functionKeyState |= bitMask;
          else
            gui_.functionKeyState &= (bitMask ^ uint32_t(0xFFFFFFFFU));
          if (isKeyPress) {
            switch (n) {
            case 0:                                     // F9:
              gui_.menuCallback_Options_DpyMode((Fl_Widget *) 0, userData);
              break;
            case 1:                                     // F10:
              gui_.menuCallback_Machine_Pause((Fl_Widget *) 0, userData);
              break;
            case 2:                                     // F11:
              gui_.menuCallback_Machine_Reset((Fl_Widget *) 0, userData);
              break;
            case 3:                                     // F12:
            case 24:                                    // Alt+C:
              gui_.menuCallback_File_Screenshot((Fl_Widget *) 0, userData);
              break;
            case 4:                                     // Shift+F9:
              gui_.menuCallback_Options_DpyConfig((Fl_Widget *) 0, userData);
              break;
            case 5:                                     // Shift+F10:
              gui_.menuCallback_Machine_Configure((Fl_Widget *) 0, userData);
              break;
            case 6:                                     // Shift+F11:
              gui_.menuCallback_Machine_ResetAll((Fl_Widget *) 0, userData);
              break;
            case 7:                                     // Shift+F12:
              gui_.menuCallback_File_Quit((Fl_Widget *) 0, userData);
              break;
            case 8:                                     // Ctrl+F9:
              gui_.menuCallback_File_QSSave((Fl_Widget *) 0, userData);
              break;
            case 9:                                     // Ctrl+F10:
              gui_.menuCallback_File_QSLoad((Fl_Widget *) 0, userData);
              break;
            case 10:                                    // Ctrl+F11:
              gui_.menuCallback_Machine_ColdReset((Fl_Widget *) 0, userData);
              break;
            case 12:                                    // PageDown:
              gui_.menuCallback_Machine_QuickCfgL1((Fl_Widget *) 0, userData);
              break;
            case 13:                                    // PageUp:
              gui_.menuCallback_Machine_QuickCfgL2((Fl_Widget *) 0, userData);
              break;
            case 16:                                    // KP_0:
            case 37:                                    // Alt+T:
              gui_.menuCallback_Machine_OpenTape((Fl_Widget *) 0, userData);
              break;
            case 17:                                    // KP_1:
            case 32:                                    // Alt+O:
              gui_.menuCallback_Machine_TapeStop((Fl_Widget *) 0, userData);
              break;
            case 18:                                    // KP_3:
            case 33:                                    // Alt+P:
              gui_.menuCallback_Machine_TapePlay((Fl_Widget *) 0, userData);
              break;
            case 19:                                    // KP_4:
            case 35:                                    // Alt+R:
              gui_.menuCallback_Machine_TapeRewind((Fl_Widget *) 0, userData);
              break;
            case 20:                                    // Alt+,:
              gui_.menuCallback_Machine_TapePrvCP((Fl_Widget *) 0, userData);
              break;
            case 21:                                    // Alt+.:
              gui_.menuCallback_Machine_TapeNxtCP((Fl_Widget *) 0, userData);
              break;
            case 23:                                    // Alt+B:
              gui_.menuCallback_Debug_OpenDebugger((Fl_Widget *) 0, userData);
              break;
            case 25:                                    // Alt+D:
              gui_.menuCallback_Options_FloppyCfg((Fl_Widget *) 0, userData);
              break;
            case 27:                                    // Alt+F:
              gui_.menuCallback_Options_FileIODir((Fl_Widget *) 0, userData);
              break;
            case 29:                                    // Alt+I:
              gui_.menuCallback_Options_KbdConfig((Fl_Widget *) 0, userData);
              break;
            case 30:                                    // Alt+K:
              gui_.menuCallback_File_StopDemo((Fl_Widget *) 0, userData);
              break;
            case 31:                                    // Alt+L:
              gui_.menuCallback_File_LoadFile((Fl_Widget *) 0, userData);
              break;
            case 34:                                    // Alt+Q:
              gui_.menuCallback_File_LoadConfig((Fl_Widget *) 0, userData);
              break;
            case 36:                                    // Alt+S:
              gui_.menuCallback_File_SaveSnapshot((Fl_Widget *) 0, userData);
              break;
            case 38:                                    // Alt+U:
              gui_.menuCallback_Options_SndConfig((Fl_Widget *) 0, userData);
              break;
            }
          }
        }
      }
    }
    return 1;
  case FL_SHORTCUT:
    if (gui_.isGuestAltKey(Fl::event_key()) || gui_.guestAltChord() ||
        gui_.guestAltKeyOwners.count(Fl::event_key()) != 0)
      return 1;
    // A repeat may also reach the menu shortcut path. An already-owned
    // function key must not activate another host action here.
    if (Fl::event_key() >= FL_F + 9 && Fl::event_key() <= FL_F + 12 &&
        gui_.functionKeyOwner[Fl::event_key() - (FL_F + 9)] != 0)
      return 1;
#ifdef WIN32
    // Windows may synthesize FL_SHORTCUT for the first Alt+key while the
    // native menu is activating. Give registered application shortcuts first
    // refusal and reuse the existing (unchanged) FL_KEYDOWN legacy handler
    // only for known Alt hotkeys; never forward arbitrary shortcut events
    // into the emulated machine keyboard.
    if (Fl::event_alt()) {
      const int key = ep128emuWindowsRecoverFirstAltKey(
          event, Fl::event_key());
      if (gui_.handleApplicationShortcut(key, true))
        return 1;
      const bool legacyAlt =
          ((key >= '1' && key <= '6') || key == ',' || key == '.' ||
           key == 'a' || key == 'v' || key == 'b' || key == 'c' ||
           key == 'd' || key == 'f' || key == 'i' || key == 'k' ||
           key == 'l' || key == 'o' || key == 'p' || key == 'q' ||
           key == 'r' || key == 's' || key == 't' || key == 'u' ||
           key == 'x');
      if (legacyAlt) {
        // A native Windows menu may send FL_SHORTCUT but consume FL_KEYUP.
        // The old synthetic FL_KEYDOWN left functionKeyState latched so the
        // next Alt+T/Alt+U was ignored. Clear only this synthesized host bit
        // before and after dispatch. Never synthesize guest keyboard input.
        const uint32_t syntheticMask =
            ep128emuSyntheticAltShortcutMask(key);
        gui_.functionKeyState &= ~syntheticMask;
        const int handled = handleFLTKEvent(userData, FL_KEYDOWN);
        gui_.functionKeyState &= ~syntheticMask;
        return handled;
      }
    }
#endif
    // On macOS, the menu bar handles Option+key and registered shortcuts;
    // on Windows it remains the fallback for unhandled native menu events.
    (void) gui_.mainMenuBar->test_shortcut();
    return 1;
  }
  return 0;
}

bool Ep128EmuGUI::lockVMThread(size_t t)
{
#ifdef WIN32
  const uintptr_t callerThreadID=uintptr_t(GetCurrentThreadId());
#else
  const uintptr_t callerThreadID=uintptr_t(pthread_self());
#endif
  // The 1541 breakpoint callback owns the stopped clock until debugger release.
  if(cbm1541Debugger && cbm1541Debugger->stopped())return false;
  // The guest-owned native chooser cannot acknowledge the GUI's VM lock.
  if(guestFileIOPickerActive.load(std::memory_order_acquire) &&
     callerThreadID==mainThreadID) {
#ifdef WIN32
    ep128emuWindowsGuiTrace("VMLOCK-SKIPPED-GUEST-PICKER", -1, 0, 0);
#endif
    return false;
  }
  const int result = vmThread.lock(t);
  // -1 means the VM has already been instructed to exit (normal on a
  // machine-type restart). This is NOT a responsiveness timeout; showing a
  // modal error here can recursively schedule more GUI polling and dialogs.
  if (result < 0)
    return false;
  if (result > 0) {
    // A guest request can begin between the initial check and lock().
    // Do not open another modal error above the pending native chooser.
    if(guestFileIOPickerActive.load(std::memory_order_acquire) &&
       callerThreadID==mainThreadID)return false;
#ifdef WIN32
    ep128emuWindowsGuiTrace(
        guestFileIOPickerActive.load(std::memory_order_acquire)
            ? "VMLOCK-TIMEOUT-GUEST-PICKER" : "VMLOCK-TIMEOUT-OTHER",
        -1, 0, 0);
#endif
    errorMessage("cannot lock virtual machine: "
                 "the emulation thread does not respond");
    return false;
  }
  return true;
}

void Ep128EmuGUI::unlockVMThread()
{
  vmThread.unlock();
}

void Ep128EmuGUI::addRecentFile(std::string *list,
                                  const std::string& fileName)
{
  if (!list || fileName.empty())
    return;
  int oldPos = -1;
  for (int i = 0; i < 10; i++) {
    if (list[i] == fileName) {
      oldPos = i;
      break;
    }
  }
  int last = (oldPos >= 0 ? oldPos : 9);
  for (int i = last; i > 0; i--)
    list[i] = list[i - 1];
  list[0] = fileName;
  refreshRecentMenus();
}

void Ep128EmuGUI::removeRecentFile(std::string *list, int n)
{
  if (!list || n < 0 || n >= 10)
    return;
  for (int i = n; i < 9; i++)
    list[i] = list[i + 1];
  list[9].clear();
  refreshRecentMenus();
}

void Ep128EmuGUI::refreshRecentMenus()
{
  struct RecentCategory {
    const char *path;
    std::string *list;
    Fl_Callback *callback;
  };
  RecentCategory cats[4] = {
    { "File/Recent/Disk images", recentDiskImages, &menuCallback_RecentDisk },
    { "File/Recent/Tape images", recentTapeImages, &menuCallback_RecentTape },
    { "File/Recent/Snapshots", recentSnapshots, &menuCallback_RecentSnapshot },
    { "File/Recent/Configurations", recentConfigurations,
      &menuCallback_RecentConfig }
  };
  for (int c = 0; c < 4; c++) {
    int menuIndex = mainMenuBar->find_index(cats[c].path);
    if (menuIndex >= 0)
      mainMenuBar->clear_submenu(menuIndex);
    bool haveItem = false;
    for (int i = 0; i < 10; i++) {
      if (cats[c].list[i].empty())
        continue;
      std::string dirName;
      std::string baseName;
      Ep128Emu::splitPath(cats[c].list[i], dirName, baseName);
      if (baseName.empty())
        baseName = cats[c].list[i];
      char prefix[16];
      std::sprintf(prefix, "%d. ", i + 1);
      std::string menuPath = std::string(cats[c].path) + "/" +
                             prefix + baseName;
      mainMenuBar->add(menuPath.c_str(), (char *) 0, cats[c].callback,
                       (void *) this);
      haveItem = true;
    }
    if (!haveItem) {
      std::string menuPath = std::string(cats[c].path) + "/(empty)";
      mainMenuBar->add(menuPath.c_str(), (char *) 0, (Fl_Callback *) 0,
                       (void *) this, FL_MENU_INACTIVE);
    }
  }
}

void Ep128EmuGUI::loadSnapshotFile(const std::string& fileName,
                                    bool addRecent)
{
  Ep128Emu::File f(fileName.c_str());
  int fileMachineType = f.getMachineType();
  if (fileMachineType < 0)
    throw Ep128Emu::Exception(
        "file does not contain a supported machine snapshot");
  if (!prepareMachineTypedLoad(fileMachineType, fileName, 1, addRecent))
    return;

  bool runtimeMemoryState = ep128emuFileHasRuntimeMemoryState(f);
  if (lockVMThread()) {
    try {
      if (typeid(vm) == typeid(Ep128::Ep128VM)) {
        vmThread.invalidateQueuedFileIOStateLocked();
        vm.cancelHostKeyboardSequence();
      }
      vm.registerChunkTypes(f);
      config.registerChunkType(f);
      f.processAllChunks();
      if (runtimeMemoryState)
        setSnapshotRuntimeMemoryActive(true);
      vmThread.clearRewindHistory();
      applyEmulatorConfiguration(true);
    }
    catch (...) {
      unlockVMThread();
      throw;
    }
    unlockVMThread();
  }
  std::string dirName;
  std::string baseName;
  Ep128Emu::splitPath(fileName, dirName, baseName);
  if (!dirName.empty()) {
    snapshotDirectory = dirName;
    loadFileDirectory = dirName;
  }
  if (addRecent)
    addRecentFile(recentSnapshots, fileName);
}

void Ep128EmuGUI::loadConfigFile(const std::string& fileName, bool addRecent)
{
  int fileMachineType =
      Ep128Emu::ConfigurationDB::getMachineTypeMetadata(fileName.c_str());
  if (!prepareMachineTypedLoad(fileMachineType, fileName, 2, addRecent))
    return;
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  Ep128Emu::File::Buffer previousConfig;
  config.saveState(previousConfig);
#endif
  config.loadMachineProfile(fileName.c_str());
#ifdef __APPLE__
  (void) Ep128EmuMacROM::repair(config);
  if (Ep128EmuMacROM::hasMissingDownloadableROM(config) &&
      ep128emuOfferMacROMDownload()) {
    // The installer runs separately. Do not leave the active GUI's
    // configuration half-transitioned while the original VM is still live.
    config.loadState(previousConfig);
    return;
  }
#endif
#ifdef WIN32
  // Preserve the selected configuration's explicit ROM paths.
  bool missingSystemROM=false;
  for (size_t i=0;i<68;++i) {
    if (!config.memory.rom[i].file.empty() &&
        !ep128emuReadableFile(config.memory.rom[i].file) &&
        Ep128EmuStandardROMs::providedByArchive(config.memory.rom[i].file)) {
      missingSystemROM=true;
      break;
    }
  }
  if (missingSystemROM && ep128emuOfferWindowsROMDownload()) {
    config.loadState(previousConfig);
    return;
  }
#endif
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  // Generated presets may refer to firmware absent from the original 72-ROM
  // archive. Do not replace it with a different ROM or half-switch machines.
  // Explain the missing file and leave the currently running VM untouched.
  std::string unavailableROM;
  for (size_t i=0;i<68;++i) {
    const std::string& rom=config.memory.rom[i].file;
    if (!rom.empty() && !ep128emuReadableFile(rom) &&
        !Ep128EmuStandardROMs::providedByArchive(rom)) {
      size_t slash=rom.find_last_of("/\\");
      unavailableROM=rom.substr(slash==std::string::npos ? 0 : slash+1);
      break;
    }
  }
  if (!unavailableROM.empty()) {
    fl_alert("Cannot load configuration: missing ROM '%s'.\n"
             "The standard ROM downloader does not contain it.\n"
             "Install the compatible ROM or select another configuration.",
             unavailableROM.c_str());
    config.loadState(previousConfig);
    return;
  }
#endif
  // A full explicit configuration load becomes authoritative even when all
  // persisted RAM/ROM values happen to equal the retained base configuration.
  // This is required after a snapshot has replaced the live memory image.
  if (snapshotRuntimeMemoryActive)
    config.memoryConfigurationChanged = true;
  finishArchiveFileIOOverride(true, true);
  // loadState() only updates ConfigurationDB, not the active machine.
  // This matters on all hosts, including the frozen macOS source.
  applyEmulatorConfiguration(true);
  std::string dirName;
  std::string baseName;
  Ep128Emu::splitPath(fileName, dirName, baseName);
  if (!dirName.empty())
    configDirectory = dirName;
  if (addRecent)
    addRecentFile(recentConfigurations, fileName);
}

void Ep128EmuGUI::openTapeImageFile(const std::string& fileName,
                                    bool addRecent)
{
  menuCallback_Machine_TapeStop((Fl_Widget *) 0, (void *) this);
  config["tape.imageFile"] = fileName;
  applyEmulatorConfiguration();
  std::string dirName;
  std::string baseName;
  Ep128Emu::splitPath(fileName, dirName, baseName);
  if (!dirName.empty())
    tapeImageDirectory = dirName;
  if (addRecent)
    addRecentFile(recentTapeImages, fileName);
}

void Ep128EmuGUI::insertFloppyAImageFile(const std::string& fileName,
                                         bool addRecent)
{
  if (typeid(vm) == typeid(ZX128::ZX128VM))
    throw Ep128Emu::Exception("the current machine has no floppy drive");
  if (ep128emuIsCPCDiskImage(fileName) &&
      typeid(vm) != typeid(CPC464::CPC464VM)) {
    throw Ep128Emu::Exception(
        "CPC DSK image cannot be mounted in the current machine mode");
  }
  config["floppy.a.imageFile"] = fileName;
  applyEmulatorConfiguration(true);
  std::string dirName;
  std::string baseName;
  Ep128Emu::splitPath(fileName, dirName, baseName);
  if (!dirName.empty())
    diskImageDirectory = dirName;
  if (addRecent)
    addRecentFile(recentDiskImages, fileName);
}


bool Ep128EmuGUI::chooseArchiveProgram(
    const std::string& directory,
    const std::vector<std::string>& programs,
    std::string& selectedFile)
{
  selectedFile.clear();
  if (programs.empty())
    return false;
  if (programs.size() == 1) {
    selectedFile = programs[0];
#ifdef __APPLE__
    // No selector is needed, so simply return focus to the emulator and let
    // the drag source remain open in the background.
    ep128emuActivateMacOSWindow(mainWindow);
#endif
    return true;
  }

  // Do not expose the extracted directory tree as a filesystem browser.
  // EPFileIO deliberately uses one flat working directory, so present only
  // runnable candidates and show their archive-relative paths to distinguish
  // variants that use the same COM/TRN basename in different directories.
  Fl_Window dialog(640, 360, "Select Enterprise program to run");
  Fl_Hold_Browser browser(20, 35, 600, 255,
                          "Programs found in the archive");
  browser.align(FL_ALIGN_TOP_LEFT);
  browser.format_char(0);
  for (size_t i = 0; i < programs.size(); i++) {
    std::string label =
        Ep128EmuArchiveDrop::relativeProgramPath(directory, programs[i]);
    browser.add(label.c_str());
  }
  browser.value(1);

  Fl_Button runButton(435, 310, 85, 30, "Run");
  Fl_Button cancelButton(535, 310, 85, 30, "Cancel");
  Ep128EmuArchiveProgramDialogState state;
  state.window = &dialog;
  state.browser = &browser;
  state.selectedLine = 0;
  runButton.callback(&ep128emuArchiveProgramRunCallback, (void *) &state);
  cancelButton.callback(&ep128emuArchiveProgramCancelCallback, (void *) &state);
  dialog.callback(&ep128emuArchiveProgramCancelCallback, (void *) &state);
  dialog.set_modal();
  dialog.end();
  if (mainWindow) {
    int x = mainWindow->x() + ((mainWindow->w() - dialog.w()) >> 1);
    int y = mainWindow->y() + ((mainWindow->h() - dialog.h()) >> 1);
    dialog.position(x, y);
  }
#ifdef __APPLE__
  const bool dragSourceHidden =
      ep128emuHideRememberedMacOSDragSourceApplication();
#endif
  dialog.show();
  while (dialog.shown())
    Fl::wait();
#ifdef __APPLE__
  if (dragSourceHidden)
    ep128emuUnhideRememberedMacOSDragSourceApplication();
#endif

  if (state.selectedLine < 1 ||
      size_t(state.selectedLine) > programs.size())
    return false;
  selectedFile = programs[size_t(state.selectedLine - 1)];
  return true;
}

#ifdef WIN32
// Windows installs keep their built-in ROM files beside the executable in
// roms/. The persisted GUI ROM chooser directory may be "." or a user's
// unrelated directory; it must not disable the standard 128K preflight.
static bool ep128emuArchiveROMsPresent(const std::string& folder)
{
  return ep128emuReadableFile(ep128emuJoinPath(folder,"exos21.rom"))
      && ep128emuReadableFile(ep128emuJoinPath(folder,"basic21.rom"))
      && ep128emuReadableFile(ep128emuJoinPath(folder,"epfileio.rom"));
}

static std::string ep128emuArchiveFindStandardROMDirectory(
    const std::string& preferred)
{
  if(ep128emuArchiveROMsPresent(preferred))return preferred;
  std::string userSubdir=ep128emuJoinPath(preferred,"roms");
  if(ep128emuArchiveROMsPresent(userSubdir))return userSubdir;
  wchar_t exeName[32768]={0};
  DWORD n=GetModuleFileNameW(NULL,exeName,32768);
  if(n>0 && n<32768) {
    std::string exePath;
    Ep128Emu::convertToUTF8(exePath,exeName);
    size_t slash=exePath.find_last_of("/\\\\");
    if(slash!=std::string::npos) {
      std::string candidate=ep128emuJoinPath(
          exePath.substr(0,slash),"roms");
      if(ep128emuArchiveROMsPresent(candidate))return candidate;
    }
  }
  return preferred;
}
#endif

bool Ep128EmuGUI::archiveCurrentSetupSupportsAutoRun() const
{
  // Keyboard-driven loading requires the classic EXOS 2.1 / IS-BASIC boot flow.
  // Newer startup environments use a different program-selection flow.



  if (!config.memory.configFile.empty())
    return false;

  std::string exosName =
      Ep128EmuArchiveDrop::baseName(config.memory.rom[0x00].file);
  Ep128Emu::stringToLowerCase(exosName);
  if (exosName != "exos21.rom")
    return false;

  for (size_t i = 0; i < 68; i++) {
    if (config.memory.rom[i].file.empty())
      continue;
    std::string romName =
        Ep128EmuArchiveDrop::baseName(config.memory.rom[i].file);
    Ep128Emu::stringToLowerCase(romName);
    if (romName == "basic20.rom" || romName == "basic21.rom")
      return true;
  }
  return false;
}

bool Ep128EmuGUI::archiveStandard128KAvailable() const
{
#ifdef WIN32

  return ep128emuArchiveROMsPresent(
      ep128emuArchiveFindStandardROMDirectory(romImageDirectory));
#else

  Ep128EmuArchiveStandard128::ROMSet selected;
  return ep128emuFindArchiveStandard128KROMs(romImageDirectory,config,selected);
#endif
}

bool Ep128EmuGUI::chooseArchiveRunConfiguration(
    const std::string& archiveDirectory,
    const std::string& programFile,
    bool& useStandard128K)
{
  useStandard128K = false;

  Ep128EmuArchiveDrop::ProgramInspection info;
  std::string inspectionError;
  (void) Ep128EmuArchiveDrop::inspectProgram(
      programFile, info, inspectionError);

  std::string relativePath =
      Ep128EmuArchiveDrop::relativeProgramPath(archiveDirectory, programFile);
  std::string programLabel("Program: ");
  programLabel += relativePath;

  const bool currentAvailable = archiveCurrentSetupSupportsAutoRun();
  const bool standardAvailable = archiveStandard128KAvailable();
  const bool unusualProgram =
      (!inspectionError.empty() || !info.type5Header ||
       !info.payloadSizeMatches);

  Fl_Window dialog(560, 260, "Run Enterprise program");

  Fl_Box title(25, 20, 510, 28, "How should this program start?");
  title.labelfont(FL_BOLD);
  title.labelsize(17);
  title.align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);

  Fl_Box programBox(25, 55, 510, 24, programLabel.c_str());
  programBox.align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  programBox.labelsize(12);

  Fl_Button currentButton(25, 95, 245, 52, "Keep Current Setup");
  currentButton.labelfont(FL_BOLD);
  currentButton.labelsize(14);
  if (!currentAvailable)
    currentButton.deactivate();

  Fl_Button standardButton(290, 95, 245, 52, "Use Standard 128K");
  standardButton.labelfont(FL_BOLD);
  standardButton.labelsize(14);
  if (!standardAvailable)
    standardButton.deactivate();

  Fl_Box noteBox(25, 158, 510, 22,
                 "Your saved settings will not be changed.");
  noteBox.align(FL_ALIGN_CENTER | FL_ALIGN_INSIDE);
  noteBox.labelsize(12);

  Fl_Box statusBox(25, 184, 510, 24, "");
  if (!currentAvailable && standardAvailable) {
    statusBox.label("Current setup cannot auto-run this program.");
    statusBox.align(FL_ALIGN_CENTER | FL_ALIGN_INSIDE);
    statusBox.labelsize(11);
  }
  else if (!currentAvailable && !standardAvailable) {
    statusBox.label("No compatible auto-run setup is available.");
    statusBox.align(FL_ALIGN_CENTER | FL_ALIGN_INSIDE);
    statusBox.labelsize(11);
  }
  else if (unusualProgram) {
    statusBox.label("This file may not be a standard Enterprise application.");
    statusBox.align(FL_ALIGN_CENTER | FL_ALIGN_INSIDE);
    statusBox.labelsize(11);
  }
  else if (!standardAvailable) {
    statusBox.label("Standard 128K is not available in this installation.");
    statusBox.align(FL_ALIGN_CENTER | FL_ALIGN_INSIDE);
    statusBox.labelsize(11);
  }

  Fl_Button cancelButton(445, 218, 90, 28, "Cancel");

  Ep128EmuArchiveRunDialogState state;
  state.window = &dialog;
  state.choice = 0;
  currentButton.callback(&ep128emuArchiveRunCurrentCallback, (void *) &state);
  standardButton.callback(&ep128emuArchiveRunStandardCallback, (void *) &state);
  cancelButton.callback(&ep128emuArchiveRunCancelCallback, (void *) &state);
  dialog.callback(&ep128emuArchiveRunCancelCallback, (void *) &state);
  dialog.set_modal();
  dialog.end();

  if (mainWindow) {
    int x = mainWindow->x() + ((mainWindow->w() - dialog.w()) >> 1);
    int y = mainWindow->y() + ((mainWindow->h() - dialog.h()) >> 1);
    dialog.position(x, y);
  }

#ifdef __APPLE__
  const bool dragSourceHidden =
      ep128emuHideRememberedMacOSDragSourceApplication();
#endif
  dialog.show();
  while (dialog.shown())
    Fl::wait();
#ifdef __APPLE__
  if (dragSourceHidden)
    ep128emuUnhideRememberedMacOSDragSourceApplication();
#endif

  if (state.choice == 2) {
    useStandard128K = true;
    return true;
  }
  if (state.choice == 1)
    return true;
  return false;
}

void Ep128EmuGUI::applyArchiveStandard128KConfiguration()
{
#ifdef WIN32
  const std::string resolvedROMDirectory =
      ep128emuArchiveFindStandardROMDirectory(romImageDirectory);
  const std::string exosPath =
      ep128emuJoinPath(resolvedROMDirectory, "exos21.rom");
  const std::string basicPath =
      ep128emuJoinPath(resolvedROMDirectory, "basic21.rom");
  const std::string fileIOPath =
      ep128emuJoinPath(resolvedROMDirectory, "epfileio.rom");
  if (!(ep128emuReadableFile(exosPath) &&
        ep128emuReadableFile(basicPath) &&
        ep128emuReadableFile(fileIOPath)))
#else
  Ep128EmuArchiveStandard128::ROMSet selected;
  if (!ep128emuFindArchiveStandard128KROMs(
          romImageDirectory,config,selected))
#endif
  {
    throw Ep128Emu::Exception(
        "Standard 128K is not available because the complete EXOS 2.1, "
        "BASIC 2.1 and EPFileIO ROM set could not be found.");
  }
#ifndef WIN32
  const std::string& exosPath=selected.exos;
  const std::string& basicPath=selected.basic;
  const std::string& fileIOPath=selected.fileIO;
#endif

  const bool firstActivation = !archiveTemporaryConfigActive;
  if (firstActivation)
    config.saveState(archiveOriginalConfigState);

  try {
    config.vm.cpuClockFrequency = 4000000U;
    config.vm.videoClockFrequency = 889846U;
    config.vm.soundClockFrequency = 500000U;
    config.vm.enableMemoryTimingEmulation = true;
    config.vm.enableFileIO = true;

    config.memory.ram.size = 128;
    config.memory.configFile.clear();
    for (size_t i = 0; i < 68; i++) {
      config.memory.rom[i].file.clear();
      config.memory.rom[i].offset = 0;
    }
    config.memory.rom[0x00].file = exosPath;
    config.memory.rom[0x00].offset = 0;
    config.memory.rom[0x01].file = exosPath;
    config.memory.rom[0x01].offset = 0x4000;
    config.memory.rom[0x04].file = basicPath;
    config.memory.rom[0x04].offset = 0;
    config.memory.rom[0x10].file = fileIOPath;
    config.memory.rom[0x10].offset = 0;
    config.sdext.enabled = false;
    config.sdext.romFile.clear();

    config.vmConfigurationChanged = true;
    config.memoryConfigurationChanged = true;
    applyEmulatorConfiguration(true);
    archiveTemporaryConfigActive = true;
  }
  catch (...) {
    if (firstActivation) {
      try {
        config.loadState(archiveOriginalConfigState);
        applyEmulatorConfiguration(true);
      }
      catch (...) {
      }
      archiveOriginalConfigState.clear();
      archiveTemporaryConfigActive = false;
    }
    throw;
  }
}

void Ep128EmuGUI::restoreArchivePersistentConfiguration()
{
  if (!archiveTemporaryConfigActive)
    return;
  try {
    config.loadState(archiveOriginalConfigState);
  }
  catch (...) {
  }
  archiveOriginalConfigState.clear();
  archiveTemporaryConfigActive = false;
}

void Ep128EmuGUI::rollbackArchiveTemporaryConfiguration()
{
  if (!archiveTemporaryConfigActive)
    return;
  config.loadState(archiveOriginalConfigState);
  applyEmulatorConfiguration(true);
  archiveOriginalConfigState.clear();
  archiveTemporaryConfigActive = false;
}

void Ep128EmuGUI::finishArchiveFileIOOverride(bool updateWindowFlag_,
                                              bool replaceConfiguration_)
{
  // Normal configuration transitions must not perturb the VMThread message
  // queue.  Archive Drag & Run is the only product path that installs this
  // runtime-only FILE: override, so there is nothing to finish if no archive
  // lifecycle state is active.
  const bool autoRunActive =
      (archiveAutoRunPhase >= 0 || archiveAutoRunKeyCode >= 0 ||
       archiveAutoRunShift);
  const bool archiveStateActive =
      (autoRunActive || archiveAutoRunSpeedOverrideActive ||
       archiveTemporaryConfigActive || !archiveTemporaryDirectory.empty());
  if (!archiveStateActive) {




    applyEmulatorConfiguration(updateWindowFlag_);
    return;
  }

  // An explicit configuration authority transition ends Archive Drag & Run's
  // runtime-only FILE: override. Stop any still-pending auto-run sequence
  // before publishing the configured state back to the VM.
  Fl::remove_timeout(&archiveAutoRunCallback, (void *) this);
  archiveAutoRunPhase = -1;
  archiveAutoRunPosition = 0;
  archiveAutoRunKeyCode = -1;
  archiveAutoRunShift = false;

  restoreArchiveAutoRunSpeed();

  // The runtime override deliberately does not mirror these values into
  // ConfigurationDB. Force both values back into the VM even when the
  // explicit configuration contains strings/booleans equal to those already
  // stored in the GUI configuration object.
  config.vmConfigurationChanged = true;
  config.fileioSettingsChanged = true;

  if (autoRunActive) {
    // resetKeyboard() is asynchronous. Queueing it and then immediately
    // locking the VM is a race on macOS. Keep one outer VM lock across the
    // interrupted auto-run keyboard cleanup and configuration publication;
    // applyEmulatorConfiguration() then uses its supported nested lock path.
    if (!lockVMThread())
      throw Ep128Emu::Exception(
          "cannot lock virtual machine while ending archive auto-run");
    try {
      vmThread.resetKeyboardLocked();
      applyEmulatorConfiguration(updateWindowFlag_);
    }
    catch (...) {
      unlockVMThread();
      throw;
    }
    unlockVMThread();
  }
  else {
    applyEmulatorConfiguration(updateWindowFlag_);
  }

  // A complete explicit configuration replacement supersedes the session-only
  // Standard 128K persistence guard.  Do this only after the new configuration
  // has been applied successfully.
  if (replaceConfiguration_ && archiveTemporaryConfigActive) {
    archiveOriginalConfigState.clear();
    archiveTemporaryConfigActive = false;
  }

  // At this point the VM no longer references the extracted archive directory,
  // so it is safe to remove it.
  if (!archiveTemporaryDirectory.empty()) {
    Ep128EmuArchiveDrop::removeTemporaryDirectory(archiveTemporaryDirectory);
    archiveTemporaryDirectory.clear();
  }
}

void Ep128EmuGUI::archiveAutoRunCallback(void *userData)
{
  Ep128EmuGUI *gui_ = reinterpret_cast<Ep128EmuGUI *>(userData);
  if (gui_)
    gui_->archiveAutoRunStep();
}

void Ep128EmuGUI::restoreArchiveAutoRunSpeed()
{
  if (!archiveAutoRunSpeedOverrideActive)
    return;

  archiveAutoRunSpeedOverrideActive = false;
  // Restore the Windows VM audio gate before normal speed pacing, and
  // restore the physical tape inertia only after ending the temporary
  // unlimited-speed Archive Drag & Run override. Neither is persisted.
#ifdef WIN32
  vmThread.setAudioOutputEnabled(config.sound.enabled &&
                                 config.vm.speedPercentage == 100U);
#endif
  // Archive Drag & Run changes only runtime pacing, never persistent user
  // configuration. Also restore the matching host tape inertia setting.
  vmThread.setSpeedPercentage(int(archiveAutoRunPreviousSpeedPercentage));
  if (typeid(vm) == typeid(Ep128::Ep128VM) && lockVMThread()) {
    Ep128::Ep128VM& ep = static_cast<Ep128::Ep128VM&>(vm);
    ep.setTapeMotorSpinUpDelayMs(getEffectiveTapeMotorSpinUpDelayMs());
    // 100 ms acoustic gate: real manual REM gap measured 29-32 ms, while
    // actual long motor pauses exceed 800 ms. Never delay raw motor OFF.
    // Sound-only debounce is independent of machine speed. The GUI already
    // suppresses relay playback when not at 100%; bypassing this filter at
    // other speeds could leave a stale zero-delay setting at the first header.
    ep.setTapeRelayReleaseDelayMs(100U);
    applyFloppyStepSoundLocked();
    applyTapeRelaySoundLocked();
    unlockVMThread();
  }
}

void Ep128EmuGUI::archiveAutoRunStep()
{
  try {
    if (archiveAutoRunPhase < 0)
      return;

    // Full-speed execution is deliberately used during boot. Wait on guest
    // video-frame progress rather than host wall time, so expanded-memory and
    // extension-ROM initialization cannot make the LOAD injection arrive
    // early. The frame counter increments at every emulated frame boundary,
    // even when host rendering skips frames.
    if (archiveAutoRunPhase == 0) {
      const uint64_t nFrames =
          display.getFrameSequenceNumber() - archiveAutoRunBootFrameStart;
      if (nFrames < 1000ULL) {          // 20 s at 50 Hz
        Fl::add_timeout(0.020, &archiveAutoRunCallback, (void *) this);
        return;
      }

      // Classic EXOS 2.1 startup: SPACE continues into the installed BASIC.
      vmThread.setKeyboardState(0x46, true);
      archiveAutoRunKeyCode = 0x46;
      archiveAutoRunShift = false;
      archiveAutoRunPostStartupFrame = display.getFrameSequenceNumber();
      archiveAutoRunPhase = 1;
      Fl::add_timeout(0.010, &archiveAutoRunCallback, (void *) this);
      return;
    }

    if (archiveAutoRunPhase == 1) {
#ifdef __linux__
      // Linux boot also requires the initial SPACE key to be seen by the
      // guest keyboard scan. A 10 ms host timeout is less than one 50 Hz
      // frame, especially during an unthrottled cold EXOS reset.
      if (!Ep128EmuArchiveAutoRun::keyPhaseElapsed(
            display.getFrameSequenceNumber(),archiveAutoRunPostStartupFrame)) {
        Fl::add_timeout(0.005, &archiveAutoRunCallback, (void *) this);
        return;
      }
#endif
      vmThread.setKeyboardState(archiveAutoRunKeyCode, false);
      archiveAutoRunKeyCode = -1;
      archiveAutoRunPhase = 2;
      Fl::add_timeout(0.020, &archiveAutoRunCallback, (void *) this);
      return;
    }

    if (archiveAutoRunPhase == 2) {
      const uint64_t nFrames =
          display.getFrameSequenceNumber() - archiveAutoRunPostStartupFrame;
      // Allow BASIC to become ready before injecting LOAD on Linux.


#ifdef __linux__
      const uint64_t waitFrames = 500ULL;
#else
      const uint64_t waitFrames = 250ULL;
#endif
      if (nFrames < waitFrames) {
        Fl::add_timeout(0.020, &archiveAutoRunCallback, (void *) this);
        return;
      }
      // Keep Full Speed through LOAD; use guest-frame key gates on Windows.


      archiveAutoRunPhase = 3;
      Fl::add_timeout(0.001, &archiveAutoRunCallback, (void *) this);
      return;
    }

    if (archiveAutoRunPhase == 3) {
      if (archiveAutoRunPosition >= archiveAutoRunText.size()) {
        archiveAutoRunPhase = -1;
        emulatorWindow->take_focus();
        return;
      }
      Ep128EmuEnterpriseKey k;
      char c = archiveAutoRunText[archiveAutoRunPosition];
      if (!ep128emuEnterpriseKeyForChar(c, k))
        throw Ep128Emu::Exception("Archive auto-run contains an unsupported "
                                  "Enterprise keyboard character.");
      archiveAutoRunKeyCode = k.code;
      archiveAutoRunShift = k.shift;
      if (archiveAutoRunShift)
        vmThread.setKeyboardState(7, true);
      vmThread.setKeyboardState(archiveAutoRunKeyCode, true);
#if defined(WIN32) || defined(__linux__)
      // Windows and Linux: matrix events are queued into VMThread.
      // Require actual guest video
      // progress rather than assuming that a 10-ms Windows GUI timeout
      // corresponds to enough simulated time for IS-BASIC to scan the key.
      archiveAutoRunKeyFrameStart=display.getFrameSequenceNumber();
#endif
      archiveAutoRunPhase = 4;
      Fl::add_timeout(0.010, &archiveAutoRunCallback, (void *) this);
      return;
    }

    if (archiveAutoRunPhase == 4) {
#if defined(WIN32) || defined(__linux__)
      if(!Ep128EmuArchiveAutoRun::keyPhaseElapsed(
            display.getFrameSequenceNumber(),archiveAutoRunKeyFrameStart)) {
        Fl::add_timeout(0.005, &archiveAutoRunCallback, (void *) this);
        return;
      }
#endif
      vmThread.setKeyboardState(archiveAutoRunKeyCode, false);
      if (archiveAutoRunShift)
        vmThread.setKeyboardState(7, false);
      archiveAutoRunKeyCode = -1;
      archiveAutoRunShift = false;

#if defined(WIN32) || defined(__linux__)
      archiveAutoRunKeyFrameStart=display.getFrameSequenceNumber();
      archiveAutoRunPhase=5; // require key release to reach the VM also
      Fl::add_timeout(0.005, &archiveAutoRunCallback, (void *) this);
      return;
    }

    if(archiveAutoRunPhase==5) {
      if(!Ep128EmuArchiveAutoRun::keyPhaseElapsed(
            display.getFrameSequenceNumber(),archiveAutoRunKeyFrameStart)) {
        Fl::add_timeout(0.005, &archiveAutoRunCallback, (void *) this);
        return;
      }
      char c=archiveAutoRunText[archiveAutoRunPosition++];
      archiveAutoRunPhase=3;
      if(c=='\r' || c=='\n')
        restoreArchiveAutoRunSpeed();
      Fl::add_timeout(0.001, &archiveAutoRunCallback, (void *) this);
#else
      char c = archiveAutoRunText[archiveAutoRunPosition++];
      archiveAutoRunPhase = 3;
      const bool commandEnd = (c == '\r' || c == '\n');
      if (commandEnd)
        restoreArchiveAutoRunSpeed();
      double delay = commandEnd ? 0.020 : 0.010;
      Fl::add_timeout(delay, &archiveAutoRunCallback, (void *) this);
#endif
      return;
    }
  }
  catch (std::exception& e) {
    archiveAutoRunPhase = -1;
    try {
      restoreArchiveAutoRunSpeed();
    }
    catch (...) {
    }
    try {
      vmThread.resetKeyboard();
    }
    catch (...) {
    }
    errorMessage(e.what());
  }
}

void Ep128EmuGUI::startArchiveAutoRun(const std::string& programFile)
{
  std::string name = Ep128EmuArchiveDrop::baseName(programFile);
  archiveAutoRunText = "LOAD \"FILE:" + name + "\"\r";
  archiveAutoRunPosition = 0;
  archiveAutoRunPhase = 0;
  archiveAutoRunKeyCode = -1;
  archiveAutoRunShift = false;
  archiveAutoRunBootFrameStart = display.getFrameSequenceNumber();
  archiveAutoRunPostStartupFrame = archiveAutoRunBootFrameStart;
  archiveAutoRunKeyFrameStart = archiveAutoRunBootFrameStart;

  for (size_t i = 0; i < archiveAutoRunText.size(); i++) {
    Ep128EmuEnterpriseKey k;
    if (!ep128emuEnterpriseKeyForChar(archiveAutoRunText[i], k)) {
      archiveAutoRunPhase = -1;
      throw Ep128Emu::Exception("Archive auto-run command contains an "
                                "unsupported Enterprise keyboard character.");
    }
  }

  Fl::remove_timeout(&archiveAutoRunCallback, (void *) this);
  restoreArchiveAutoRunSpeed();

  archiveAutoRunPreviousSpeedPercentage = config.vm.speedPercentage;

  // Queue all File I/O state on the emulation thread itself. The message is
  // FIFO-ordered before the cold reset below, so no GUI-thread VM lock is
  // required even when the runtime is already at Full Speed.
  vmThread.setFileIOState(Ep128EmuArchiveDrop::directoryName(programFile),
                          true, true);

#ifdef WIN32
  // Always restore the original speed, including an unlimited 0% setting:
  // Windows has an explicit key-phase override to restore (even 0%).
  archiveAutoRunSpeedOverrideActive = true;
#else
  archiveAutoRunSpeedOverrideActive =
      (archiveAutoRunPreviousSpeedPercentage != 0U);
#endif
  vmThread.reset(true);
#ifdef WIN32
  // Configured 100% audio uses blocking PortAudio writes (WASAPI/MME).
  // Merely setting VMThread to No limit cannot outrun audio playback.
  // Suppress VM audio *only* during automated boot and keyboard injection;
  // keep the user's persisted sound configuration/device unchanged.
  vmThread.setAudioOutputEnabled(false);
#endif
  vmThread.setSpeedPercentage(0);
  if (typeid(vm) == typeid(Ep128::Ep128VM) && lockVMThread()) {
    static_cast<Ep128::Ep128VM&>(vm).setTapeMotorSpinUpDelayMs(0U);
    static_cast<Ep128::Ep128VM&>(vm).setFloppyStepSoundEnabled(false);
    static_cast<Ep128::Ep128VM&>(vm).setTapeQuietRelaySoundEnabled(false);
    unlockVMThread();
  }
  vmThread.pause(false);

  // Poll guest-frame progress while the cold Enterprise boots at unthrottled
  // Full Speed. archiveAutoRunStep() decides when the startup key is safe.
  Fl::add_timeout(0.020, &archiveAutoRunCallback, (void *) this);
}

bool Ep128EmuGUI::processDroppedArchive(const std::string& fileName)
{
#if !defined(__APPLE__) && !defined(_WIN32) && !defined(__linux__)
  (void) fileName;
  errorMessage("Archive Drag & Run is unavailable on this platform.");
  return false;
#else
  if (typeid(vm) != typeid(Ep128::Ep128VM)) {
    errorMessage("ZIP/RAR program Drag & Run currently requires "
                 "Enterprise emulation mode.");
    return false;
  }

  std::string newTempDirectory;
  std::vector<std::string> programs;
  std::string err;
#ifdef WIN32
  const std::string droppedExt=ep128emuLowerExtension(fileName);
  const bool directProgram=(droppedExt==".com"||droppedExt==".trn");
  if(directProgram) {
    programs.push_back(fileName);
  }
  else
#endif
  if (!Ep128EmuArchiveDrop::extractArchive(
          fileName, newTempDirectory, programs, err)) {
    errorMessage(err.c_str());
    return false;
  }

  if (programs.empty()) {
    Ep128EmuArchiveDrop::removeTemporaryDirectory(newTempDirectory);
    errorMessage("The dropped archive contains no COM or TRN program.");
    return false;
  }

  std::string selectedFile;
#ifdef WIN32
  if(directProgram)
    selectedFile=fileName;
  else
#endif
  if (!chooseArchiveProgram(newTempDirectory, programs, selectedFile)) {
    Ep128EmuArchiveDrop::removeTemporaryDirectory(newTempDirectory);
    return false;
  }

  bool useStandard128K = false;
  const std::string programDirectory =
#ifdef WIN32
      (directProgram ? Ep128EmuArchiveDrop::directoryName(selectedFile)
                     : newTempDirectory);
#else
      newTempDirectory;
#endif
  if (!chooseArchiveRunConfiguration(
          programDirectory, selectedFile, useStandard128K)) {
    Ep128EmuArchiveDrop::removeTemporaryDirectory(newTempDirectory);
    return false;
  }
  std::string launchFile(selectedFile);
#ifdef WIN32
  if(directProgram &&
     !Ep128EmuArchiveDrop::canLoadProgramByOriginalName(selectedFile)) {
    if(!Ep128EmuArchiveDrop::winStageProgram(
           selectedFile,newTempDirectory,launchFile,err)) {
      errorMessage(err.c_str());return false;
    }
  }
  else
#endif
  if (!Ep128EmuArchiveDrop::canLoadProgramByOriginalName(selectedFile)) {
    std::string aliasFile;
    if (!Ep128EmuArchiveDrop::createProgramAlias(
            selectedFile, aliasFile, err)) {
      Ep128EmuArchiveDrop::removeTemporaryDirectory(newTempDirectory);
      errorMessage(err.c_str());
      return false;
    }
    launchFile = aliasFile;
  }

  const std::string oldArchiveTemp = archiveTemporaryDirectory;

  try {
    if (useStandard128K)
      applyArchiveStandard128KConfiguration();

    // Drag & Run uses a VM-thread-only File I/O override. Do not mirror the
    // temporary extraction directory into the user's persistent/configured
    // File I/O settings: the running program still sees its companion files,
    // while the configured working directory remains exactly as the user set it.
    startArchiveAutoRun(launchFile);
  }
  catch (...) {
    if (useStandard128K && archiveTemporaryConfigActive) {
      try {
        rollbackArchiveTemporaryConfiguration();
      }
      catch (...) {
      }
    }
    Ep128EmuArchiveDrop::removeTemporaryDirectory(newTempDirectory);
    throw;
  }

  archiveTemporaryDirectory = newTempDirectory;
  if (!oldArchiveTemp.empty() && oldArchiveTemp != newTempDirectory)
    Ep128EmuArchiveDrop::removeTemporaryDirectory(oldArchiveTemp);
  return true;
#endif
}

void Ep128EmuGUI::processDroppedFiles(const std::string& fileList)
{
  std::string fileName;
  size_t start = 0;
  int fileCount = 0;
  while (start <= fileList.size()) {
    size_t end = fileList.find('\n', start);
    if (end == std::string::npos)
      end = fileList.size();
    std::string p = fileList.substr(start, end - start);
    if (!p.empty() && p[p.size() - 1] == '\r')
      p.resize(p.size() - 1);
    if (!p.empty()) {
      fileCount++;
      if (fileName.empty())
        fileName = p;
    }
    if (end >= fileList.size())
      break;
    start = end + 1;
  }
  if (fileCount != 1) {
    errorMessage("Please drop one file at a time.");
    return;
  }

  std::string ext = ep128emuLowerExtension(fileName);
  try {
    if (Ep128EmuArchiveDrop::isSupportedArchive(fileName)
#ifdef WIN32
        || ext == ".com" || ext == ".trn"
#endif
       ) {
      (void) processDroppedArchive(fileName);
    }
    else if (ext == ".cfg") {
      loadConfigFile(fileName, true);
    }
    else if (ext == ".tap" || ext == ".wav" || ext == ".aif" ||
             ext == ".aiff" || ext == ".au" || ext == ".snd" ||
             ext == ".tzx" || ext == ".cdt") {
      openTapeImageFile(fileName, true);
    }
    else if (ext == ".dsk" || ext == ".img" || ext == ".ima" ||
             ext == ".flp") {
      insertFloppyAImageFile(fileName, true);
    }
    else if (ext == ".ep128s" || ext == ".sna" || ext == ".z80") {
      loadSnapshotFile(fileName, true);
    }
    else {
      errorMessage("Unsupported dropped file type. Supported: ZIP/RAR "
                   "Enterprise programs, CFG, EP128S/SNA/Z80, "
                   "DSK/IMG/IMA/FLP, and tape images.");
    }
  }
  catch (std::exception& e) {
    errorMessage(e.what());
  }
}

void Ep128EmuGUI::droppedFileCallback(void *userData)
{
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(userData));
  std::string fileList = gui_.pendingDroppedFiles;
  gui_.pendingDroppedFiles.clear();
  if (!fileList.empty()) {
#ifdef WIN32


    ep128emuActivateWindowsDroppedFileWindow(gui_.mainWindow,
                                              gui_.emulatorWindow);
#endif
    gui_.processDroppedFiles(fileList);
  }
#ifdef __APPLE__
  ep128emuClearRememberedMacOSDragSourceApplication();
#endif
}

bool Ep128EmuGUI::browseAudioOutputFile(std::string& fileName)
{
  int fmt = audioRecordFormat;
  if (fmt < 0 || fmt > 2)
    fmt = 0;
  const char *pattern = "WAV PCM16 files\t*.wav";
  const char *title = "Record audio output to WAV PCM16";
  const char *ext = "wav";
  if (fmt == 1) {
    pattern = "FLAC lossless files\t*.flac";
    title = "Record audio output to FLAC lossless";
    ext = "flac";
  }
  else if (fmt == 2) {
    pattern = "MP3 VBR files\t*.mp3";
    title = "Record audio output to MP3 VBR High";
    ext = "mp3";
  }
  if (!browseFile(fileName, soundFileDirectory, pattern,
                  Fl_Native_File_Chooser::BROWSE_SAVE_FILE, title))
    return false;
  Ep128Emu::setFileNameExtension(fileName, ext);
  return true;
}

unsigned int Ep128EmuGUI::legacyFloppyFolderGroup() const
{
  if (typeid(vm) == typeid(CPC464::CPC464VM))
    return Ep128EmuDiskFolderHistory::CPC;
  if (typeid(vm) == typeid(TVC64::TVC64VM))
    return Ep128EmuDiskFolderHistory::TVC;
  return Ep128EmuDiskFolderHistory::Enterprise;
}

bool Ep128EmuGUI::browseDiskImage(std::string& fileName, unsigned int family,
                                  unsigned int drive, const char *pattern,
                                  const char *title)
{
  // The production SCons toolchain is intentionally pre-C++11: keep the
  // same commit-on-success contract without relying on lambda expressions.
  std::string& saved = diskImageFolderHistory.entry(family, drive);
  std::string directory(saved.empty() ? Ep128Emu::getEp128EmuHomeDirectory() : saved);
  if (!browseFile(fileName, directory, pattern,
                  Fl_Native_File_Chooser::BROWSE_FILE, title))
    return false;
  if (!directory.empty())
    saved = directory;
  return true;
}

int Ep128EmuGUI::showNativeFileChooser()
{
  Ep128EmuNativePicker::Gate::Show showing(nativePickerGate);
  if(!showing.owned()) return 1;
  // The host panel may block FLTK timers indefinitely. Fence the printer
  // producer without changing Pause/rewind state. A delegated guest panel
  // already has the worker waiting for its result; locking it would deadlock.
  struct ScopedVMFence {
    Ep128Emu::VMThread& worker;
    bool owned;
    explicit ScopedVMFence(Ep128Emu::VMThread& w) : worker(w), owned(false) {}
    ~ScopedVMFence() { if (owned) worker.unlock(); }
  } fence(vmThread);
  try {
    if (!browseFileWindowShowFlag && cbmMftEnabled && cbmMftPrinterEnabled &&
        typeid(vm)==typeid(Ep128::Ep128VM)) {
      if (exitFlag || guestFileIOPickerActive.load(std::memory_order_acquire) ||
          vmThread.lock(2000)!=0) {
        Ep128EmuDiagnostic::event("NATIVE_PICKER", "Printer VM fence unavailable; chooser declined");
        return 1;
      }
      fence.owned=true;
      updateCbmPrinterAudio(false);
    }
    return browseFileWindow->show();
  } catch (...) { return -1; }
}

bool Ep128EmuGUI::browseFile(std::string& fileName, std::string& dirName,
                             const char *pattern, int type, const char *title,
                             bool confirmOverwrite)
{
  // Reserve the chooser before any configuration or result access.
  Ep128EmuNativePicker::Gate::Lease lease(nativePickerGate);
  if(!lease.owned()) {
    fileName.clear();
    Ep128EmuDiagnostic::event("NATIVE_PICKER","Concurrent request declined; retry after closing chooser");
    return false;
  }
  bool    retval = false;
  bool    lockFlag = false;
  try {
#ifdef WIN32
    uintptr_t currentThreadID = uintptr_t(GetCurrentThreadId());
#else
    uintptr_t currentThreadID = uintptr_t(pthread_self());
#endif
    if (currentThreadID != mainThreadID) {
      Fl::lock();
      lockFlag = true;
    }
    browseFileWindow->type(type);
    browseFileWindow->options(
        type == Fl_Native_File_Chooser::BROWSE_SAVE_FILE && confirmOverwrite
            ? Fl_Native_File_Chooser::SAVEAS_CONFIRM
            : Fl_Native_File_Chooser::NO_OPTIONS);
    browseFileWindow->title(title);
#ifdef WIN32
    // A shared chooser must not carry another dialog's filter selection.
    const char *previousPattern = browseFileWindow->filter();
    if ((type == Fl_Native_File_Chooser::BROWSE_FILE ||
         type == Fl_Native_File_Chooser::BROWSE_SAVE_FILE) && pattern &&
        (!previousPattern || std::strcmp(previousPattern, pattern) != 0))
      browseFileWindow->filter_value(0);
#endif
    browseFileWindow->filter(pattern);
    browseFileWindow->directory(dirName.c_str());
    if (type != Fl_Native_File_Chooser::BROWSE_DIRECTORY &&
        type != Fl_Native_File_Chooser::BROWSE_MULTI_DIRECTORY &&
        type != Fl_Native_File_Chooser::BROWSE_SAVE_DIRECTORY) {
      std::string tmp;
      std::string tmp2;
      Ep128Emu::splitPath(fileName, tmp2, tmp);
#if !(defined(WIN32) || defined(__APPLE__))
      if (dirName.length() > 0) {
        tmp2 = dirName;
        if (dirName[dirName.length() - 1] != '/' &&
            dirName[dirName.length() - 1] != '\\') {
          tmp2 += '/';
        }
        tmp2 += tmp;
        tmp = tmp2;
      }
#endif
#ifdef WIN32
      if ((type == Fl_Native_File_Chooser::BROWSE_FILE ||
           type == Fl_Native_File_Chooser::BROWSE_SAVE_FILE) &&
          !dirName.empty()) {
        // Give each dialog its own absolute start folder, overriding Windows history.
        char absoluteDirectory[4096] = {};
        fl_filename_absolute(absoluteDirectory, sizeof(absoluteDirectory),
                             dirName.c_str());
        tmp2 = absoluteDirectory;
        if (tmp2.empty() || tmp2.size() >= sizeof(absoluteDirectory) - 1)
          throw Ep128Emu::Exception("Invalid or too long dialog directory");
        if (tmp2[tmp2.length() - 1] != '/' &&
            tmp2[tmp2.length() - 1] != '\\')
          tmp2 += '\\';
        if (tmp.empty()) {
          if (type == Fl_Native_File_Chooser::BROWSE_FILE)
            tmp = Ep128Emu::windowsOpenFileMask(pattern, browseFileWindow->filter_value());
          else
            tmp = "untitled";  // A directory-only preset opens its parent on Windows.
        }
        tmp2 += tmp;
        tmp = tmp2;
        browseFileWindow->directory((const char *) 0);
      }
#endif
      browseFileWindow->preset_file(tmp.c_str());
    }
    else {
      browseFileWindow->preset_file((char *) 0);
    }
    fileName.clear();
    browseFileStatus = 1;
#if defined(LINUX_FLTK_VERSION) && (LINUX_FLTK_VERSION >= 10303)
    // work around buggy GTK file chooser introduced in FLTK 1.3.3
    // not sending FL_UNFOCUS event to the emulator window
    handleFLTKEvent(this, FL_UNFOCUS);
#endif
    if (currentThreadID != mainThreadID) {
      browseFileWindowShowFlag = true;
      do {
        Fl::unlock();
        lockFlag = false;
        updateDisplay();
        Fl::lock();
        lockFlag = true;
      } while (browseFileWindowShowFlag);
    }
    else {
      browseFileStatus = showNativeFileChooser();
    }
    if (browseFileStatus < 0) {
      const char  *s = browseFileWindow->errmsg();
      if (s == (char *) 0 || s[0] == '\0')
        s = "error selecting file";
      std::string tmp(s);
      if (currentThreadID != mainThreadID) {
        Fl::unlock();
        lockFlag = false;
      }
      errorMessage(tmp.c_str());
      if (currentThreadID != mainThreadID) {
        Fl::lock();
        lockFlag = true;
      }
    }
    else if (browseFileStatus == 0) {
      const char  *s = browseFileWindow->filename();
      if (s != (char *) 0) {
        fileName = s;
        Ep128Emu::stripString(fileName);
        std::string tmp;
        Ep128Emu::splitPath(fileName, dirName, tmp);
        retval = true;
      }
    }
    if (currentThreadID != mainThreadID) {
      Fl::unlock();
      lockFlag = false;
    }
  }
  catch (std::exception& e) {
    if (lockFlag)
      Fl::unlock();
    fileName.clear();
    errorMessage(e.what());
  }
  return retval;
}

void Ep128EmuGUI::writeFile(Ep128Emu::File& f, const char *fileName)
{
  if (!config.compressFiles) {
    f.writeFile(fileName);
    return;
  }
  try {
    mainWindow->label("Compressing file...");
    mainWindow->cursor(FL_CURSOR_WAIT);
    Fl::redraw();
    // should actually use Fl::flush() here, but only Fl::wait() does
    // correctly update the display
    Fl::wait(0.0);
    f.writeFile(fileName, false, true);
  }
  catch (...) {
    mainWindow->label(&(windowTitleBuf[0]));
    mainWindow->cursor(!(displayMode & 1) ? FL_CURSOR_DEFAULT : FL_CURSOR_NONE);
    throw;
  }
  mainWindow->label(&(windowTitleBuf[0]));
  mainWindow->cursor(!(displayMode & 1) ? FL_CURSOR_DEFAULT : FL_CURSOR_NONE);
}

void Ep128EmuGUI::setSnapshotRuntimeMemoryActive(bool active)
{
  if (snapshotRuntimeMemoryActive == active)
    return;
  snapshotRuntimeMemoryActive = active;
  if (machineConfigWindow && machineConfigWindow->shown())
    machineConfigWindow->updateWindow();
}

void Ep128EmuGUI::applyEmulatorConfiguration(bool updateWindowFlag_,
                                               bool explicitFileIOChange,
                                               bool preserveRuntimeFileIO)
{
  bool memoryConfigurationApplied = false;
  if (lockVMThread()) {
    try {
      bool    processPriorityChanged_ = config.vmProcessPriorityChanged;
      bool    memoryConfigurationChanged_ = config.memoryConfigurationChanged;
      bool    updateMenuFlag_ =
          config.soundSettingsChanged | processPriorityChanged_;
      // EXOS selects its default device at boot. Compare the final setting
      // with the live VM under the lock, not with intermediate checkbox events.
      const bool fileIOChanged =
          explicitFileIOChange && config.vmConfigurationChanged &&
          typeid(vm) == typeid(Ep128::Ep128VM) &&
          vm.getIsFileIOEnabled() != config.vm.enableFileIO;
      updateMenuFlag_ = updateMenuFlag_ || fileIOChanged;
      if (config.fileioSettingsChanged || explicitFileIOChange ||
          (memoryConfigurationChanged_ && typeid(vm) == typeid(Ep128::Ep128VM)))
        vmThread.invalidateQueuedFileIOStateLocked();
      if (fileIOChanged) {
        // A cold reset must not leave the archive auto-typing its old LOAD
        // command into the new machine state. Keep the mounted directory
        // itself alive until an explicit directory/configuration transition.
        const bool autoRunActive =
            (archiveAutoRunPhase >= 0 || archiveAutoRunKeyCode >= 0 ||
             archiveAutoRunShift);
        if (autoRunActive) {
          Fl::remove_timeout(&archiveAutoRunCallback, (void *) this);
          archiveAutoRunPhase = -1;
          archiveAutoRunPosition = 0;
          archiveAutoRunKeyCode = -1;
          archiveAutoRunShift = false;
          vmThread.resetKeyboardLocked();
        }
        restoreArchiveAutoRunSpeed();
      }
#ifdef ENABLE_MIDI_PORT
      // Live MIDI is external I/O and cannot be restored from snapshots.
      // Evict old frame history before opening/closing an actual device,
      // including a filter change that reopens the input stream.
      if (config.midiSettingsChanged &&
          typeid(vm) == typeid(Ep128::Ep128VM) &&
          (config.sound.midiDevice >= 0 ||
           static_cast<Ep128::Ep128VM&>(vm).getIsMIDIDeviceActive()))
        vmThread.clearRewindHistoryLocked();
#endif
      // Non-FILE dialog and quick timing changes must not publish the
      // persistent FILE setting over an archive/session-only runtime owner.
      config.applySettings(preserveRuntimeFileIO && !explicitFileIOChange &&
                           !memoryConfigurationChanged_ &&
                           !config.fileioSettingsChanged);
      if (fileIOChanged && !memoryConfigurationChanged_) {
        // A RAM/ROM change already cold-boots the machine. A FILE: change
        // alone must preserve the current (possibly snapshot-loaded) ROMs.
        try {
          vm.reset(true);
        }
        catch (...) {
          vm.setEnableFileIO(!config.vm.enableFileIO);
          config.vmConfigurationChanged = true;
          throw;
        }
        vmThread.clearRewindHistoryLocked();
      }
      // Physical relay mechanics are a real-time-only option. At every
      // other requested speed, including No limit, use stock tape timing.
      if (typeid(vm) == typeid(Ep128::Ep128VM))
        static_cast<Ep128::Ep128VM&>(vm).setTapeMotorSpinUpDelayMs(
            getEffectiveTapeMotorSpinUpDelayMs());
      if (typeid(vm) == typeid(Ep128::Ep128VM))
        // Mechanical click filtering must never alter real motor timing.
        static_cast<Ep128::Ep128VM&>(vm).setTapeRelayReleaseDelayMs(100U);
      applyFloppyStepSoundLocked();
      applyTapeRelaySoundLocked();
      memoryConfigurationApplied = memoryConfigurationChanged_;
      {
        Ep128Emu::VideoDisplay::DisplayParameters dp(display.getDisplayParameters());
        if (dp.pixelPerfect != pixelPerfectEnabled) {
          dp.pixelPerfect = pixelPerfectEnabled;
          display.setDisplayParameters(dp);
        }
      }
#ifdef __APPLE__
      if (processPriorityChanged_)
        vmThread.setHostThreadPriority(config.vm.processPriority);
#endif
#ifdef __APPLE__
      // CoreAudio uses a non-blocking SPSC ring: apply the explicit speed.
      vmThread.setSpeedPercentage(int(config.vm.speedPercentage));
#else
      // PortAudio can pace Windows at 100% with sound enabled. Keep this
      // host timing choice separate from logical speed for rewind capture:
      // 100% MUST retain history, while genuine No limit (0) MUST NOT.
      const bool audioClockDriven = (config.vm.speedPercentage == 100U &&
                                    config.sound.enabled);
      vmThread.setSpeedPercentage(int(config.vm.speedPercentage),
                                  audioClockDriven);
#endif
      if (config.joystickSettingsChanged) {
        joystickInput.setConfiguration(config.joystick);
        config.joystickSettingsChanged = false;
      }
      if (updateWindowFlag_) {
        if (diskConfigWindow->shown() && typeid(vm)!=typeid(ZX128::ZX128VM))
          diskConfigWindow->updateWindow();
        if (displaySettingsWindow->shown())
          displaySettingsWindow->updateWindow();
        if (keyboardConfigWindow->shown())
          keyboardConfigWindow->updateWindow();
        if (soundSettingsWindow->shown())
          soundSettingsWindow->updateWindow();
        if (machineConfigWindow->shown())
          machineConfigWindow->updateWindow();
        if (debugWindow->shown())
          debugWindow->updateWindow();
      }
      if (updateMenuFlag_)
        updateMenu();
      updateDisplay_windowSize();
    }
    catch (...) {
      unlockVMThread();
      throw;
    }
    unlockVMThread();
  }
  else if (explicitFileIOChange) {
    throw Ep128Emu::Exception("cannot lock virtual machine to apply FILE configuration");
  }
  // Updating FLTK windows while the VM lock is held can re-enter GUI paths.
  // Publish the runtime/base authority change only after the VM is released.
  if (memoryConfigurationApplied)
    setSnapshotRuntimeMemoryActive(false);
}

static const char *ep128emuFixedShortcutConflict(int key, int modifiers)
{
  struct FixedShortcut {
    int key;
    int modifiers;
    const char *name;
  };
  static const FixedShortcut fixed[] = {
    { '1', FL_ALT, "Speed 10% (Option+1)" },
    { '2', FL_ALT, "Speed 25% (Option+2)" },
    { '3', FL_ALT, "Speed 50% (Option+3)" },
    { '4', FL_ALT, "Speed 100% alternate (Option+4)" },
    { '5', FL_ALT, "Speed 200% (Option+5)" },
    { '6', FL_ALT, "Speed 400% (Option+6)" },
    { FL_F + 9,  FL_SHIFT, "Display settings (Shift+F9)" },
    { FL_F + 10, FL_SHIFT, "Machine settings (Shift+F10)" },
    { FL_F + 11, FL_SHIFT, "Reset machine configuration (Shift+F11)" },
    { FL_F + 12, FL_SHIFT, "Quit (Shift+F12)" },
    { FL_Page_Down, 0, "Quick configuration 1 (PageDown)" },
    { FL_Page_Up,   0, "Quick configuration 2 (PageUp)" },
    { FL_KP + '0', 0, "Open tape (KP0)" },
    { FL_KP + '1', 0, "Tape stop (KP1)" },
    { FL_KP + '3', 0, "Tape play (KP3)" },
    { FL_KP + '4', 0, "Tape rewind (KP4)" },
    { ',', FL_ALT, "Previous tape marker (Option+Comma)" },
    { '.', FL_ALT, "Next tape marker (Option+Period)" },
    { 'b', FL_ALT, "Debugger (Option+B)" },
    { 'c', FL_ALT, "Screenshot alternate (Option+C)" },
    { 'd', FL_ALT, "Floppy configuration (Option+D)" },
    { 'f', FL_ALT, "Working directory (Option+F)" },
    { 'i', FL_ALT, "Keyboard map (Option+I)" },
    { 'k', FL_ALT, "Stop demo (Option+K)" },
    { 'l', FL_ALT, "Load file (Option+L)" },
    { 'o', FL_ALT, "Tape stop (Option+O)" },
    { 'p', FL_ALT, "Tape play (Option+P)" },
    { 'q', FL_ALT, "Load configuration (Option+Q)" },
    { 'r', FL_ALT, "Tape rewind (Option+R)" },
    { 's', FL_ALT, "Save snapshot (Option+S)" },
    { 't', FL_ALT, "Open tape (Option+T)" },
    { 'u', FL_ALT, "Sound settings (Option+U)" }
#ifdef ENABLE_A02_2DFX
    ,{ 'x', FL_ALT, "2DFX toggle (Option+X)" }
#endif
  };
  for (size_t i = 0; i < sizeof(fixed) / sizeof(fixed[0]); i++) {
    if (fixed[i].key == key && fixed[i].modifiers == modifiers) {
#ifdef __APPLE__
      return fixed[i].name;
#else
      // This legacy conflict table uses macOS names. Convert only the
      // user-facing message; FL_ALT and all actual mappings stay unchanged.
      static std::string hostLabel;
      hostLabel = fixed[i].name;
      size_t pos = hostLabel.find("Option+");
      if (pos != std::string::npos)
        hostLabel.replace(pos, 7, "Alt+");
      return hostLabel.c_str();
#endif
    }
  }
  return (const char *) 0;
}

bool Ep128EmuGUI::setApplicationShortcuts(const std::string *values,
                                           std::string& error)
{
  int keys[EP_SC_COUNT];
  int mods[EP_SC_COUNT];
  std::string canonical[EP_SC_COUNT];

  error.clear();
  for (int i = 0; i < EP_SC_COUNT; i++) {
    std::string parseError;
    if (!ep128emuParseAppShortcutForAction(i, values[i], keys[i], mods[i],
                                  canonical[i], parseError)) {
      error = std::string(ep128emuAppShortcutName(i)) + ": " + parseError;
      return false;
    }
    if (!keys[i]) continue; // unassigned optional action
    const char *fixed = ep128emuFixedShortcutConflict(keys[i], mods[i]);
    if (fixed) {
      error = std::string(ep128emuAppShortcutName(i)) +
              ": shortcut conflicts with fixed application command: " + fixed;
      return false;
    }
    for (int j = 0; j < i; j++) {
      if (keys[j] == keys[i] && mods[j] == mods[i]) {
        error = std::string("Shortcut conflict: ") +
                ep128emuAppShortcutName(j) + " and " +
                ep128emuAppShortcutName(i) + " both use " + canonical[i] + ".";
        return false;
      }
    }
  }

  // Shift + a plain timeline key is already reserved for a coarse jump.
  for (int i = EP_SC_FILE_DEFAULT; i <= EP_SC_DISK_DEFAULT; ++i) {
    if (keys[i] && mods[i] == FL_SHIFT &&
        ((mods[EP_SC_PREVIOUS_FRAME] == 0 && keys[i] == keys[EP_SC_PREVIOUS_FRAME]) ||
         (mods[EP_SC_NEXT_FRAME] == 0 && keys[i] == keys[EP_SC_NEXT_FRAME]))) {
      error = std::string(ep128emuAppShortcutName(i)) +
              ": shortcut conflicts with coarse Frame Navigation.";
      return false;
    }
  }
  for (int i = 0; i < EP_SC_COUNT; i++) {
    appShortcutStrings[i] = canonical[i];
    appShortcutKeys[i] = keys[i];
    appShortcutModifiers[i] = mods[i];
  }
  appShortcutPressedMask = 0U;
  Fl::remove_timeout(&nextFrameRepeatCallback, (void *) this);
  Fl::remove_timeout(&previousFrameRepeatCallback, (void *) this);
  refreshApplicationShortcutMenus();
  return true;
}

void Ep128EmuGUI::resetApplicationShortcuts()
{
  std::string values[EP_SC_COUNT];
  for (int i = 0; i < EP_SC_COUNT; i++)
    values[i] = ep128emuAppShortcutDefault(i);
  std::string error;
  (void) setApplicationShortcuts(values, error);
}

void Ep128EmuGUI::refreshApplicationShortcutMenus()
{
  if (!mainMenuBar)
    return;
  for (int i = 0; i < EP_SC_COUNT; i++) {
    int menuIndex = -1;
    if (i == EP_SC_NEXT_FRAME) {
      menuIndex = ep128emuFindMenuIndexByCallback(
          mainMenuBar, &menuCallback_Machine_NextFrame);
    }
    else if (i == EP_SC_PREVIOUS_FRAME) {
      menuIndex = ep128emuFindMenuIndexByCallback(
          mainMenuBar, &menuCallback_Machine_PreviousFrame);
    }
    else if (i == EP_SC_OLDEST_FRAME) {
      menuIndex = ep128emuFindMenuIndexByCallback(
          mainMenuBar, &menuCallback_Machine_OldestFrame);
    }
    else if (i == EP_SC_LATEST_FRAME) {
      menuIndex = ep128emuFindMenuIndexByCallback(
          mainMenuBar, &menuCallback_Machine_LatestFrame);
    }
    else {
      menuIndex = mainMenuBar->find_index(ep128emuAppShortcutMenuPath(i));
    }
    if (menuIndex < 0)
      continue;

    Fl_Menu_Item *mm =
        const_cast<Fl_Menu_Item *>(mainMenuBar->menu() + menuIndex);
    if ((i == EP_SC_NEXT_FRAME || i == EP_SC_PREVIOUS_FRAME ||
         i == EP_SC_OLDEST_FRAME || i == EP_SC_LATEST_FRAME) &&
        appShortcutModifiers[i] == 0) {
      // Unmodified timeline-navigation keys are deliberately pause-local.
      // Registering them with FLTK would make the menu consume them while the
      // emulated machine is running. Their visible shortcut hints therefore
      // live in the menu label instead of shortcut().
      mm->shortcut(0);
    }
    else {
      mm->shortcut(ep128emuMakeFLTKShortcut(appShortcutKeys[i],
                                            appShortcutModifiers[i]));
    }

    if (i == EP_SC_NEXT_FRAME || i == EP_SC_PREVIOUS_FRAME) {
      const bool isPrevious = (i == EP_SC_PREVIOUS_FRAME);
      const std::string label = ep128emuTimelineMenuLabel(
          (isPrevious ? "1 frame backward" : "1 frame forward"),
          appShortcutKeys[i], appShortcutModifiers[i]);
      mainMenuBar->replace(menuIndex, label.c_str());
    }
    else if (i == EP_SC_OLDEST_FRAME || i == EP_SC_LATEST_FRAME) {
      const bool isOldest = (i == EP_SC_OLDEST_FRAME);
      const std::string label = ep128emuTimelineMenuLabel(
          (isOldest ? "Oldest frame" : "Latest frame"),
          appShortcutKeys[i], appShortcutModifiers[i]);
      mainMenuBar->replace(menuIndex, label.c_str());
    }
  }

  {
    const int i = EP_SC_PREVIOUS_FRAME;
    const int menuIndex = ep128emuFindMenuIndexByCallback(
        mainMenuBar, &menuCallback_Machine_Previous100);
    if (menuIndex >= 0) {
      const std::string label = ep128emuCoarseTimelineMenuLabel(
          "100 frames backward",
          appShortcutKeys[i], appShortcutModifiers[i]);
      mainMenuBar->replace(menuIndex, label.c_str());
    }
  }
  {
    const int i = EP_SC_NEXT_FRAME;
    const int menuIndex = ep128emuFindMenuIndexByCallback(
        mainMenuBar, &menuCallback_Machine_Next100);
    if (menuIndex >= 0) {
      const std::string label = ep128emuCoarseTimelineMenuLabel(
          "100 frames forward",
          appShortcutKeys[i], appShortcutModifiers[i]);
      mainMenuBar->replace(menuIndex, label.c_str());
    }
  }

  mainMenuBar->redraw();
}

void Ep128EmuGUI::nextFrameRepeatCallback(void *userData)
{
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(userData));
  const uint32_t mask = (uint32_t(1U) << EP_SC_NEXT_FRAME);
  if (!(gui_.appShortcutPressedMask & mask))
    return;
  Ep128Emu::VMThread::VMThreadStatus vmThreadStatus(gui_.vmThread);
  if (!vmThreadStatus.isPaused) {
    gui_.appShortcutPressedMask &= ~mask;
    return;
  }

  gui_.menuCallback_Machine_NextFrame((Fl_Widget *) 0, (void *) &gui_);

  // 25 frame steps per second while held. This is deliberately slower than
  // normal PAL playback but substantially faster and more responsive than
  // relying on the host keyboard repeat rate.
  Fl::repeat_timeout(0.04, &nextFrameRepeatCallback, userData);
}

void Ep128EmuGUI::previousFrameRepeatCallback(void *userData)
{
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(userData));
  const uint32_t mask = (uint32_t(1U) << EP_SC_PREVIOUS_FRAME);
  if (!(gui_.appShortcutPressedMask & mask))
    return;
  Ep128Emu::VMThread::VMThreadStatus vmThreadStatus(gui_.vmThread);
  if (!vmThreadStatus.isPaused) {
    gui_.appShortcutPressedMask &= ~mask;
    return;
  }

  gui_.menuCallback_Machine_PreviousFrame((Fl_Widget *) 0, (void *) &gui_);

  // Match held Next Frame: 25 reverse steps per second after the initial
  // 200 ms hold delay.
  Fl::repeat_timeout(0.04, &previousFrameRepeatCallback, userData);
}

void Ep128EmuGUI::syncTimelineKeyState(int shortcutIndex, bool pressed)
{
  if (shortcutIndex != EP_SC_NEXT_FRAME &&
      shortcutIndex != EP_SC_PREVIOUS_FRAME &&
      shortcutIndex != EP_SC_OLDEST_FRAME &&
      shortcutIndex != EP_SC_LATEST_FRAME)
    return;

  int guestKey = config.convertKeyCode(appShortcutKeys[shortcutIndex]);
  if (guestKey < 0)
    return;

  try {
    // Even when this physical key is consumed as a paused host-navigation
    // shortcut, keep VMThread's current host-input shadow accurate. While
    // paused this never mutates the historical guest state; Resume applies
    // the shadow as the new branch input state.
    vmThread.setKeyboardState(uint8_t(guestKey), pressed);
  }
  catch (std::exception& e) {
    errorMessage(e.what());
  }
}

bool Ep128EmuGUI::handleApplicationShortcut(int keyCode, bool isKeyPress)
{
  int normalizedKey = keyCode;
  if (normalizedKey >= 'A' && normalizedKey <= 'Z')
    normalizedKey = normalizedKey - 'A' + 'a';
  int modifiers = Fl::event_state() & (FL_SHIFT | FL_CTRL | FL_ALT | FL_META);

  if (!isKeyPress) {
    bool consumed = false;
    for (int i = 0; i < EP_SC_COUNT; i++) {
      const uint32_t mask = uint32_t(1U) << i;
      bool releasedShortcutKey =
          ((appShortcutPressedMask & mask) &&
           appShortcutKeys[i] == normalizedKey);
#ifdef __APPLE__
      // FLTK's Cocoa keysym for shifted punctuation follows the translated
      // character (charactersIgnoringModifiers still includes Shift). For
      // pause-local frame keys, use physical key state as the authoritative
      // release test so e.g. Hungarian Shift+Comma cannot leave the host
      // shortcut pressed-mask stuck.
      if (!releasedShortcutKey && (appShortcutPressedMask & mask) &&
          (i == EP_SC_NEXT_FRAME || i == EP_SC_PREVIOUS_FRAME) &&
          !Fl::event_key(appShortcutKeys[i]))
        releasedShortcutKey = true;
#endif
      if (releasedShortcutKey) {
        syncTimelineKeyState(i, false);
        appShortcutPressedMask &= ~mask;
        if (i == EP_SC_NEXT_FRAME)
          Fl::remove_timeout(&nextFrameRepeatCallback, (void *) this);
        else if (i == EP_SC_PREVIOUS_FRAME)
          Fl::remove_timeout(&previousFrameRepeatCallback, (void *) this);
        consumed = true;
      }
    }
    if (consumed)
      return true;
  }

  // Shift + the unmodified pause-local frame keys performs a coarse jump
  // through already recorded rewind history. Keep this derived from the
  // configured plain frame keys rather than introducing two more configurable
  // shortcuts: if Previous/Next are remapped, Shift follows the remap.
  if (modifiers == FL_SHIFT) {
    const int previousKey = appShortcutKeys[EP_SC_PREVIOUS_FRAME];
    const int nextKey = appShortcutKeys[EP_SC_NEXT_FRAME];
    const bool previousEnabled =
        (appShortcutModifiers[EP_SC_PREVIOUS_FRAME] == 0);
    const bool nextEnabled =
        (appShortcutModifiers[EP_SC_NEXT_FRAME] == 0);
    const bool previousPhysicalDown =
        (previousEnabled && Fl::event_key(previousKey));
    const bool nextPhysicalDown =
        (nextEnabled && Fl::event_key(nextKey));
    const int jumpDirection = ep128emuPauseLocalFrameJumpDirection(
        normalizedKey, modifiers, previousKey, nextKey,
        previousEnabled, nextEnabled,
        previousPhysicalDown, nextPhysicalDown);
    const int frameIndex =
        (jumpDirection < 0 ? EP_SC_PREVIOUS_FRAME :
         (jumpDirection > 0 ? EP_SC_NEXT_FRAME : -1));

    if (frameIndex >= 0) {
      if (!isKeyPress)
        return false;       // running key-down belonged to the guest

      Ep128Emu::VMThread::VMThreadStatus vmThreadStatus(vmThread);
      if (!vmThreadStatus.isPaused)
        return false;       // preserve Shift+key as a guest key while running

      const uint32_t mask = uint32_t(1U) << frameIndex;
      if (appShortcutPressedMask & mask)
        return true;        // ignore platform auto-repeat
      syncTimelineKeyState(frameIndex, true);
      appShortcutPressedMask |= mask;

      if (frameIndex == EP_SC_PREVIOUS_FRAME) {
        if (!oldAudioRecordingFlag && !oldVideoRecordingFlag)
          (void) vmThread.rewindFrames(100);
      }
      else {
        (void) vmThread.advanceRecordedFrames(100);
      }
      return true;
    }
  }

  for (int i = 0; i < EP_SC_COUNT; i++) {
    if (!appShortcutKeys[i] || appShortcutKeys[i] != normalizedKey ||
        appShortcutModifiers[i] != modifiers)
      continue;

    // The guest owns the key when the optional Enterprise action is unavailable.
    // Key-up for an accepted key-down has already been consumed above.
    if (ep128emuAppShortcutOptional(i) &&
        (!isKeyPress || typeid(vm) != typeid(Ep128::Ep128VM) ||
         !config.vm.enableFileIO))
      continue;

    // A Spectrum-only shortcut must not swallow a guest key on other machines.
    if (i == EP_SC_ZX_NMI && typeid(vm) != typeid(ZX128::ZX128VM))
      continue;
    if (i == EP_SC_2DFX_SPRITES) {
#ifdef ENABLE_A02_2DFX
      if (!a02Enabled || (typeid(vm) != typeid(Ep128::Ep128VM) &&
                          typeid(vm) != typeid(TVC64::TVC64VM)))
        continue;
#else
      continue;
#endif
    }
    const bool pauseLocalTimelineNavigation =
        ((i == EP_SC_NEXT_FRAME || i == EP_SC_PREVIOUS_FRAME ||
          i == EP_SC_OLDEST_FRAME || i == EP_SC_LATEST_FRAME) &&
         appShortcutModifiers[i] == 0);
    uint32_t mask = uint32_t(1U) << i;
    if (pauseLocalTimelineNavigation) {
      if (!isKeyPress) {
        // The pressed-mask loop above has already consumed key-up when
        // key-down was a host shortcut. Reaching here means key-down belonged
        // to the emulated machine, so key-up must follow the same route even
        // if Pause changed in between.
        if (!ep128emuPauseLocalFrameStepConsumesEvent(false, false, false))
          return false;
      }
      else {
        Ep128Emu::VMThread::VMThreadStatus vmThreadStatus(vmThread);
        if (!ep128emuPauseLocalFrameStepConsumesEvent(
                true, vmThreadStatus.isPaused, false)) {
          // Plain timeline keys remain ordinary emulated keys while running.
          continue;
        }
        syncTimelineKeyState(i, true);
      }
    }

    if (!isKeyPress) {
      appShortcutPressedMask &= ~mask;
      return true;
    }
    if (appShortcutPressedMask & mask) {
      // Ignore platform key-repeat for all application commands, including
      // Next/Previous Frame use their own deterministic timers, so stepping
      // speed is independent of macOS keyboard repeat settings and cannot
      // double-trigger from both sources.
      return true;
    }

    appShortcutPressedMask |= mask;
    if (i == EP_SC_NEXT_FRAME) {
      Fl::remove_timeout(&nextFrameRepeatCallback, (void *) this);
      Fl::add_timeout(0.20, &nextFrameRepeatCallback, (void *) this);
    }
    else if (i == EP_SC_PREVIOUS_FRAME) {
      Fl::remove_timeout(&previousFrameRepeatCallback, (void *) this);
      Fl::add_timeout(0.20, &previousFrameRepeatCallback, (void *) this);
    }

    switch (i) {
    case EP_SC_DISPLAY_CYCLE:
      menuCallback_Options_DpyMode((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_PAUSE:
      menuCallback_Machine_Pause((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_RESET:
      menuCallback_Machine_Reset((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_SCREENSHOT:
      menuCallback_File_Screenshot((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_TAPE_FORCE_TOGGLE:
      menuCallback_Machine_TapeForce((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_ZX_NMI:
      menuCallback_Machine_NMI((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_2DFX_SPRITES:
#ifdef ENABLE_A02_2DFX
      menuCallback_Machine_TwoDFXSprites((Fl_Widget *) 0, (void *) this);
#endif
      break;
    case EP_SC_TRDOS_ENTER:
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
      menuCallback_Machine_BetaDiskEnterDOS((Fl_Widget *) 0, (void *) this);
#endif
      break;
    case EP_SC_FORCE_RESET:
      menuCallback_Machine_ColdReset((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_QUICK_SAVE:
      menuCallback_File_QSSave((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_QUICK_LOAD:
      menuCallback_File_QSLoad((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_NEXT_FRAME:
      menuCallback_Machine_NextFrame((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_PREVIOUS_FRAME:
      menuCallback_Machine_PreviousFrame((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_OLDEST_FRAME:
      menuCallback_Machine_OldestFrame((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_LATEST_FRAME:
      menuCallback_Machine_LatestFrame((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_DEMO_START:
      menuCallback_File_RecordDemo((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_AUDIO_START:
      menuCallback_File_RecordSound((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_AUDIO_STOP:
      menuCallback_File_StopSndRecord((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_VIDEO_START:
      menuCallback_File_RecordVideo((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_VIDEO_STOP:
      menuCallback_File_StopAVIRecord((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_REPLACE_DRIVE_A:
      menuCallback_Options_FloppyRpA((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_SPEED_100:
      menuCallback_Machine_Speed_100((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_SPEED_NOLIMIT:
      menuCallback_Machine_FullSpeed((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_FILE_DEFAULT:
      menuCallback_Options_DefaultFILE((Fl_Widget *) 0, (void *) this);
      break;
    case EP_SC_DISK_DEFAULT:
      menuCallback_Options_DefaultDISK((Fl_Widget *) 0, (void *) this);
      break;
    default:
      break;
    }
    return true;
  }
  return false;
}

#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
static void ep128emuSetMenuItemEnabled(Fl_Menu_Bar *bar,
                                       const char *path, bool enabled)
{
  const Fl_Menu_Item *item = bar->find_item(path);
  if (!item) return;
  Fl_Menu_Item *menu = const_cast<Fl_Menu_Item *>(item);
  if (enabled) menu->activate();
  else menu->deactivate();
}
#endif

void Ep128EmuGUI::updateMenu()
{
  if (typeid(vm) == typeid(Ep128::Ep128VM)) {
    const char *paths[] = {"Options/Default device/FILE:", "Options/Default device/DISK:"};
    for (unsigned i = 0; i < 2; ++i) {
      const Fl_Menu_Item *item = mainMenuBar->find_item(paths[i]);
      if (item) {
        Fl_Menu_Item *m = const_cast<Fl_Menu_Item *>(item);
        if (config.vm.enableFileIO) m->activate(); else m->deactivate();
      }
    }
  }
  const Fl_Menu_Item *printerFastItem=mainMenuBar->find_item("Machine/Printer/Fast printing");
  if(printerFastItem){Fl_Menu_Item* item=const_cast<Fl_Menu_Item*>(printerFastItem);if(escpPrinterFast)item->set();else item->clear();}
  const Fl_Menu_Item *printerSoundItem =
      mainMenuBar->find_item("Options/Sound/Printer sound (CBM-MFT and Epson)");
  if (printerSoundItem) {
    Fl_Menu_Item *item=const_cast<Fl_Menu_Item *>(printerSoundItem);
    if (cbmPrinterSoundEnabled) item->set();
    else item->clear();
  }
  const Fl_Menu_Item *screenshotSoundItem =
      mainMenuBar->find_item("Options/Sound/Screenshot confirmation sound");
  if (screenshotSoundItem) {
    Fl_Menu_Item *item = const_cast<Fl_Menu_Item *>(screenshotSoundItem);
    if (screenshotSoundEnabled) item->set();
    else item->clear();
  }
  // "Machine/Speed/No limit"
  if (config.vm.speedPercentage == 0U || basicHostSpeedActive)
    getMenuItem(3).set();
  else
    getMenuItem(3).clear();
  // "File/Record audio/Stop"
  if (config.sound.file.length() > 0)
    getMenuItem(1).activate();
  else
    getMenuItem(1).deactivate();
  updatePixelPerfectMenuLabel();
#ifdef ENABLE_A02_2DFX
  const Fl_Menu_Item *twoDFXItem =
      mainMenuBar->find_item("Machine/2DFX/Enabled");
  if (twoDFXItem) {
    Fl_Menu_Item *m = const_cast<Fl_Menu_Item *>(twoDFXItem);
    if (a02Enabled) m->set();
    else m->clear();
  }
  const char* modelPaths[] = {"Machine/2DFX/1.1.4", "Machine/2DFX/1.2.2"};
  for (unsigned i=0; i<2; ++i) {
    const Fl_Menu_Item *item=mainMenuBar->find_item(modelPaths[i]);
    if (item) {
      Fl_Menu_Item *m=const_cast<Fl_Menu_Item *>(item);
      if (a02Model122 == bool(i)) m->set(); else m->clear();
    }
  }
  const char* layerPaths[] = {
    typeid(vm) == typeid(Ep128::Ep128VM) ? "Debug/2DFX/Show NICK video" : "Debug/2DFX/Show TVC video",
    "Debug/2DFX/Show Background 2DPT", "Debug/2DFX/Show Sprites",
    "Debug/2DFX/Show Foreground 2DPT"
  };
  const bool layerValues[] = { a02ShowNative, a02ShowBack, a02ShowSprites, a02ShowFront };
  for (unsigned i=0; i<4; ++i) {
    const Fl_Menu_Item *item=mainMenuBar->find_item(layerPaths[i]);
    if (item) {
      Fl_Menu_Item *m=const_cast<Fl_Menu_Item *>(item);
      if (layerValues[i]) m->set(); else m->clear();
      if (a02Enabled) m->activate(); else m->deactivate();
    }
  }
#endif
  if (typeid(vm) == typeid(Ep128::Ep128VM)) {
    const Fl_Menu_Item *quick = mainMenuBar->find_item("Machine/CBM-MFT/Load CBM-MFT driver");
    if (quick) {
      Fl_Menu_Item *item = const_cast<Fl_Menu_Item *>(quick);
      if (cbmMftEnabled && !cbmQuickLoadPending) item->activate();
      else item->deactivate();
    }
  }
  const Fl_Menu_Item *printerItem =
      mainMenuBar->find_item("Machine/Printer/Capture printer output");
  if (printerItem) {
    Fl_Menu_Item *item = const_cast<Fl_Menu_Item *>(printerItem);
    if (printerCaptureEnabled) item->set();
    else item->clear();
  }
  const Fl_Menu_Item *formatItem = mainMenuBar->find_item(
      printerOutputFormat == 1
          ? "Machine/Printer/Output extension/RAW (.raw)"
          : "Machine/Printer/Output extension/Text (.txt)");
  if (formatItem && printerOutputFormat!=2)
    const_cast<Fl_Menu_Item *>(formatItem)->setonly();
  if (printerOutputFormat==2) {
    const char* paths[]={"Machine/Printer/Output extension/Text (.txt)", "Machine/Printer/Output extension/RAW (.raw)"};
    for(unsigned i=0;i<2;++i){
      const Fl_Menu_Item* m=mainMenuBar->find_item(paths[i]);if(m)const_cast<Fl_Menu_Item*>(m)->clear();
    }
  }
  if(const Fl_Menu_Item* m=mainMenuBar->find_item("Machine/Printer/New file on next print")){
    if(printerOutputFormat==2)const_cast<Fl_Menu_Item*>(m)->deactivate();else const_cast<Fl_Menu_Item*>(m)->activate();
  }
  if(typeid(vm)==typeid(Ep128::Ep128VM)){
    const char* paths[]={"Options/Disk/Head step timing/Fast (legacy)",
      "Options/Disk/Head step timing/WD1770","Options/Disk/Head step timing/WD1772"};
    const Fl_Menu_Item* timing=mainMenuBar->find_item(paths[floppyStepTimingModel>=0&&floppyStepTimingModel<=2?floppyStepTimingModel:0]);
    if(timing)const_cast<Fl_Menu_Item*>(timing)->setonly();
    const Fl_Menu_Item* sound=mainMenuBar->find_item("Options/Sound/Floppy step click (timed mode)");
    if(sound){if(floppyStepSoundEnabled)const_cast<Fl_Menu_Item*>(sound)->set();
      else const_cast<Fl_Menu_Item*>(sound)->clear();}
  }
  const Fl_Menu_Item *relaySoundItem =
      mainMenuBar->find_item("Options/Sound/Tape remote relay click");
  if (relaySoundItem) {
    Fl_Menu_Item *item = const_cast<Fl_Menu_Item *>(relaySoundItem);
    if (tapeRelayClickEnabled)
      item->set();
    else
      item->clear();
  }
  if (typeid(vm) == typeid(Ep128::Ep128VM)) {
    char path[96];
    const char *choice = "1000 ms";
    if (tapeMotorSpinUpDelayMs == 0) choice = "0 ms (off)";
    else if (tapeMotorSpinUpDelayMs == 500) choice = "500 ms";
    else if (tapeMotorSpinUpDelayMs == 1500) choice = "1500 ms";
    std::snprintf(path, sizeof(path), "Machine/Tape/Motor spin-up/%s",
                  choice);
    const Fl_Menu_Item *item = mainMenuBar->find_item(path);
    if (item)
      const_cast<Fl_Menu_Item *>(item)->setonly();
  }
  const Fl_Menu_Item *forceItem =
      mainMenuBar->find_item("Machine/Tape/Force motor on");
  if (forceItem) {
    Fl_Menu_Item *m = const_cast<Fl_Menu_Item *>(forceItem);
    if (config.tape.forceMotorOn)
      m->set();
    else
      m->clear();
  }
  // "Options/Process priority"
  int     tmp = config.vm.processPriority + 6;
  tmp = (tmp > 4 ? (tmp < 8 ? tmp : 8) : 4);
  getMenuItem(tmp).setonly();
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  // Recompute from VM-owned controller state, never from remembered menu state.
  // updateMenu() can be invoked while applyEmulatorConfiguration owns VMThread
  // lock; do NOT re-lock VMThread here. Expansion mutations are GUI-thread only.
  const Fl_Menu_Item *diagItem=mainMenuBar->find_item(
      "Options/Diagnostics/Enable diagnostic logging");
  if (diagItem) {
    Fl_Menu_Item *m=const_cast<Fl_Menu_Item *>(diagItem);
    if (diagnosticLoggingEnabled) m->set();
    else m->clear();
  }
  const Fl_Menu_Item *info = mainMenuBar->find_item(
      "Options/Notifications/Show informational dialogs");
  if (info) {
    Fl_Menu_Item *m = const_cast<Fl_Menu_Item *>(info);
    if (showInformationalDialogs) m->set();
    else m->clear();
  }
  if (typeid(vm) == typeid(ZX128::ZX128VM)) {
    ZX128::ZX128VM& zx = static_cast<ZX128::ZX128VM&>(vm);
    ZX128::BetaDiskBus *beta = zx.getBetaDiskForTesting();
    const bool betaOn = (beta != 0);
    const bool speccyOn = (zx.getSpeccyDOSForTesting() != 0);
    const bool idleInput = (betaDOSInputStep < 0 && archiveAutoRunPhase < 0);
    const bool canEnable = !betaOn && !speccyOn;
    // All paths below match the exact labels in createMenus().
    ep128emuSetMenuItemEnabled(mainMenuBar, "Machine/SpeccyDOS/SpeccyDOS 4.2 - WD1770 (bundled ROM)", canEnable);
    ep128emuSetMenuItemEnabled(mainMenuBar, "Machine/SpeccyDOS/SpeccyDOS 4.2 - WD1772 (bundled ROM)", canEnable);
    ep128emuSetMenuItemEnabled(mainMenuBar, "Machine/SpeccyDOS/Load external SpeccyDOS 4.x ROM...", canEnable);
    ep128emuSetMenuItemEnabled(mainMenuBar, "Machine/SpeccyDOS/Magic button (NMI)", speccyOn && idleInput);
    ep128emuSetMenuItemEnabled(mainMenuBar, "Machine/SpeccyDOS/Disable SpeccyDOS", speccyOn);
    ep128emuSetMenuItemEnabled(mainMenuBar, "Machine/Beta Disk/Enable TR-DOS 5.03", canEnable);
    ep128emuSetMenuItemEnabled(mainMenuBar, "Machine/Beta Disk/Enable TR-DOS 5.04T", canEnable);
    ep128emuSetMenuItemEnabled(mainMenuBar, "Machine/Beta Disk/Enable TR-DOS 6.04", canEnable);
    ep128emuSetMenuItemEnabled(mainMenuBar, "Machine/Beta Disk/Load external 16K TR-DOS ROM...", canEnable);
    ep128emuSetMenuItemEnabled(mainMenuBar, "Machine/Beta Disk/Magic button (NMI)", betaOn && idleInput);
    ep128emuSetMenuItemEnabled(mainMenuBar, "Machine/Beta Disk/Disable Beta Disk", betaOn && idleInput);
    ep128emuSetMenuItemEnabled(mainMenuBar, "File/Save snapshot (" EP128EMU_ALT_KEY_TEXT "S)", !betaOn && !speccyOn);
    ep128emuSetMenuItemEnabled(mainMenuBar, "File/Quick snapshot/Save", !betaOn && !speccyOn);
    ep128emuSetMenuItemEnabled(mainMenuBar, "File/Record demo", !betaOn && !speccyOn);
  }
#endif
}

void Ep128EmuGUI::errorMessageCallback(void *userData, const char *msg)
{
  reinterpret_cast<Ep128EmuGUI *>(userData)->errorMessage(msg);
}

void Ep128EmuGUI::fileNameCallback(void *userData, std::string& fileName)
{
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(userData));
  try {
    gui_.guestFileIOPickerActive.store(true, std::memory_order_release);
#ifdef WIN32
    ep128emuWindowsGuiTrace("GUEST-FILEIO-CHOOSER-BEGIN", -1, 0, 0);
#endif
    std::string tmp(gui_.vm.getWorkingDirectory());
    if (gui_.browseFile(fileName, tmp, "All files\t*",
                        Fl_Native_File_Chooser::BROWSE_FILE,
                        "Open file")) {
      // The callback runs on the VM thread; keep this outside ConfigurationDB.
      gui_.vm.setWorkingDirectory(tmp);
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
  gui_.guestFileIOPickerActive.store(false, std::memory_order_release);
#ifdef WIN32
  ep128emuWindowsGuiTrace("GUEST-FILEIO-CHOOSER-END", -1, 0, 0);
#endif
}

void Ep128EmuGUI::videoFileNameCallback(void *userData, std::string& fileName)
{
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(userData));
  try {
    gui_.guestFileIOPickerActive.store(true, std::memory_order_release);
    gui_.browseFile(fileName, gui_.videoFileDirectory, "AVI files\t*.avi",
                    Fl_Native_File_Chooser::BROWSE_SAVE_FILE,
                    "Select next video output file");
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
  gui_.guestFileIOPickerActive.store(false, std::memory_order_release);
}

void Ep128EmuGUI::fltkCheckCallback(void *userData)
{
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(userData));
  try {
    if (gui_.flDisplay->checkEvents())
      gui_.emulatorWindow->redraw();
  }
  catch (...) {
  }
}

// Keep automatic F12 captures independent of the legacy Save As folder.
// Empty gui.autoScreenshotDirectory means the well-known Pictures/home
// fallback, never the FileIO working directory or an obsolete chosen path.
static std::string ep128emuDefaultScreenshotFolder()
{
#ifdef WIN32
  const std::string known = ep128emuFFUTF8(Ep128EmuWinScreenshot::picturesFolder());
  if (!known.empty()) return known;
  const wchar_t *home = _wgetenv(L"USERPROFILE");
  if (!home || !*home) return std::string();
  std::wstring pictures(home);
  pictures += L"\\Pictures";
  const DWORD attrs = GetFileAttributesW(pictures.c_str());
  return ep128emuFFUTF8(attrs != INVALID_FILE_ATTRIBUTES &&
                        (attrs & FILE_ATTRIBUTE_DIRECTORY)
                        ? pictures : std::wstring(home));
#else
  const char *home = std::getenv("HOME");
  if (!home || !*home) return std::string();
  const std::string pictures = std::string(home) + "/Pictures";
  struct stat st;
  return (::stat(pictures.c_str(), &st) == 0 && S_ISDIR(st.st_mode)
          ? pictures : std::string(home));
#endif
}

void Ep128EmuGUI::screenshotNoticeTimeout(void *userData)
{
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(userData));
  gui_.updateDisplay_windowTitle();
}

void Ep128EmuGUI::screenshotSavedNotice(const std::string& path)
{
  // The PNG must already have been written. Never acknowledge a request,
  // failed open or cancelled chooser as successful output.
  const std::string::size_type pos = path.find_last_of("/\\");
  const std::string fileName = (pos == std::string::npos
                                ? path : path.substr(pos + 1));
  const std::string label = "Screenshot saved: " + fileName;
  Fl::remove_timeout(&screenshotNoticeTimeout, (void *) this);
  mainWindow->copy_label(label.c_str());
  Fl::add_timeout(2.0, &screenshotNoticeTimeout, (void *) this);
  if (screenshotSoundEnabled) {
#ifdef __APPLE__
    (void) ep128emuPlayMacOSScreenshotChime();
#elif defined(WIN32)
    (void) ep128emuPlayWindowsScreenshotChime();
#endif
  }
}

void Ep128EmuGUI::screenshotCallback(void *userData,
                                     const unsigned char *buf, int w_, int h_)
{
  reinterpret_cast<Ep128EmuGUI *>(userData)->
      saveScreenshot(buf, w_, h_, false);
}

void Ep128EmuGUI::screenshotAsCallback(void *userData,
                                       const unsigned char *buf, int w_, int h_)
{
  reinterpret_cast<Ep128EmuGUI *>(userData)->
      saveScreenshot(buf, w_, h_, true);
}

void Ep128EmuGUI::saveScreenshot(const unsigned char *buf, int w_, int h_,
                                 bool saveAs)
{
  try {
    std::string fName;
    if (saveAs) {
      fName = screenshotFileName;
      if (!browseFile(fName, screenshotDirectory, "PNG files\t*.png",
                      Fl_Native_File_Chooser::BROWSE_SAVE_FILE,
                      "Save screenshot as"))
        return;
      const std::string selectedName(fName);
      Ep128Emu::setFileNameExtension(fName, "png");
      // FLTK's overwrite confirmation takes place before extension
      // normalization; confirm the normalized target as well.
      if (selectedName != fName) {
        std::FILE *prior = Ep128Emu::fileOpen(fName.c_str(), "rb");
        if (prior) {
          std::fclose(prior);
          if (fl_choice("Replace the existing PNG file?\n%s",
                        "Cancel", "Replace", 0, fName.c_str()) != 1)
            return;
        }
      }
      screenshotFileName = fName;
    }
    else {
      const std::time_t now = std::time((std::time_t *) 0);
      const std::tm *parts = std::localtime(&now);
      if (!parts)
        throw Ep128Emu::Exception("Cannot determine screenshot timestamp");
      char stamp[32];
      if (!std::strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", parts))
        throw Ep128Emu::Exception("Cannot format screenshot timestamp");
      const char *machine = ep128emuMachineShortName(vm);
      // User-selected auto folder is independent of Save As and FileIO.
      // Do not silently redirect a missing custom folder to Pictures:
      // writePNGImage must surface errors for that requested destination.
      std::string dir = (autoScreenshotDirectory.empty()
                         ? ep128emuDefaultScreenshotFolder()
                         : autoScreenshotDirectory);
      if (dir.empty())
        throw Ep128Emu::Exception("Cannot resolve user Pictures directory");
      if (dir[dir.size() - 1] != '/' && dir[dir.size() - 1] != '\\')
        dir += '/';
      // If another process already created this timestamp/sequence, the
      // exclusive PNG open fails with EEXIST and we select the next suffix.
      for (unsigned int attempt = 0; attempt < 10000U; ++attempt) {
        char base[96];
        std::snprintf(base, sizeof(base), "%s_%s_%06u.png", machine,
                      stamp, screenshotSequence++);
        fName = dir + base;
        try {
          Ep128Emu::writePNGImage(fName.c_str(), buf, w_, h_, 256,
                                  true, 32768, true);
          screenshotSavedNotice(fName);
          return;
        }
        catch (const std::exception&) {
          if (errno != EEXIST)
            throw;
        }
      }
      throw Ep128Emu::Exception("Cannot find a free screenshot filename");
    }
    mainWindow->label("Saving screenshot...");
    mainWindow->cursor(FL_CURSOR_WAIT);
    Fl::redraw();
    Fl::wait(0.0);
    try {
      Ep128Emu::writePNGImage(fName.c_str(), buf, w_, h_, 256, true, 32768);
    }
    catch (...) {
      mainWindow->label(&(windowTitleBuf[0]));
      mainWindow->cursor(
          !(displayMode & 1) ? FL_CURSOR_DEFAULT : FL_CURSOR_NONE);
      throw;
    }
    mainWindow->label(&(windowTitleBuf[0]));
    mainWindow->cursor(
        !(displayMode & 1) ? FL_CURSOR_DEFAULT : FL_CURSOR_NONE);
    screenshotSavedNotice(fName);
  }
  catch (std::exception& e) {
    errorMessage(e.what());
  }
}

void Ep128EmuGUI::pollJoystickInput(void *userData)
{
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(userData));
  while (true) {
    int     e = gui_.joystickInput.getEvent();
    if (!e)
      break;
    int     keyCode = (e > 0 ? e : (-e));
    bool    isKeyPress = (e > 0);
    // NOTE: since this function is called from the emulation thread, it
    // could be unsafe to access the configuration from here; however, the
    // emulation thread is locked while the keyboard map is updated (see
    // applyEmulatorConfiguration())
    int     n = gui_.config.convertKeyCode(keyCode);
    if (n >= 0)
      gui_.vm.setKeyboardState(uint8_t(n), isKeyPress);
  }
}

bool Ep128EmuGUI::closeDemoFile(bool stopDemo_)
{
  if (!demoRecordFile)
    return true;
  if (stopDemo_ && !lockVMThread())
    return false;
  std::string     fName(demoRecordFileName);
  demoRecordFileName.clear();
  Ep128Emu::File  *f = demoRecordFile;
  demoRecordFile = (Ep128Emu::File *) 0;
  if (stopDemo_) {
    try {
      vm.stopDemo();
    }
    catch (std::exception& e) {
      unlockVMThread();
      delete f;
      errorMessage(e.what());
      return true;
    }
    catch (...) {
      unlockVMThread();
      delete f;
      throw;
    }
    unlockVMThread();
  }
  // A cancelled pending request has no snapshot or demo stream to save.
  if (f->getBufferDataSize() == 0) {
    delete f;
    return true;
  }
  try {
    writeFile(*f, fName.c_str());
  }
  catch (std::exception& e) {
    errorMessage(e.what());
  }
  delete f;
  return true;
}

void Ep128EmuGUI::saveQuickConfig(int n)
{
  const char  *fName = (char *) 0;
  if (typeid(vm) == typeid(Ep128::Ep128VM))
    fName = (n == 1 ? "epvmcfg1.cfg" : "epvmcfg2.cfg");
  else if (typeid(vm) == typeid(ZX128::ZX128VM))
    fName = (n == 1 ? "zxvmcfg1.cfg" : "zxvmcfg2.cfg");
  else if (typeid(vm) == typeid(CPC464::CPC464VM))
    fName = (n == 1 ? "cpvmcfg1.cfg" : "cpvmcfg2.cfg");
  else
    fName = (n == 1 ? "tvvmcfg1.cfg" : "tvvmcfg2.cfg");
  try {
    Ep128Emu::ConfigurationDB tmpCfg;
    tmpCfg.createKey("vm.cpuClockFrequency", config.vm.cpuClockFrequency);
    tmpCfg.createKey("vm.videoClockFrequency", config.vm.videoClockFrequency);
    tmpCfg.createKey("vm.soundClockFrequency", config.vm.soundClockFrequency);
    tmpCfg.createKey("vm.speedPercentage", config.vm.speedPercentage);
    tmpCfg.createKey("vm.enableMemoryTimingEmulation",
                     config.vm.enableMemoryTimingEmulation);
    std::string machineTag("ep128emu-machine: ");
    machineTag += ep128emuMachineShortName(vm);
    tmpCfg.saveState(fName, true, machineTag.c_str());
  }
  catch (std::exception& e) {
    errorMessage(e.what());
  }
}

// ----------------------------------------------------------------------------

void Ep128EmuGUI::menuCallback_RecentDisk(Fl_Widget *o, void *v)
{
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  int n = ep128emuRecentMenuIndex(o);
  if (n < 0 || gui_.recentDiskImages[n].empty())
    return;
  if (!ep128emuFileExists(gui_.recentDiskImages[n])) {
    gui_.removeRecentFile(gui_.recentDiskImages, n);
    gui_.errorMessage("Recent file no longer exists and was removed.");
    return;
  }
  try {
    gui_.insertFloppyAImageFile(gui_.recentDiskImages[n], true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_RecentTape(Fl_Widget *o, void *v)
{
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  int n = ep128emuRecentMenuIndex(o);
  if (n < 0 || gui_.recentTapeImages[n].empty())
    return;
  if (!ep128emuFileExists(gui_.recentTapeImages[n])) {
    gui_.removeRecentFile(gui_.recentTapeImages, n);
    gui_.errorMessage("Recent file no longer exists and was removed.");
    return;
  }
  try {
    gui_.openTapeImageFile(gui_.recentTapeImages[n], true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_RecentSnapshot(Fl_Widget *o, void *v)
{
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  int n = ep128emuRecentMenuIndex(o);
  if (n < 0 || gui_.recentSnapshots[n].empty())
    return;
  if (!ep128emuFileExists(gui_.recentSnapshots[n])) {
    gui_.removeRecentFile(gui_.recentSnapshots, n);
    gui_.errorMessage("Recent file no longer exists and was removed.");
    return;
  }
  try {
    gui_.loadSnapshotFile(gui_.recentSnapshots[n], true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_RecentConfig(Fl_Widget *o, void *v)
{
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  int n = ep128emuRecentMenuIndex(o);
  if (n < 0 || gui_.recentConfigurations[n].empty())
    return;
  if (!ep128emuFileExists(gui_.recentConfigurations[n])) {
    gui_.removeRecentFile(gui_.recentConfigurations, n);
    gui_.errorMessage("Recent file no longer exists and was removed.");
    return;
  }
  try {
    gui_.loadConfigFile(gui_.recentConfigurations[n], true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_RecentClearAll(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  for (int i = 0; i < 10; i++) {
    gui_.recentDiskImages[i].clear();
    gui_.recentTapeImages[i].clear();
    gui_.recentSnapshots[i].clear();
    gui_.recentConfigurations[i].clear();
  }
  gui_.refreshRecentMenus();
}

void Ep128EmuGUI::menuCallback_File_LoadSnapshot(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    std::string tmp;
    if (gui_.browseFile(tmp, gui_.snapshotDirectory,
                        "Snapshot files\t*.{ep128s,sna,z80}",
                        Fl_Native_File_Chooser::BROWSE_FILE,
                        "Load snapshot")) {
      gui_.loadSnapshotFile(tmp, true);
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_LoadFile(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    std::string tmp;
    if (gui_.browseFile(tmp, gui_.loadFileDirectory, "All files\t*",
                        Fl_Native_File_Chooser::BROWSE_FILE,
                        "Load ep128emu binary file")) {
      Ep128Emu::File f(tmp.c_str());
      int fileMachineType = f.getMachineType();
      if (!gui_.prepareMachineTypedLoad(fileMachineType, tmp, 3, false))
        return;
      bool runtimeMemoryState = ep128emuFileHasRuntimeMemoryState(f);
      bool configState =
          f.hasChunkType(Ep128Emu::File::EP128EMU_CHUNKTYPE_CONFIG_DB);
      if (gui_.lockVMThread()) {
        try {
          if (typeid(gui_.vm) == typeid(Ep128::Ep128VM)) {
            gui_.vmThread.invalidateQueuedFileIOStateLocked();
            gui_.vm.cancelHostKeyboardSequence();
          }
          gui_.vm.registerChunkTypes(f);
          gui_.config.registerChunkType(f);
          f.processAllChunks();
          if (runtimeMemoryState)
            gui_.setSnapshotRuntimeMemoryActive(true);
          else if (configState && gui_.snapshotRuntimeMemoryActive)
            gui_.config.memoryConfigurationChanged = true;
          gui_.vmThread.clearRewindHistory();
          gui_.applyEmulatorConfiguration(true);
        }
        catch (...) {
          gui_.unlockVMThread();
          throw;
        }
        gui_.unlockVMThread();
      }
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_LoadConfig(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    std::string tmp;
    if (gui_.browseFile(tmp, gui_.configDirectory,
                        "Configuration files\t*.cfg",
                        Fl_Native_File_Chooser::BROWSE_FILE,
                        "Load ASCII format configuration file")) {
      gui_.loadConfigFile(tmp, true);
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_SaveConfig(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    std::string tmp;
    if (gui_.browseFile(tmp, gui_.configDirectory,
                        "Configuration files\t*.cfg",
                        Fl_Native_File_Chooser::BROWSE_SAVE_FILE,
                        "Save configuration as ASCII text file")) {
      Ep128Emu::setFileNameExtension(tmp, "cfg");
      std::string machineTag("ep128emu-machine: ");
      machineTag += ep128emuMachineShortName(gui_.vm);
      if (gui_.archiveTemporaryConfigActive) {
        // Archive Drag & Run may temporarily replace the live configuration
        // with Standard 128K. ASCII export must preserve the user's retained
        // base configuration, just like File -> Configuration -> Save does.
        Ep128Emu::ConfigurationDB::saveStateBufferAsASCII(
            gui_.archiveOriginalConfigState, tmp.c_str(), false,
            machineTag.c_str());
      }
      else {
        gui_.config.saveState(tmp.c_str(), false, machineTag.c_str());
      }
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_SaveMainCfg(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    Ep128Emu::File  f;
    f.addMachineTypeMetadata(ep128emuMachineType(gui_.vm));
    if (gui_.archiveTemporaryConfigActive)
      f.addChunk(Ep128Emu::File::EP128EMU_CHUNKTYPE_CONFIG_DB,
                 gui_.archiveOriginalConfigState);
    else
      gui_.config.saveState(f);
    const char  *fName = "tvc_cfg.dat";
    if (typeid(gui_.vm) == typeid(Ep128::Ep128VM))
      fName = "ep128cfg.dat";
    else if (typeid(gui_.vm) == typeid(ZX128::ZX128VM))
      fName = "zx128cfg.dat";
    else if (typeid(gui_.vm) == typeid(CPC464::CPC464VM))
      fName = "cpc_cfg.dat";
    f.writeFile(fName, true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_RevertCfg(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    const char  *fName = "tvc_cfg.dat";
    if (typeid(gui_.vm) == typeid(Ep128::Ep128VM))
      fName = "ep128cfg.dat";
    else if (typeid(gui_.vm) == typeid(ZX128::ZX128VM))
      fName = "zx128cfg.dat";
    else if (typeid(gui_.vm) == typeid(CPC464::CPC464VM))
      fName = "cpc_cfg.dat";
    Ep128Emu::File  f(fName, true);
    int fileMachineType = f.getMachineType();
    if (fileMachineType >= 0) {
      std::string restartFileName = ep128emuHomeFilePath(fName);
      if (!gui_.prepareMachineTypedLoad(
              fileMachineType, restartFileName, 3, false))
        return;
    }
    gui_.config.registerChunkType(f);
    f.processAllChunks();
    if (gui_.snapshotRuntimeMemoryActive)
      gui_.config.memoryConfigurationChanged = true;
    gui_.finishArchiveFileIOOverride(true, true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_QSFileName(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    std::string tmp;
    if (gui_.browseFile(tmp, gui_.snapshotDirectory,
                        "Snapshot files\t*.ep128s",
#ifdef WIN32
                        Fl_Native_File_Chooser::BROWSE_FILE,
#else
                        Fl_Native_File_Chooser::BROWSE_SAVE_FILE,
#endif
                        "Select quick snapshot file")) {
      Ep128Emu::setFileNameExtension(tmp, "ep128s");
      gui_.quickSnapshotFileName = tmp;
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_QSLoad(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    std::string fName(gui_.quickSnapshotFileName);
    bool useHomeDirectory = false;
    if (fName.empty()) {
      if (typeid(gui_.vm) == typeid(Ep128::Ep128VM))
        fName = "qs_ep128.dat";
      else if (typeid(gui_.vm) == typeid(ZX128::ZX128VM))
        fName = "qs_zx128.dat";
      else if (typeid(gui_.vm) == typeid(CPC464::CPC464VM))
        fName = "qs_cpc.dat";
      else
        fName = "qs_tvc.dat";
      useHomeDirectory = true;
    }

    Ep128Emu::File f(fName.c_str(), useHomeDirectory);
    int fileMachineType = f.getMachineType();
    if (fileMachineType < 0)
      throw Ep128Emu::Exception(
          "quick snapshot does not contain a supported machine state");

    std::string restartFileName(fName);
    if (useHomeDirectory) {
      restartFileName = Ep128Emu::getEp128EmuHomeDirectory();
#ifdef WIN32
      restartFileName += '\\';
#else
      restartFileName += '/';
#endif
      restartFileName += fName;
    }
    if (!gui_.prepareMachineTypedLoad(
            fileMachineType, restartFileName, 1, false))
      return;

    if (gui_.lockVMThread()) {
      try {
        if (typeid(gui_.vm) == typeid(Ep128::Ep128VM)) {
          gui_.vmThread.invalidateQueuedFileIOStateLocked();
          gui_.vm.cancelHostKeyboardSequence();
        }
        gui_.vm.registerChunkTypes(f);
        bool runtimeMemoryState = ep128emuFileHasRuntimeMemoryState(f);
        f.processAllChunks();
        if (runtimeMemoryState)
          gui_.setSnapshotRuntimeMemoryActive(true);
        gui_.vmThread.clearRewindHistory();
      }
      catch (...) {
        gui_.unlockVMThread();
        throw;
      }
      gui_.unlockVMThread();
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_QSSave(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.lockVMThread()) {
      try {
        const char *expansion = ep128emuSpectrumExpansionName(gui_.vm);
        if (expansion[0])
          throw std::runtime_error(std::string("Snapshot unavailable while ")
                                   + expansion + " is active. Disable it first.");
        const char  *fName = gui_.quickSnapshotFileName.c_str();
        bool        useHomeDirectory = false;
        if (fName[0] == '\0') {
          if (typeid(gui_.vm) == typeid(Ep128::Ep128VM))
            fName = "qs_ep128.dat";
          else if (typeid(gui_.vm) == typeid(ZX128::ZX128VM))
            fName = "qs_zx128.dat";
          else if (typeid(gui_.vm) == typeid(CPC464::CPC464VM))
            fName = "qs_cpc.dat";
          else
            fName = "qs_tvc.dat";
          useHomeDirectory = true;
        }
        Ep128Emu::File  f;
        gui_.vm.saveState(f);
        f.writeFile(fName, useHomeDirectory);
      }
      catch (...) {
        gui_.unlockVMThread();
        throw;
      }
      gui_.unlockVMThread();
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_SaveSnapshot(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    // Incompatible expansion snapshots must be rejected before Save As.
    if (!gui_.lockVMThread())
      throw std::runtime_error("Snapshot: VM is busy; please retry");
    const char *blockedBy = ep128emuSpectrumExpansionName(gui_.vm);
    gui_.unlockVMThread();
    if (blockedBy[0])
      throw std::runtime_error(std::string("Snapshot unavailable while ")
                               + blockedBy + " is active. Disable it first.");
    std::string tmp;
    if (gui_.browseFile(tmp, gui_.snapshotDirectory, "Snapshot files\t*.ep128s",
                        Fl_Native_File_Chooser::BROWSE_SAVE_FILE,
                        "Save snapshot")) {
      Ep128Emu::setFileNameExtension(tmp, "ep128s");
      gui_.loadFileDirectory = gui_.snapshotDirectory;
      if (gui_.lockVMThread()) {
        try {
          Ep128Emu::File  f;
          gui_.vm.saveState(f);
          gui_.writeFile(f, tmp.c_str());
        }
        catch (...) {
          gui_.unlockVMThread();
          throw;
        }
        gui_.unlockVMThread();
      }
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_RecordDemo(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    std::string tmp;
    if (gui_.browseFile(tmp, gui_.demoDirectory, "Demo files\t*.ep128d",
                        Fl_Native_File_Chooser::BROWSE_SAVE_FILE,
                        "Record demo")) {
      Ep128Emu::setFileNameExtension(tmp, "ep128d");
      gui_.loadFileDirectory = gui_.demoDirectory;
      if (gui_.lockVMThread()) {
        if (gui_.closeDemoFile(true)) {
          try {
            gui_.demoRecordFile = new Ep128Emu::File();
            gui_.demoRecordFileName = tmp;
            // Recording can start while paused, without another captured frame.
            // The barrier must be synchronous, not queued behind a rewind.
            gui_.vmThread.clearRewindHistoryLocked(true);
            gui_.vm.recordDemo(*(gui_.demoRecordFile));
            // Ignore cached status belonging to the preceding request.
            gui_.oldDemoStatus = -1;
          }
          catch (...) {
            gui_.unlockVMThread();
            if (gui_.demoRecordFile) {
              delete gui_.demoRecordFile;
              gui_.demoRecordFile = (Ep128Emu::File *) 0;
            }
            gui_.demoRecordFileName.clear();
            throw;
          }
        }
        gui_.unlockVMThread();
      }
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}


void Ep128EmuGUI::menuCallback_File_RecordDemoSeries(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui = *static_cast<Ep128EmuGUI *>(v);
  try {
    std::string path;
    if (!gui.browseFile(path, gui.demoDirectory, "Demo series\t*.ep128dl",
                        Fl_Native_File_Chooser::BROWSE_SAVE_FILE,
                        "Record demo series", false)) return;
    Ep128Emu::setFileNameExtension(path, "ep128dl");
    bool replace = false, append = false;
    if (Ep128Emu::DemoSeriesIndex::exists(path)) {
      const int choice = fl_choice(
          "This demo series already exists.\n\n"
          "Append keeps the existing list and demo files, and records new parts\n"
          "from the current machine state.\n\n"
          "Replace starts a new list and may overwrite matching numbered demo\n"
          "files. Unused files from the previous recording remain on disk.",
          "Cancel", "Append", "Replace");
      if (choice <= 0) return;
      append = (choice == 1);
      replace = (choice == 2);
    }
    if (!gui.lockVMThread()) return;
    try {
      if (gui.closeDemoFile(true)) {
        gui.vmThread.clearRewindHistoryLocked(true);
        gui.vm.recordDemoSeries(path, replace, append);
        gui.oldDemoStatus = -1;
      }
    }
    catch (...) { gui.unlockVMThread(); throw; }
    gui.unlockVMThread();
  }
  catch (std::exception& e) { gui.errorMessage(e.what()); }
}

void Ep128EmuGUI::menuCallback_File_LoadDemoSeries(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui = *static_cast<Ep128EmuGUI *>(v);
  try {
    std::string path;
    if (!gui.browseFile(path, gui.demoDirectory, "Demo series\t*.ep128dl",
                        Fl_Native_File_Chooser::BROWSE_FILE,
                        "Load demo series")) return;
    bool loaded = false;
    if (!gui.lockVMThread()) return;
    try {
      if (gui.closeDemoFile(true)) {
        gui.vmThread.clearRewindHistoryLocked(true);
        gui.vm.playDemoSeries(path);
        loaded = true;
        gui.oldDemoStatus = -1;
        gui.vmThread.pause(false);
      }
    }
    catch (...) { gui.unlockVMThread(); throw; }
    gui.unlockVMThread();
    if (loaded) gui.setSnapshotRuntimeMemoryActive(true);
  }
  catch (std::exception& e) { gui.errorMessage(e.what()); }
}

void Ep128EmuGUI::menuCallback_File_StopDemo(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.vmThread.stopDemo();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_RecordSound(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    std::string tmp;
    if (gui_.browseAudioOutputFile(tmp)) {
      gui_.config["sound.file"] = tmp;
      gui_.applyEmulatorConfiguration(true);
      gui_.syncRecordingStatusState();
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_StopSndRecord(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.config["sound.file"] = std::string("");
    gui_.applyEmulatorConfiguration(true);
    gui_.syncRecordingStatusState();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_RecordVideo(Fl_Widget *o, void *v)
{
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    int format = gui_.config.videoCapture.format;
    if (format < 0 || format > 3)
      format = 0;
    bool modernFormat = (format == 0 || format == 1);
    // Fail before selecting a filename/starting an AVI capture that cannot
    // be finalized as MP4: older Win32/Win7 packages lack the FFmpeg helper.
    // AVI capture remains available independently of FFmpeg.
    if (modernFormat && findFFmpegExecutable().empty()) {
#ifdef __linux__
      gui_.errorMessage("MP4 export requires the bundled ep128emu-ffmpeg "
                        "next to the emulator. Choose AVI instead; "
                        "no recording was started.");
#else
      gui_.errorMessage("MP4 export requires ep128emu-ffmpeg.exe next to "
                        "the emulator. Choose an AVI video recording "
                        "format instead; no recording was started.");
#endif
      return;
    }
    const char *pattern = (modernFormat ? "MP4 files\t*.mp4"
                                        : "AVI files\t*.avi");
    const char *title = "Record video output";
    if (format == 0)
      title = "Record video output to H.264 Compatible MP4";
    else if (format == 1)
      title = "Record video output to H.264 Pixel Graphics MP4";
    else
      title = "Record video output to AVI file";

    std::string tmp;
    if (!gui_.browseFile(tmp, gui_.videoFileDirectory, pattern,
                         Fl_Native_File_Chooser::BROWSE_SAVE_FILE, title)) {
      return;
    }
    if (tmp.length() < 1) {
      gui_.menuCallback_File_StopAVIRecord(o, v);
      return;
    }

    std::string captureFileName;
    std::string outputFileName;
    if (modernFormat) {
      Ep128Emu::setFileNameExtension(tmp, "mp4");
      outputFileName = tmp;
      if (fl_access(outputFileName.c_str(), 0) == 0)
        throw Ep128Emu::Exception(
            "The selected MP4 file already exists. Choose a new filename. "
            "Existing MP4 files are never overwritten.");
      // The staged AVI is allocated exclusively after obtaining the VM lock;
      // a previous failed MP4 conversion must never be truncated.
    }
    else {
      Ep128Emu::setFileNameExtension(tmp, "avi");
      captureFileName = tmp;
    }

    if (gui_.lockVMThread()) {
      try {
        if (modernFormat &&
            !Ep128EmuVideo::reserveTemporaryAVI(outputFileName,
                                                captureFileName))
          throw Ep128Emu::Exception(
              "Could not reserve a new AVI staging file. "
              "Existing recordings were left untouched.");
        gui_.vm.openVideoCapture(gui_.config.videoCapture.frameRate,
                                 (format == 3),
                                 &Ep128EmuGUI::errorMessageCallback,
                                 &Ep128EmuGUI::videoFileNameCallback, v,
                                 (format == 1)); // Frame-complete Pixel Graphics
        gui_.vm.setVideoCaptureFile(captureFileName);
        gui_.videoCaptureOutputFileName = outputFileName;
        gui_.videoCaptureTempFileName =
            (modernFormat ? captureFileName : std::string(""));
        gui_.activeVideoCaptureFormat = format;
        gui_.getMenuItem(2).activate();         // "File/Record video/Stop"
        gui_.syncRecordingStatusState();
      }
      catch (...) {
        gui_.unlockVMThread();
        throw;
      }
      gui_.unlockVMThread();
    }
  }
  catch (std::exception& e) {
    gui_.menuCallback_File_StopAVIRecord(o, v);
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_StopAVIRecord(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  std::string outputFileName = gui_.videoCaptureOutputFileName;
  std::string tempFileName = gui_.videoCaptureTempFileName;
  int format = gui_.activeVideoCaptureFormat;
  gui_.videoCaptureOutputFileName = "";
  gui_.videoCaptureTempFileName = "";
  gui_.activeVideoCaptureFormat = -1;
  gui_.syncRecordingStatusState();
  try {
    if (gui_.lockVMThread()) {
      try {
        gui_.vm.closeVideoCapture();
        gui_.getMenuItem(2).deactivate();       // "File/Record video/Stop"
      }
      catch (...) {
        gui_.unlockVMThread();
        throw;
      }
      gui_.unlockVMThread();
    }

    if ((format == 0 || format == 1) &&
        !outputFileName.empty() && !tempFileName.empty()) {
      gui_.mainWindow->label("Finalizing MP4...");
      gui_.mainWindow->cursor(FL_CURSOR_WAIT);
      Fl::redraw();
      Fl::wait(0.0);

      std::string conversionError;
      std::string stagedMP4;
      bool stageReserved = Ep128EmuVideo::reserveTemporaryMP4(
          outputFileName, stagedMP4);
      if (!stageReserved) {
        conversionError = "Cannot reserve a private MP4 staging file. ";
        conversionError += "Existing MP4 files have not been changed.";
      }
      else if (convertVideoCaptureToMP4(
                   tempFileName, stagedMP4, (format == 1), conversionError)) {
        if (Ep128EmuVideo::publishTemporaryMP4(stagedMP4, outputFileName)) {
          (void) std::remove(tempFileName.c_str());
          // The unique MP4 stage has now become the final output.
          stageReserved = false;
        }
        else {
          conversionError = "The selected MP4 file already exists or ";
          conversionError += "cannot be created. It was not changed.";
          conversionError += "\nCompleted MP4 saved at: " + stagedMP4;
          // Preserve both completed MP4 stage and original AVI for recovery.
        }
      }
      else {
        // The only MP4 we may remove is the private stage we created.
        (void) std::remove(stagedMP4.c_str());
      }
      if (!conversionError.empty()) {
        conversionError += "\nOriginal AVI: " + tempFileName;
        gui_.errorMessage(conversionError.c_str());
      }

      gui_.mainWindow->cursor(FL_CURSOR_DEFAULT);
      gui_.updateDisplay_windowTitle();
      Fl::redraw();
    }
  }
  catch (std::exception& e) {
    gui_.mainWindow->cursor(FL_CURSOR_DEFAULT);
    gui_.updateDisplay_windowTitle();
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_File_Screenshot(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.flDisplay->setScreenshotCallback(&screenshotCallback, v);
}

void Ep128EmuGUI::menuCallback_File_ScreenshotAs(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.flDisplay->setScreenshotCallback(&screenshotAsCallback, v);
}

void Ep128EmuGUI::menuCallback_File_ScreenshotSound(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  const Fl_Menu_Item *item =
      gui_.mainMenuBar->find_item("Options/Sound/Screenshot confirmation sound");
  if (item) gui_.screenshotSoundEnabled = (item->value() != 0);
}

void Ep128EmuGUI::menuCallback_File_AutoScreenshotFolder(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  std::string selected;
  std::string directory = (gui_.autoScreenshotDirectory.empty()
                           ? ep128emuDefaultScreenshotFolder()
                           : gui_.autoScreenshotDirectory);
  if (gui_.browseFile(selected, directory, "*",
                      Fl_Native_File_Chooser::BROWSE_DIRECTORY,
                      "Select folder for automatic screenshots")) {
    // The chooser's directory field is not the selected target: use
    // its actual filename, otherwise F12 could save to the parent.
    gui_.autoScreenshotDirectory = selected;
    Fl::remove_timeout(&screenshotNoticeTimeout, (void *) &gui_);
    gui_.mainWindow->copy_label("Automatic screenshot folder selected");
    Fl::add_timeout(2.0, &screenshotNoticeTimeout, (void *) &gui_);
  }
}

void Ep128EmuGUI::menuCallback_File_AutoScreenshotDefault(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.autoScreenshotDirectory.clear();
  Fl::remove_timeout(&screenshotNoticeTimeout, (void *) &gui_);
  gui_.mainWindow->copy_label("Automatic screenshots: Pictures folder");
  Fl::add_timeout(2.0, &screenshotNoticeTimeout, (void *) &gui_);
}

// Defer Quit until the nested disk event loop has restored shared controls.
// Never overlap the VM lock with worker exit or bypass durable media sync.



#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
namespace {
  static bool c09DiskPanelOpen=false;
  static Ep128EmuGUI *c09DiskPanelOwner=nullptr;
  static bool c09PendingQuit=false;
  static void c10DeferredQuitAfterPanel(void *userData) {
    Ep128EmuGUI *gui=static_cast<Ep128EmuGUI*>(userData);
    if(c09DiskPanelOpen || Fl::modal()) {
      Fl::repeat_timeout(0.02,c10DeferredQuitAfterPanel,userData);
      return;
    }
    c09PendingQuit=false;


    if(gui && gui->mainWindow && gui->mainWindow->shown())
      gui->mainWindow->do_callback();
  }
}
#endif

// Caller holds the VM lock through sync and the exit request. Inspect
// the actual ZX drive owners, not the GUI's remembered media paths.
bool Ep128EmuGUI::checkWritableSDDBeforeShutdown()
{
  c09GracefulMediaStop=false;
  if (ep128emuMachineType(vm) != 1) return true;
  ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(vm);
  ZX128::SpeccyDOSBus *sp=zx.getSpeccyDOSForTesting();
  if (sp) for (unsigned n=0;n<4;++n) {
    if (!ep128emuSDDCanGracefullyStop(sp->getDrive(n)))
      throw std::runtime_error(
          "SpeccyDOS: SDD write/sync failed on a mounted drive; "
          "quit or machine switch cancelled; restore access and retry");
  }
  ZX128::BetaDiskBus *bd=zx.getBetaDiskForTesting();
  if (bd && !bd->syncWritableCopy())
    throw std::runtime_error(
        "Beta Disk: TRD write/sync failed; quit or machine switch cancelled");
  c09GracefulMediaStop=true;
  return true;
}

// All user-initiated quit and machine-switch paths share this gate.
// quit(false) consumes the acquired VM lock, so no guest write can race
// successful preflight and shutdown.
bool Ep128EmuGUI::stopVMForGracefulShutdown()
{
  if (!lockVMThread())
    throw std::runtime_error("FDD: VM is busy; shutdown cancelled");
  try {
    for (int n=0;n<4;++n)
      if (!vm.syncFloppyDisk(n))
        throw std::runtime_error("FDD: write/sync failed; quit or machine switch cancelled; retry");
    if (typeid(vm) == typeid(Ep128::Ep128VM))
      static_cast<Ep128::Ep128VM&>(vm).syncCbmMFTDisk();
    if (!checkWritableSDDBeforeShutdown()) {
      unlockVMThread();
      return false;
    }
    vmThread.quit(false);
  }
  catch (...) {
    unlockVMThread();
    throw;
  }
  return true;
}

// Only after the original graceful sync gate and worker join.
void Ep128EmuGUI::captureRememberedZXMedia()
{
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  if(typeid(vm)!=typeid(ZX128::ZX128VM)) return;
  ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(vm);
  ZX128::SpeccyDOSBus* sp=zx.getSpeccyDOSForTesting();
  ZX128::BetaDiskBus* bd=zx.getBetaDiskForTesting();
  if(bool(sp)==bool(bd)) return;
  const unsigned f=bd?1U:0U;
  Ep128EmuZXRemount::Family& saved=c09RememberedMedia.families[f];
  saved.clear();
  if(!c09GracefulMediaStop || errorFlag ||
     !Ep128EmuZXRemount::validSHA(c09ActiveROMHash)) return;
  try {
    // No guest thread remains: capture final durable bytes, not a live cache.
    if(sp) for(unsigned n=0;n<4;++n)
      if(!sp->getDrive(n).syncNativeSDD()) return;
    if(bd && !bd->syncWritableCopy()) return;
    saved.rom=c09ActiveROMHash;
    for(unsigned n=0;n<4;++n) {
      try {
        Ep128Emu::FloppyDrive& d=sp?sp->getDrive(n):bd->getDrive(n);
        if(!d.haveDisk()) continue;
        const std::string& path=sp?(n==0?speccyDOSMountedSDDPath:
                                      c09SpeccyImagePath[n]):c09BetaImagePath[n];
        saved.slots[n]=Ep128EmuZXRemount::capture(path,f,d,
                      sp?d.isNativeSDDWritable():bd->isWritableCopyMounted(n));
      } catch(const std::exception& e) {
        Ep128EmuDiagnostic::event("ZX_REMOUNT_SAVE_SKIP",e.what());
      }
    }
  } catch(...) { saved.clear(); }
#endif
}

// Called only after explicit successful ROM install, under VMThread lock.
std::string Ep128EmuGUI::restoreRememberedZXMedia(unsigned f,const std::vector<uint8_t>& rom)
{
  std::string warnings;
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(vm);
  ZX128::SpeccyDOSBus* sp=zx.getSpeccyDOSForTesting();
  ZX128::BetaDiskBus* bd=zx.getBetaDiskForTesting();
  c09ActiveROMHash=Ep128EmuC15SHA256::hex(rom);
  c09GracefulMediaStop=false;
  Ep128EmuZXRemount::Family saved=c09RememberedMedia.families[f];
  c09RememberedMedia.families[f].clear(); // consume once; graceful quit records fresh state
  std::string* paths=f?c09BetaImagePath:c09SpeccyImagePath;
  bool* protect=f?c09BetaWriteProtect:c09SpeccyWriteProtect;
  for(unsigned n=0;n<4;++n) { paths[n].clear(); protect[n]=false; }
  if(f==0) {speccyDOSMountedSDDPath.clear();speccyDOSWriteProtect=false;}
  else betaDiskWriteProtect=false;
  if(!Ep128EmuZXRemount::compatibleROM(saved,f,c09ActiveROMHash)) return warnings;
  const bool betaRW=f==1 && Ep128EmuBetaMedia::writableROMApproved(rom);
  for(unsigned n=0;n<4;++n) {
    if(!Ep128EmuZXRemount::restore(saved.slots[n],f,n,sp,bd,betaRW,paths,warnings)) continue;
    paths[n]=saved.slots[n].path;
    protect[n]=sp?sp->getDrive(n).getIsWriteProtected():bd->isWriteProtected(n);
    if(n==0) {
      if(sp) {speccyDOSMountedSDDPath=paths[n];speccyDOSWriteProtect=protect[n];}
      else betaDiskWriteProtect=protect[n];
    }
  }
#endif
  return warnings;
}

void Ep128EmuGUI::menuCallback_File_Quit(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  // Close/cancel the native chooser before tearing down its owner.
  if(gui_.nativePickerGate.busy()) return;
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  if(c09DiskPanelOpen && c09DiskPanelOwner==&gui_) {
    if(!c09PendingQuit) {
      c09PendingQuit=true;
      // Restore temporary widget callbacks before requesting worker exit.

      gui_.c09DiskPanelClose_(false);
      Fl::add_timeout(0.02,c10DeferredQuitAfterPanel,&gui_);
    }
    return;
  }
#endif
  try {
    if (!gui_.stopVMForGracefulShutdown())
      return;
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::requestMachineRestart(int machineType)
{
  if(nativePickerGate.busy()) return;
  try {
    if (!stopVMForGracefulShutdown())
      return;
  }
  catch (std::exception& e) {
    errorMessage(e.what());
    return;
  }
  restartMachineType = machineType;
  restartLoadType = 0;
  restartLoadFileName.clear();
  try {
    // Release temporary callbacks before destroying the old VM or GUI.

#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
    if(typeid(vm)==typeid(ZX128::ZX128VM))c09DiskPanelClose_(false);
#endif
  }
  catch (std::exception& e) {
    restartMachineType = -1;
    errorMessage(e.what());
  }
}

void Ep128EmuGUI::requestMachineRestartAndLoad(
    int machineType, int loadType, const std::string& fileName)
{
  if(nativePickerGate.busy()) return;
  try {
    // Allocate before stopping the worker; publication after stop is no-throw.
    std::string pendingFileName(fileName);
    if (!stopVMForGracefulShutdown())
      return;
    restartMachineType = machineType;
    restartLoadType = loadType;
    restartLoadFileName.swap(pendingFileName);
  }
  catch (std::exception& e) {
    errorMessage(e.what());
    return;
  }
  try {
    // Release temporary callbacks before destroying the old VM or GUI.

#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
    if(typeid(vm)==typeid(ZX128::ZX128VM))c09DiskPanelClose_(false);
#endif
  }
  catch (std::exception& e) {
    restartMachineType = -1;
    restartLoadType = 0;
    restartLoadFileName.clear();
    errorMessage(e.what());
  }
}

bool Ep128EmuGUI::prepareMachineTypedLoad(
    int fileMachineType, const std::string& fileName, int loadType,
    bool addRecent)
{
  if (fileMachineType < 0)
    return true;
  if (fileMachineType > 3)
    throw Ep128Emu::Exception("unsupported machine type in file");

  int currentMachineType = ep128emuMachineType(vm);
  if (currentMachineType == fileMachineType)
    return true;
  if (currentMachineType < 0)
    throw Ep128Emu::Exception("cannot determine current machine type");

  char msg[512];
  std::snprintf(msg, sizeof(msg),
                "This file is for %s, but the current machine is %s.\n\n"
                "Switch to %s and load it?",
                Ep128Emu::File::getMachineTypeName(fileMachineType),
                Ep128Emu::File::getMachineTypeName(currentMachineType),
                Ep128Emu::File::getMachineTypeName(fileMachineType));
  int n = fl_choice("%s", "Cancel", "Switch && Load", (const char *) 0, msg);
  if (n == 1) {
    if (addRecent) {
      if (loadType == 1)
        addRecentFile(recentSnapshots, fileName);
      else if (loadType == 2)
        addRecentFile(recentConfigurations, fileName);
    }
    requestMachineRestartAndLoad(fileMachineType, loadType, fileName);
  }
  return false;
}

void Ep128EmuGUI::menuCallback_Machine_RewindCapture(
    Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.rewindCaptureUserEnabled = !gui_.rewindCaptureUserEnabled;
  gui_.applyRewindHistoryLimit();
}

void Ep128EmuGUI::menuCallback_Machine_RewindHistory16(
    Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.rewindHistoryLimitMiB = 16;
  gui_.applyRewindHistoryLimit();
}

void Ep128EmuGUI::menuCallback_Machine_RewindHistory32(
    Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.rewindHistoryLimitMiB = 32;
  gui_.applyRewindHistoryLimit();
}

void Ep128EmuGUI::menuCallback_Machine_RewindHistory64(
    Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.rewindHistoryLimitMiB = 64;
  gui_.applyRewindHistoryLimit();
}

void Ep128EmuGUI::menuCallback_Machine_RewindHistory128(
    Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.rewindHistoryLimitMiB = 128;
  gui_.applyRewindHistoryLimit();
}

void Ep128EmuGUI::menuCallback_Machine_RewindHistory256(
    Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.rewindHistoryLimitMiB = 256;
  gui_.applyRewindHistoryLimit();
}

void Ep128EmuGUI::menuCallback_Machine_RestartAsEP(Fl_Widget *o, void *v)
{
  (void) o;
  (reinterpret_cast<Ep128EmuGUI *>(v))->requestMachineRestart(0);
}

void Ep128EmuGUI::menuCallback_Machine_RestartAsZX(Fl_Widget *o, void *v)
{
  (void) o;
  (reinterpret_cast<Ep128EmuGUI *>(v))->requestMachineRestart(1);
}

void Ep128EmuGUI::menuCallback_Machine_RestartAsCPC(Fl_Widget *o, void *v)
{
  (void) o;
  (reinterpret_cast<Ep128EmuGUI *>(v))->requestMachineRestart(2);
}

void Ep128EmuGUI::menuCallback_Machine_RestartAsTVC(Fl_Widget *o, void *v)
{
  (void) o;
  (reinterpret_cast<Ep128EmuGUI *>(v))->requestMachineRestart(3);
}

void Ep128EmuGUI::menuCallback_Machine_Pause(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    Ep128Emu::VMThread::VMThreadStatus vmThreadStatus(gui_.vmThread);
    const bool pauseRequested = !vmThreadStatus.isPaused;
    gui_.vmThread.pause(pauseRequested);
    if (pauseRequested) {
      // VMThread::pause sets the flag immediately, but the old UI returned
      // before the worker had finished its in-flight 2 ms quantum. In
      // addition, completed frames can remain queued for FLTK/GL, while the
      // GL resampling ring continues to interpolate them for a few refreshes.
      // Fence execution, consume already-completed video before showing
      // PAUSED, then stop ring interpolation without touching guest VRAM.
      const int lockResult = gui_.vmThread.lock(100);
      if (lockResult == 0) {
        for (int n = 0; n < 64 && gui_.flDisplay->haveFramesPending(); n++)
          gui_.flDisplay->checkEvents();
        gui_.vmThread.unlock();
      }
    }
    gui_.flDisplay->setPresentationPaused(pauseRequested);
    gui_.emulatorWindow->redraw();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_NextFrame(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    Ep128Emu::VMThread::VMThreadStatus status(gui_.vmThread);
    if (status.isPaused) {
      if (status.rewindTimelinePosition < status.rewindTimelineLength)
        (void) gui_.vmThread.advanceRecordedFrames(1);
      else
        (void) gui_.vmThread.advanceFrame();
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_PreviousFrame(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (!gui_.oldAudioRecordingFlag && !gui_.oldVideoRecordingFlag)
      (void) gui_.vmThread.rewindFrame();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_Previous100(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (!gui_.oldAudioRecordingFlag && !gui_.oldVideoRecordingFlag)
      (void) gui_.vmThread.rewindFrames(100);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_Next100(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    (void) gui_.vmThread.advanceRecordedFrames(100);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_OldestFrame(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.oldAudioRecordingFlag || gui_.oldVideoRecordingFlag)
      return;
    Ep128Emu::VMThread::VMThreadStatus status(gui_.vmThread);
    if (status.isPaused && status.rewindFramesAvailable > 0)
      (void) gui_.vmThread.rewindFrames(status.rewindFramesAvailable);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_LatestFrame(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    Ep128Emu::VMThread::VMThreadStatus status(gui_.vmThread);
    if (status.isPaused &&
        status.rewindTimelineLength > status.rewindTimelinePosition) {
      (void) gui_.vmThread.advanceRecordedFrames(
          status.rewindTimelineLength - status.rewindTimelinePosition);
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

bool Ep128EmuGUI::cancelBasicHostSpeedForManualAction()
{
  if (typeid(vm) != typeid(Ep128::Ep128VM) || !lockVMThread())
    return false;
  const bool active = vm.getIsBasicHostFastSpeedActive();
  vm.cancelBasicHostSpeed();
  unlockVMThread();
  if (active) {
    basicHostSpeedActive = false;
    updateMenu();
  }
  return active;
}

void Ep128EmuGUI::menuCallback_Machine_FullSpeed(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.cancelBasicHostSpeedForManualAction()) return;
    Ep128Emu::ConfigurationDB::ConfigurationVariable& cv =
        gui_.config["vm.speedPercentage"];
    if ((unsigned int) cv != 0U) {
      gui_.savedSpeedPercentage = (unsigned int) cv;
      cv = 0U;
    }
    else
      cv = gui_.savedSpeedPercentage;
    gui_.applyEmulatorConfiguration();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_Speed_10(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    (void) gui_.cancelBasicHostSpeedForManualAction();
    gui_.config["vm.speedPercentage"] = 10U;
    gui_.applyEmulatorConfiguration();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_Speed_25(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    (void) gui_.cancelBasicHostSpeedForManualAction();
    gui_.config["vm.speedPercentage"] = 25U;
    gui_.applyEmulatorConfiguration();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_Speed_50(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    (void) gui_.cancelBasicHostSpeedForManualAction();
    gui_.config["vm.speedPercentage"] = 50U;
    gui_.applyEmulatorConfiguration();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_Speed_100(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    (void) gui_.cancelBasicHostSpeedForManualAction();
    gui_.config["vm.speedPercentage"] = 100U;
    gui_.applyEmulatorConfiguration();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_Speed_200(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    (void) gui_.cancelBasicHostSpeedForManualAction();
    gui_.config["vm.speedPercentage"] = 200U;
    gui_.applyEmulatorConfiguration();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_Speed_400(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    (void) gui_.cancelBasicHostSpeedForManualAction();
    gui_.config["vm.speedPercentage"] = 400U;
    gui_.applyEmulatorConfiguration();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
// The GUI thread owns controller lifecycle revisions for open disk dialogs.


namespace {
  unsigned c09ZXDiskControllerGeneration=0;




  static void c09RestoreEmulatorFocusAfterROMDisable(
      Fl_Window *mainWindow,Fl_Window *displayWindow)
  {
    if(!mainWindow || !mainWindow->shown() ||
       !displayWindow || !displayWindow->shown() || Fl::modal())
      return;
#ifdef __APPLE__
    ep128emuActivateMacOSWindow(mainWindow);
#elif defined(WIN32)
    ep128emuActivateWindowsDroppedFileWindow(mainWindow,displayWindow);
#endif
    displayWindow->take_focus();
  }
}



void Ep128EmuGUI::enableSpeccyDOSROM(const std::vector<uint8_t>& rom)
{
  std::string remountWarnings;
  if (!lockVMThread())
    throw std::runtime_error("SpeccyDOS: VM is busy; please retry");
  try {
    ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(vm);
    if (zx.getBetaDiskForTesting())
      throw std::runtime_error("SpeccyDOS: disable Beta Disk / TR-DOS first "
                               "(mutually exclusive expansions)");
    if (zx.getSpeccyDOSForTesting())
      throw std::runtime_error("SpeccyDOS: disable the active SpeccyDOS ROM "
                               "before loading another");
    if (!zx.installSpeccyDOSFirmware(rom))
      throw std::runtime_error("SpeccyDOS: invalid 8K ROM firmware");
    remountWarnings=restoreRememberedZXMedia(0U,rom);
    vmThread.clearRewindHistory();
  }
  catch (...) {unlockVMThread();throw;}
  unlockVMThread();
  ++c09ZXDiskControllerGeneration;
  updateDisplay_windowTitle();
  updateMenu();
  if(!remountWarnings.empty()) errorMessage(remountWarnings.c_str());
  if (showInformationalDialogs)
    fl_message("SpeccyDOS ROM enabled; Spectrum cold-reset complete.\n"
             "Saved disks are restored for compatible ROMs if unchanged. Snapshot/rewind remain disabled\n"
             "while the expansion is active.");
}

void Ep128EmuGUI::menuCallback_Machine_SpeccyDOSBundled1770(Fl_Widget *o,void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {g.enableSpeccyDOSROM(Ep128EmuSpeccyMedia::readBundledROM(false));}
  catch (std::exception& e) {g.errorMessage(e.what());}
}
void Ep128EmuGUI::menuCallback_Machine_SpeccyDOSBundled1772(Fl_Widget *o,void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {g.enableSpeccyDOSROM(Ep128EmuSpeccyMedia::readBundledROM(true));}
  catch (std::exception& e) {g.errorMessage(e.what());}
}

void Ep128EmuGUI::menuCallback_Machine_SpeccyDOSROM(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& g = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    std::string path;
    if (!g.browseFile(path, g.romImageDirectory, "ROM files\t*.rom",
                      Fl_Native_File_Chooser::BROWSE_FILE,
                      "Select original SpeccyDOS 8K firmware ROM")) return;
    g.enableSpeccyDOSROM(Ep128EmuSpeccyMedia::readROM(path));
  }
  catch (std::exception& e) {g.errorMessage(e.what());}
}

void Ep128EmuGUI::menuCallback_Machine_SpeccyDOSDisk(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    std::string path;
    if (!g.browseDiskImage(path, Ep128EmuDiskFolderHistory::SpeccyDOS, 0U,
                           "SpeccyDOS SDD images\t*.sdd",
                           "Insert existing SDD into drive A")) return;
    if (!g.lockVMThread())
      throw std::runtime_error("SpeccyDOS: VM is busy; please retry");
    try {
      ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(g.vm);
      ZX128::SpeccyDOSBus* dos=zx.getSpeccyDOSForTesting();
      if (!dos || !g.speccyDOSMountedSDDPath.empty())
        throw std::runtime_error("SpeccyDOS: enable ROM and eject existing disk first");
      Ep128Emu::FloppyDrive& drive=dos->getDrive(0);
      // Default is RW; OS-level read-only image falls back to native RO.
      try { drive.setDiskImageFile(path,80,2,16,256,false,true); }
      catch (...) { drive.setDiskImageFile(path,80,2,16,256,true); }
      drive.setUserWriteProtected(g.speccyDOSWriteProtect);
      g.vmThread.clearRewindHistory();
    }
    catch (...) {g.unlockVMThread();throw;}
    g.unlockVMThread();
    g.speccyDOSMountedSDDPath=path;
    g.c09SpeccyImagePath[0]=path;
    g.updateMenu();
  }
  catch (std::exception& e) {g.errorMessage(e.what());}
}

void Ep128EmuGUI::menuCallback_Machine_SpeccyDOSWriteProtect(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (!g.lockVMThread())
      throw std::runtime_error("SpeccyDOS: VM is busy; please retry");
    try {
      ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(g.vm);
      ZX128::SpeccyDOSBus* dos=zx.getSpeccyDOSForTesting();
      if (!dos) throw std::runtime_error("SpeccyDOS: enable ROM first");
      Ep128Emu::FloppyDrive& drive=dos->getDrive(0);
      if (!g.speccyDOSMountedSDDPath.empty() && !drive.isNativeSDDWritable())
        throw std::runtime_error("SpeccyDOS: file is read-only; eject to change mode");
      g.speccyDOSWriteProtect=!g.speccyDOSWriteProtect;
      if (!g.speccyDOSMountedSDDPath.empty())
        drive.setUserWriteProtected(g.speccyDOSWriteProtect);
    }
    catch (...) {g.unlockVMThread();throw;}
    g.unlockVMThread();
    g.updateMenu();
  }
  catch (std::exception& e) {g.updateMenu();g.errorMessage(e.what());}
}

void Ep128EmuGUI::menuCallback_Machine_SpeccyDOSEject(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (!g.lockVMThread())
      throw std::runtime_error("SpeccyDOS: VM is busy; please retry");
    try {
      ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(g.vm);
      if (zx.getSpeccyDOSForTesting()) {
        Ep128Emu::FloppyDrive& drive=zx.getSpeccyDOSForTesting()->getDrive(0);
        if (!drive.syncNativeSDD())
          throw std::runtime_error("SpeccyDOS: original SDD write/sync failed; eject cancelled");
        drive.setDiskImageFile("",80,2,16,256);
        g.vmThread.clearRewindHistory();
      }
    }
    catch (...) {g.unlockVMThread();throw;}
    g.unlockVMThread();
    g.speccyDOSMountedSDDPath.clear();
    g.c09SpeccyImagePath[0].clear();
    g.updateMenu();
  }
  catch (std::exception& e) {g.errorMessage(e.what());}
}

void Ep128EmuGUI::menuCallback_Machine_SpeccyDOSDisable(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (!g.lockVMThread())
      throw std::runtime_error("SpeccyDOS: VM is busy; please retry");
    try {
      ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(g.vm);
      if (zx.getSpeccyDOSForTesting())
        for (unsigned n=0;n<4;++n)
          if (!zx.getSpeccyDOSForTesting()->getDrive(n).syncNativeSDD())
            throw std::runtime_error("SpeccyDOS: SDD write/sync failed; disable cancelled");
      if (zx.getSpeccyDOSForTesting())
        g.c09RememberedMedia.families[0]=Ep128EmuZXRemount::captureFamily(
            0U,g.c09ActiveROMHash,zx.getSpeccyDOSForTesting(),0,
            g.c09SpeccyImagePath,g.speccyDOSMountedSDDPath);
      zx.removeSpeccyDOS();
      g.vmThread.clearRewindHistory();
    }
    catch (...) {g.unlockVMThread();throw;}
    g.unlockVMThread();
    ++c09ZXDiskControllerGeneration;
    g.speccyDOSMountedSDDPath.clear();
    for (unsigned n=0;n<4;++n) g.c09SpeccyImagePath[n].clear();
    g.c09ActiveROMHash.clear();
    g.updateDisplay_windowTitle();
    g.updateMenu();
    if (g.showInformationalDialogs)
      fl_message("SpeccyDOS disabled. Normal Spectrum mode restored;\n"
               "Snapshots are available again; rewind needs newly recorded "
               "frames at normal speed before Pause.");
    // Restore native key-window ownership after a successful disable, not
    // during the optional informational modal dialog. C09Refresh repeats
    // this after it re-shows the still-open disk panel.
    c09RestoreEmulatorFocusAfterROMDisable(g.mainWindow,g.emulatorWindow);
  }
  catch (std::exception& e) {g.errorMessage(e.what());}
}


void Ep128EmuGUI::enableBetaDiskROM(const std::vector<uint8_t>& rom)
{
  std::string remountWarnings;
  if (!lockVMThread())
    throw std::runtime_error("Beta Disk: VM is busy; please retry");
  try {
    ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(vm);
    if (zx.getSpeccyDOSForTesting())
      throw std::runtime_error("Beta Disk: disable SpeccyDOS first (mutually exclusive)");
    if (zx.getBetaDiskForTesting())
      throw std::runtime_error("Beta Disk: disable the existing ROM before loading another");
    if (!zx.installBetaDiskFirmware(rom))
      throw std::runtime_error("Beta Disk: invalid 16K firmware or conflicting expansion");
    remountWarnings=restoreRememberedZXMedia(1U,rom);
    vmThread.clearRewindHistory();
  }
  catch (...) {unlockVMThread();throw;}
  unlockVMThread();
  ++c09ZXDiskControllerGeneration;
  updateDisplay_windowTitle();
  updateMenu();
  if(!remountWarnings.empty()) errorMessage(remountWarnings.c_str());
  if (showInformationalDialogs)
    fl_message("Beta Disk enabled; Spectrum cold reset complete.\n"
             "Saved disks are restored for compatible ROMs if unchanged; enter TR-DOS when ready.\n"
             "Snapshots, demos and rewind are unavailable while active.");
}

void Ep128EmuGUI::menuCallback_Machine_BetaDiskBundled503(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {g.enableBetaDiskROM(Ep128EmuBetaMedia::readBundledROM(503));}
  catch (std::exception& e) {g.errorMessage(e.what());}
}
void Ep128EmuGUI::menuCallback_Machine_BetaDiskBundled504(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {g.enableBetaDiskROM(Ep128EmuBetaMedia::readBundledROM(504));}
  catch (std::exception& e) {g.errorMessage(e.what());}
}
void Ep128EmuGUI::menuCallback_Machine_BetaDiskBundled604(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {g.enableBetaDiskROM(Ep128EmuBetaMedia::readBundledROM(604));}
  catch (std::exception& e) {g.errorMessage(e.what());}
}

void Ep128EmuGUI::menuCallback_Machine_BetaDiskROM(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    std::string path;
    if (!g.browseFile(path,g.romImageDirectory,"Raw ROM files\t*.rom",
                      Fl_Native_File_Chooser::BROWSE_FILE,
                      "Select original Beta Disk/TR-DOS 16K raw ROM")) return;
    g.enableBetaDiskROM(Ep128EmuBetaMedia::readROM(path));
  }
  catch (std::exception& e) {g.errorMessage(e.what());}
}

// The manual action and the reset auto-entry share the EXACT same ROM,
// K-prompt and cursor guard. Call only while the VM thread is locked.
static const char *ep128emuBetaDOSPromptError(ZX128::ZX128VM& zx)
{
  ZX128::BetaDiskBus *beta=zx.getBetaDiskForTesting();
  if (!beta) return "TR-DOS: enable a Beta Disk ROM first";
  if (beta->isROMSelected())
    return "TR-DOS: already executing the Beta ROM";
  const bool is128=(zx.getMemoryPage(1)==0x05 && zx.getMemoryPage(2)==0x02);
  const uint8_t romPage=zx.getMemoryPage(0);
  if ((is128 && romPage!=0x81) || (!is128 && romPage!=0x80))
    return "TR-DOS: select original 48 BASIC first (Spectrum 128 menu)";
  const uint16_t pc=zx.getProgramCounter();
  const uint16_t editLine=uint16_t(zx.readMemory(0x5C59,true)) |
                          uint16_t(zx.readMemory(0x5C5A,true)<<8);
  const uint16_t cursor=uint16_t(zx.readMemory(0x5C5B,true)) |
                        uint16_t(zx.readMemory(0x5C5C,true)<<8);
  const bool basicIdleROM=((pc>=0x1500 && pc<=0x17FF) ||
                           (pc>=0x10A0 && pc<=0x10C0));
  if (!basicIdleROM || editLine<0x5B00 || editLine>0xEFFF ||
      editLine!=cursor || zx.readMemory(editLine,true)!=0x0D ||
      (zx.readMemory(0x5C3B,true)&0xC0)!=0)
    return "TR-DOS: enter only from a blank Spectrum 48 BASIC K prompt. "
           "Press ENTER on an empty BASIC line and try again.";
  return (const char*)0;
}

// Only send original ZX48 BASIC keyboard tokens when guest is demonstrably
// idle at its K prompt. Never call setProgramCounter or forge a Z80 stack.
void Ep128EmuGUI::menuCallback_Machine_BetaDiskEnterDOS(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (typeid(g.vm)!=typeid(ZX128::ZX128VM))
      throw std::runtime_error("TR-DOS: switch to ZX Spectrum before entering DOS");
    if (g.betaDOSInputStep>=0 || g.archiveAutoRunPhase>=0)
      throw std::runtime_error("TR-DOS: another automated keyboard sequence is running");
    Ep128Emu::VMThread::VMThreadStatus status(g.vmThread);
    if (status.isPaused)
      throw std::runtime_error("TR-DOS: resume emulation before entering DOS");
    if (!g.lockVMThread())
      throw std::runtime_error("TR-DOS: VM is busy; please retry");
    try {
      ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(g.vm);
      const char *reason=ep128emuBetaDOSPromptError(zx);
      if (reason) throw std::runtime_error(reason);
    }
    catch (...) {g.unlockVMThread();throw;}
    g.unlockVMThread();
    g.cancelBetaDOSAutoEnter();
    g.betaDOSInputStep=0;
    g.betaDOSInputPressed=false;
    g.updateMenu();
    Fl::add_timeout(0.020,&Ep128EmuGUI::betaDOSInputCallback,(void *)&g);
  }
  catch (std::exception& e) {g.errorMessage(e.what());}
}
// A reset, a successful TRD insert, or enabling the preference arms the same
// bounded guest-state wait. No ROM/PC override, no forced 128->48 BASIC switch.
void Ep128EmuGUI::cancelBetaDOSAutoEnter()
{
  Fl::remove_timeout(&Ep128EmuGUI::betaDOSAutoEnterCallback, (void *)this);
  betaDOSAutoEnterPolls=0;
}

void Ep128EmuGUI::armBetaDOSAutoEnterIfReady()
{
  cancelBetaDOSAutoEnter();
  if (!betaDOSAutoEnterOnReset ||
      typeid(vm)!=typeid(ZX128::ZX128VM) ||
      betaDOSInputStep>=0 || archiveAutoRunPhase>=0)
    return;
  betaDOSAutoEnterPolls=1;
  Fl::add_timeout(0.30,&Ep128EmuGUI::betaDOSAutoEnterCallback,(void*)this);
}

void Ep128EmuGUI::betaDOSAutoEnterCallback(void *userData)
{
  Ep128EmuGUI *g=(Ep128EmuGUI*)userData;
  if (g) g->betaDOSAutoEnterTick();
}

void Ep128EmuGUI::betaDOSAutoEnterTick()
{
  if (betaDOSAutoEnterPolls<=0) return;
  if (!betaDOSAutoEnterOnReset ||
      typeid(vm)!=typeid(ZX128::ZX128VM) ||
      betaDOSInputStep>=0 || archiveAutoRunPhase>=0 ||
      betaDOSAutoEnterPolls>=100) {
    cancelBetaDOSAutoEnter();
    return;
  }
  Ep128Emu::VMThread::VMThreadStatus status(vmThread);
  if (status.isPaused) {cancelBetaDOSAutoEnter();return;}
  if (lockVMThread(50)) {
    bool mounted=false, prompt=false;
    try {
      ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(vm);
      ZX128::BetaDiskBus *b=zx.getBetaDiskForTesting();
      mounted=(b!=0 && b->isDiskMounted());
      prompt=mounted && (ep128emuBetaDOSPromptError(zx)==0);
    }
    catch (...) {unlockVMThread();cancelBetaDOSAutoEnter();return;}
    unlockVMThread();
    if (!mounted) {cancelBetaDOSAutoEnter();return;}
    if (prompt) {
      // The guest prompt was already validated under the VM lock above.
      // Do not sample its transient ROM PC a second time after unlocking.
      cancelBetaDOSAutoEnter();
      betaDOSInputStep=0;
      betaDOSInputPressed=false;
      updateMenu();
      Fl::add_timeout(0.020,&Ep128EmuGUI::betaDOSInputCallback,(void *)this);
      return;
    }
  }
  betaDOSAutoEnterPolls++;
  Fl::add_timeout(0.15,&Ep128EmuGUI::betaDOSAutoEnterCallback,(void*)this);
}

void Ep128EmuGUI::menuCallback_Machine_BetaDiskAutoEnter(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI*>(v));
  const Fl_Menu_Item *item=g.mainMenuBar->find_item(
      "Machine/Beta Disk/Auto-enter TR-DOS after reset or TRD insert");
  g.betaDOSAutoEnterOnReset=(item && item->value()!=0);
  if (!g.betaDOSAutoEnterOnReset) g.cancelBetaDOSAutoEnter();
  else g.armBetaDOSAutoEnterIfReady();  // Turning ON with a disk already mounted.
  g.updateMenu();
}

void Ep128EmuGUI::betaDOSInputCallback(void *userData)
{
  Ep128EmuGUI *g=reinterpret_cast<Ep128EmuGUI *>(userData);
  if(g)g->betaDOSInputTick();
}
void Ep128EmuGUI::betaDOSInputTick()
{
  if(betaDOSInputStep<0)return;
  if(size_t(betaDOSInputStep)>=Ep128EmuBetaMedia::enterDOSKeyCount) {
    betaDOSInputStep=-1;
    betaDOSInputPressed=false;
    updateMenu();
    emulatorWindow->take_focus();
    return;
  }
  const Ep128EmuBetaMedia::GuestKey& k=
      Ep128EmuBetaMedia::enterDOSKeys[betaDOSInputStep];
  if(!betaDOSInputPressed) {
    vmThread.setKeyboardState(k.first,true);
    if(k.second!=255)vmThread.setKeyboardState(k.second,true);
    betaDOSInputPressed=true;
    Fl::add_timeout(0.080,&Ep128EmuGUI::betaDOSInputCallback,(void *)this);
  }
  else {
    vmThread.setKeyboardState(k.first,false);
    if(k.second!=255)vmThread.setKeyboardState(k.second,false);
    betaDOSInputPressed=false;
    ++betaDOSInputStep;
    Fl::add_timeout(0.060,&Ep128EmuGUI::betaDOSInputCallback,(void *)this);
  }
}

void Ep128EmuGUI::menuCallback_Machine_BetaDiskTRD(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (g.betaDOSInputStep>=0 || g.archiveAutoRunPhase>=0)
      throw std::runtime_error("Beta Disk: wait for pending keyboard action");
    std::string path;
    if (!g.browseDiskImage(path, Ep128EmuDiskFolderHistory::TRDOS, 0U,
                           "TR-DOS images\t*.trd",
                           "Insert existing TRD into drive A")) return;
    if (!g.lockVMThread())
      throw std::runtime_error("Beta Disk: VM is busy; please retry");
    try {
      ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(g.vm);
      ZX128::BetaDiskBus* beta=zx.getBetaDiskForTesting();
      if (!beta || beta->isDiskMounted())
        throw std::runtime_error("Beta Disk: enable ROM and eject existing disk first");
      const Ep128EmuBetaMedia::StagedTRD media=
          Ep128EmuBetaMedia::inspectTRDWritableExisting(path);
      std::vector<uint8_t> firmware(16384U);
      for (size_t i=0;i<firmware.size();++i)
        firmware[i]=beta->readROM(uint16_t(i));
      if (Ep128EmuBetaMedia::writableROMApproved(firmware)) {
        try { beta->mountWritableTRD(media.path,media.tracks,media.sides); }
        catch (...) { beta->mountProtectedExisting(media.path,media.tracks,media.sides); }
      }
      else beta->mountProtectedExisting(media.path,media.tracks,media.sides);
      beta->setWriteProtected(g.betaDiskWriteProtect || !beta->isWritableCopyMounted());
      g.vmThread.clearRewindHistory();
    }
    catch (...) {g.unlockVMThread();throw;}
    g.unlockVMThread();
    g.c09BetaImagePath[0]=path;
    g.updateMenu();
    // A newly mounted TRD completes the user's ROM + disk setup.
    // Trigger only the existing bounded, guarded 48 BASIC K-prompt entry.
    g.armBetaDOSAutoEnterIfReady();
  }
  catch (std::exception& e) {g.errorMessage(e.what());}
}

void Ep128EmuGUI::menuCallback_Machine_BetaDiskWriteProtect(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (g.betaDOSInputStep>=0 || g.archiveAutoRunPhase>=0)
      throw std::runtime_error("Beta Disk: wait for pending keyboard action");
    if (!g.lockVMThread())
      throw std::runtime_error("Beta Disk: VM is busy; please retry");
    try {
      ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(g.vm);
      ZX128::BetaDiskBus* beta=zx.getBetaDiskForTesting();
      if (!beta) throw std::runtime_error("Beta Disk: enable ROM first");
      if (beta->isDiskMounted() && !beta->isWritableCopyMounted())
        throw std::runtime_error("Beta Disk: file or ROM is read-only; eject first");
      g.betaDiskWriteProtect=!g.betaDiskWriteProtect;
      if (beta->isDiskMounted())
        beta->setWriteProtected(g.betaDiskWriteProtect);
    }
    catch (...) {g.unlockVMThread();throw;}
    g.unlockVMThread();
    g.updateMenu();
  }
  catch (std::exception& e) {g.updateMenu();g.errorMessage(e.what());}
}

void Ep128EmuGUI::menuCallback_Machine_BetaDiskEject(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if(g.betaDOSInputStep>=0)
      throw std::runtime_error("TR-DOS: wait until DOS entry finishes");
    if (!g.lockVMThread())
      throw std::runtime_error("Beta Disk: VM is busy; please retry");
    try {
      ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(g.vm);
      ZX128::BetaDiskBus *beta=zx.getBetaDiskForTesting();
      if (!beta)
        throw std::runtime_error("Beta Disk: firmware is not enabled");
      beta->ejectReadOnly();
      g.vmThread.clearRewindHistory();
    }
    catch (...) {g.unlockVMThread();throw;}
    g.unlockVMThread();
    Ep128EmuBetaMedia::removeTemporary(g.betaDiskTemporaryDiskFile);
    g.betaDiskTemporaryDiskFile.clear();
    g.c09BetaImagePath[0].clear();
    g.updateMenu();
  }
  catch (std::exception& e) {g.errorMessage(e.what());}
}

void Ep128EmuGUI::menuCallback_Machine_BetaDiskDisable(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if(g.betaDOSInputStep>=0)
      throw std::runtime_error("TR-DOS: wait until DOS entry finishes");
    if (!g.lockVMThread())
      throw std::runtime_error("Beta Disk: VM is busy; please retry");
    try {
      ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(g.vm);
      if (!zx.getBetaDiskForTesting())
        throw std::runtime_error("Beta Disk: firmware is not enabled");
      ZX128::BetaDiskBus *beta=zx.getBetaDiskForTesting();
      if (!beta->syncWritableCopy())
        throw std::runtime_error("Beta Disk: TRD sync failed; disable cancelled");
      g.c09RememberedMedia.families[1]=Ep128EmuZXRemount::captureFamily(
          1U,g.c09ActiveROMHash,0,beta,g.c09BetaImagePath,
          g.speccyDOSMountedSDDPath);
      for (unsigned n=0;n<4;++n) beta->ejectReadOnly(n);
      zx.removeBetaDisk();  // all four writable media durably ejected
      g.vmThread.clearRewindHistory();
    }
    catch (...) {g.unlockVMThread();throw;}
    g.unlockVMThread();
    ++c09ZXDiskControllerGeneration;
    Ep128EmuBetaMedia::removeTemporary(g.betaDiskTemporaryDiskFile);
    g.betaDiskTemporaryDiskFile.clear();
    for (unsigned n=0;n<4;++n) g.c09BetaImagePath[n].clear();
    g.c09ActiveROMHash.clear();
    g.updateDisplay_windowTitle();
    g.updateMenu();
    if (g.showInformationalDialogs)
      fl_message("Beta Disk disabled and Spectrum cold reset complete.\n"
               "Snapshots are available again; rewind needs newly recorded "
               "frames at normal speed before Pause.");
    // Restore native key-window ownership after a successful disable, not
    // during the optional informational modal dialog. C09Refresh repeats
    // this after it re-shows the still-open disk panel.
    c09RestoreEmulatorFocusAfterROMDisable(g.mainWindow,g.emulatorWindow);
  }
  catch (std::exception& e) {g.errorMessage(e.what());}
}

#endif // __APPLE__ || WIN32 || __linux__

void Ep128EmuGUI::menuCallback_Machine_OpenTape(Fl_Widget *o, void *v)
{
#ifdef WIN32
  ep128emuWindowsGuiTrace("CALLBACK-ALT-T-TAPE", -1, 0, 0);
#endif
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    std::string tmp;
    if (gui_.browseFile(tmp, gui_.tapeImageDirectory,
                        "Tape files\t*.{tap,wav,aif,aiff,au,snd,tzx,cdt}",
                        Fl_Native_File_Chooser::BROWSE_FILE,
                        "Select tape image file")) {
      gui_.openTapeImageFile(tmp, true);
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

unsigned int Ep128EmuGUI::getEffectiveTapeMotorSpinUpDelayMs() const
{
  // Use the selected speed, not measured FPS (which fluctuates).
  // Archive Drag & Run temporarily overrides VMThread speed to No limit.
  if (config.vm.speedPercentage != 100U || archiveAutoRunSpeedOverrideActive)
    return 0U;
  return uint32_t(tapeMotorSpinUpDelayMs);
}

void Ep128EmuGUI::setTapeMotorSpinUpDelay(int ms)
{
  if (typeid(vm) != typeid(Ep128::Ep128VM))
    return;
  if (ms == tapeMotorSpinUpDelayMs)
    return;
  if (!lockVMThread())
    return;
  try {
    tapeMotorSpinUpDelayMs = ms;
    static_cast<Ep128::Ep128VM&>(vm).setTapeMotorSpinUpDelayMs(
        getEffectiveTapeMotorSpinUpDelayMs());
    // Rewind history is no longer valid after changing host tape timing.
    vmThread.clearRewindHistory();
  }
  catch (...) {
    unlockVMThread();
    throw;
  }
  unlockVMThread();
  updateMenu();
}

void Ep128EmuGUI::menuCallback_Machine_TapeSpin0(Fl_Widget *, void *v)
{
  reinterpret_cast<Ep128EmuGUI *>(v)->setTapeMotorSpinUpDelay(0);
}

void Ep128EmuGUI::menuCallback_Machine_TapeSpin500(Fl_Widget *, void *v)
{
  reinterpret_cast<Ep128EmuGUI *>(v)->setTapeMotorSpinUpDelay(500);
}

void Ep128EmuGUI::menuCallback_Machine_TapeSpin1000(Fl_Widget *, void *v)
{
  reinterpret_cast<Ep128EmuGUI *>(v)->setTapeMotorSpinUpDelay(1000);
}

void Ep128EmuGUI::menuCallback_Machine_TapeSpin1500(Fl_Widget *, void *v)
{
  reinterpret_cast<Ep128EmuGUI *>(v)->setTapeMotorSpinUpDelay(1500);
}

void Ep128EmuGUI::menuCallback_Machine_TapeForce(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.config["tape.forceMotorOn"] = !gui_.config.tape.forceMotorOn;
    gui_.applyEmulatorConfiguration(true);
    gui_.updateMenu();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

bool Ep128EmuGUI::openAutoNamedPrinterFile()
{
  std::string path;
  printerOutputFile = Ep128Emu::createBasicListingFile(
      printerAutoDirectory, printerAutoPending, path);
  printerAutoName = false;
  if (!printerOutputFile) return false;
  const bool ok = std::fwrite(printerAutoPending.data(), 1,
      printerAutoPending.size(), printerOutputFile) == printerAutoPending.size()
      && std::fflush(printerOutputFile) == 0;
  printerAutoPending.clear();
  return ok;
}

void Ep128EmuGUI::closePrinterOutputFile()
{
  if (printerAutoName && !printerAutoPending.empty()) {
    if (!openAutoNamedPrinterFile()) {
      // A pending short first line must not silently disappear on close.
      std::fprintf(stderr, "Automatic printer text output failed.\n");
      if (!exitFlag)
        errorMessage("Cannot save automatic printer text output.");
    }
  }
  printerAutoName = false;
  printerAutoPending.clear();
  printerAutoPolls = 0;
  if (printerOutputFile) {
    std::fflush(printerOutputFile);
    std::fclose(printerOutputFile);
    printerOutputFile = (std::FILE *) 0;
  }
}

void Ep128EmuGUI::pollPrinterOutput()
{
  if (printerOutputFormat==2) {
    try { drainEscpPrinter(); } catch (...) { /* queued/pending bytes retained */ }
    return;
  }
  // On a machine restart the old Enterprise GUI is still processing FLTK
  // callbacks after VMThread::quit(false), including nested error dialogs.
  // Do not poll its printer once teardown has started.
  // FileIO/TASMON F1 invokes the native chooser FROM the VM thread. The
  // VM cannot acknowledge a second GUI-side lock until that picker returns.
  // Keep captured printer data queued and resume polling immediately after.
  if (exitFlag || nativePickerGate.busy() ||
      guestFileIOPickerActive.load(std::memory_order_acquire) ||
      typeid(vm) != typeid(Ep128::Ep128VM) || !printerCaptureEnabled)
    return;
  // The guest FileIO callback can enter its native chooser AFTER the atomic
  // check above, while this GUI thread already holds the FLTK lock. Waiting
  // two seconds in lockVMThread() then deadlocks the chooser against FLTK
  // and produces a false VM-unresponsive modal error. Printer capture is a
  // best-effort periodic drain: bound each attempt to 10 ms, silently defer
  // on contention, and leave all queued bytes untouched for the next poll.
  // Do not weaken normal explicit GUI operations' VM lock/error handling.
  if (vmThread.lock(10) != 0)
    return;
  std::string bytes;
  uint64_t overflows = 0U;
  Ep128::Ep128VM& ep = static_cast<Ep128::Ep128VM&>(vm);
  ep.drainPrinterOutput(bytes);
  overflows = ep.getPrinterOverflowCount();
  unlockVMThread();
  if (printerAutoName && !printerOutputFile) {
    printerAutoPending += bytes;
    bytes.clear();
    if (!printerAutoPending.empty() &&
        (printerAutoPending.find_first_of("\r\n") != std::string::npos ||
         printerAutoPending.size() >= 256U || ++printerAutoPolls >= 5U)) {
      if (!openAutoNamedPrinterFile()) {
        closePrinterOutputFile();
        printerCaptureEnabled = false;
        if (lockVMThread()) {
          ep.setPrinterCaptureEnabled(false);
          unlockVMThread();
        }
        updateMenu();
        errorMessage("Cannot save automatic printer text output.");
        return;
      }
    }
  }
  if (bytes.empty() && overflows == printerOverflowReported)
    return;
  if (!bytes.empty() && !printerOutputFile) {
    // FLTK macOS native Save dialog does not expose a reliable selected
    // filter index (FLTK 1.4 API explicitly documents the limitation).
    // Make extension an explicit persistent menu preference, not a guessed
    // property of the chooser's active file filter.
    const bool raw = (printerOutputFormat == 1);
    const char *ext = (raw ? "raw" : "txt");
    std::string name(raw ? "ep128-printer.raw" : "ep128-printer.txt");
    if (!browseFile(name, printerOutputDirectory,
                    raw ? "RAW printer bytes\t*.raw" : "Text files\t*.txt",
                    Fl_Native_File_Chooser::BROWSE_SAVE_FILE,
                    raw ? "Save RAW printer bytes (.raw)"
                        : "Save printer text bytes (.txt)")) {
      // Cancel means ignore this print job; virtual READY remains asserted
      // so guest software never waits indefinitely for an absent printer.
      printerCaptureEnabled = false;
      if (lockVMThread()) {
        ep.setPrinterCaptureEnabled(false);
        unlockVMThread();
      }
      updateMenu();
      return;
    }
    const std::string chooserName(name);
    Ep128Emu::setFileNameExtension(name, ext);
    // The system's Save-as overwrite confirmation may refer to the name
    // *before* suffix normalization, as in the PNG screenshot workflow.
    // Never silently truncate a differently named existing destination.
    if (name != chooserName) {
      std::FILE *existing = fl_fopen(name.c_str(), "rb");
      if (existing) {
        std::fclose(existing);
        if (fl_choice("Replace the existing printer output file?\n%s",
                      "Cancel", "Replace", 0, name.c_str()) != 1) {
          // The already drained first bytes are intentionally discarded, as
          // when the native chooser is canceled. Never silently overwrite.
          printerCaptureEnabled = false;
          if (lockVMThread()) {
            ep.setPrinterCaptureEnabled(false);
            unlockVMThread();
          }
          updateMenu();
          return;
        }
      }
    }
    printerOutputFile = fl_fopen(name.c_str(), "wb");
    if (!printerOutputFile) {
      std::string msg("Cannot open printer output file: ");
      msg += name;
      printerCaptureEnabled = false;
      if (lockVMThread()) {
        ep.setPrinterCaptureEnabled(false);
        unlockVMThread();
      }
      updateMenu();
      errorMessage(msg.c_str());
      return;
    }
  }
  if (printerOutputFile && !bytes.empty()) {
    if (std::fwrite(bytes.data(), 1, bytes.size(), printerOutputFile) !=
          bytes.size() || std::fflush(printerOutputFile) != 0) {
      closePrinterOutputFile();
      printerCaptureEnabled = false;
      if (lockVMThread()) {
        ep.setPrinterCaptureEnabled(false);
        unlockVMThread();
      }
      updateMenu();
      errorMessage("Printer output write failed; capture disabled.");
      return;
    }
  }
  if (overflows != printerOverflowReported) {
    printerOverflowReported = overflows;
    errorMessage("Printer buffer overflow: some printer bytes were lost.");
  }
}

void Ep128EmuGUI::setPrinterOutputFormat(int fmt)
{
  if (printerOutputFormat == fmt)
    return;
  if (printerOutputFormat==2) {
    try{if(!drainEscpPrinter()){errorMessage("Printer busy; output format unchanged.");return;}}catch(...){errorMessage("Printer data retained; output format unchanged.");return;}
  }
  if (printerOutputFile || printerAutoName)
    pollPrinterOutput();   // flush the old file before switching formats
  closePrinterOutputFile();
  printerOutputFormat = fmt;
  updateMenu();
}

// Keep the parallel and IEC streams independent, but use the same paper,
// preview and export engine. Only the transport drain holds the VM lock.
bool Ep128EmuGUI::drainEscpPrinter()
{
  if(exitFlag || nativePickerGate.busy() ||
     guestFileIOPickerActive.load(std::memory_order_acquire) ||
     typeid(vm)!=typeid(Ep128::Ep128VM)) return false;
  escpPrinterSpool.setParallelMechanical(!escpPrinterFast);
  if(!escpPrinterPending.empty()){
    escpPrinterSpool.appendParallel(escpPrinterPending,escpPrinterRejected);
    escpPrinterPending.clear();escpPrinterLastCommitted=escpPrinterRejected;
  }
  if(printerOutputFormat==2 && printerCaptureEnabled){
    if(vmThread.lock(10)!=0)return false;
    try{
      Ep128::Ep128VM& ep=static_cast<Ep128::Ep128VM&>(vm);
      ep.drainPrinterOutput(escpPrinterPending);
      const uint64_t total=ep.getPrinterOverflowCount();
      escpPrinterRejected+=total>=printerOverflowReported?total-printerOverflowReported:total;
      printerOverflowReported=total;
    }catch(...){unlockVMThread();throw;}
    unlockVMThread();
    if(!escpPrinterPending.empty()||escpPrinterRejected!=escpPrinterLastCommitted){
      escpPrinterSpool.appendParallel(escpPrinterPending,escpPrinterRejected);
      escpPrinterPending.clear();escpPrinterLastCommitted=escpPrinterRejected;
    }
  }
  if(escpPrinterPreview && escpPrinterPreview->shown())escpPrinterPreview->refresh();
  return true;
}

void Ep128EmuGUI::showEscpPrinterPreview()
{
  if(typeid(vm)!=typeid(Ep128::Ep128VM))return;
  try {
    if(!cbmMftEnabled){
      setPrinterOutputFormat(2);
      if(printerOutputFormat!=2)return;
      if(!printerCaptureEnabled){
        if(!lockVMThread())return;
        static_cast<Ep128::Ep128VM&>(vm).setPrinterCaptureEnabled(true);
        unlockVMThread();printerCaptureEnabled=true;printerCaptureOptInVersion=1;
      }
    }
    if(!drainEscpPrinter())throw std::runtime_error("Printer busy; try again.");
    if(!escpPrinterPreview){
      Fl_Group* previous=Fl_Group::current();Fl_Group::current(0);
      struct Actions {
        static void raw(void* owner){static_cast<Ep128EmuGUI*>(owner)->saveEscpPrinterRaw();}
        static void newPaper(void* owner){static_cast<Ep128EmuGUI*>(owner)->newEscpPrinterPaper();}
        static bool drain(void* owner){return static_cast<Ep128EmuGUI*>(owner)->drainEscpPrinter();}
        static std::FILE* choose(void* owner){
          Ep128EmuGUI& g=*static_cast<Ep128EmuGUI*>(owner);
          std::string name="ep128-printer.pdf";
          if(!g.browseFile(name,g.printerOutputDirectory,"PDF document	*.pdf",Fl_Native_File_Chooser::BROWSE_SAVE_FILE,"Save printer preview PDF (new file)"))return 0;
          std::FILE* f=Ep128Emu::fileOpen(name.c_str(),"wbx");
          if(!f)throw std::runtime_error("Cannot create a new PDF file; choose a different name");
          return f;
        }
      };
      try{escpPrinterPreview=new CbmPrinterPreviewWindow(escpPrinterSpool,Actions::choose,this,Actions::raw,Actions::newPaper,Actions::drain,true);}
      catch(...){Fl_Group::current(previous);throw;}
      Fl_Group::current(previous);positionAuxiliaryWindow(escpPrinterPreview);
    }
    escpPrinterPreview->refresh();escpPrinterPreview->show();updateMenu();
    if(cbmMftEnabled) errorMessage("CBM-MFT uses the Enterprise parallel port. Disable CBM-MFT to capture standard PRINTER: output.");
  }catch(const std::exception& e){errorMessage(e.what());}
}

void Ep128EmuGUI::closeEscpPrinterPreview()
{
  if(escpPrinterPreview){escpPrinterPreview->hide();delete escpPrinterPreview;escpPrinterPreview=0;}
}

void Ep128EmuGUI::saveEscpPrinterRaw()
{
  try{
    if(!drainEscpPrinter())throw std::runtime_error("Printer busy; raw data retained.");
    const std::string bytes=escpPrinterSpool.bytes();if(bytes.empty())return;
    std::string name="ep128-printer.raw";
    if(!browseFile(name,printerOutputDirectory,"RAW printer bytes	*.raw",Fl_Native_File_Chooser::BROWSE_SAVE_FILE,"Save printer raw output (new file)"))return;
    std::FILE* f=Ep128Emu::fileOpen(name.c_str(),"wbx");
    if(!f)throw std::runtime_error("Cannot create a new RAW file; choose a different name.");
    bool wrote=std::fwrite(bytes.data(),1,bytes.size(),f)==bytes.size();bool closed=std::fclose(f)==0;
    if(!wrote||!closed)throw std::runtime_error("Printer export failed; partial file may remain. Raw data retained.");
  }catch(const std::exception& e){errorMessage(e.what());}
}

void Ep128EmuGUI::newEscpPrinterPaper()
{
  try{
    if(!drainEscpPrinter())throw std::runtime_error("Printer busy; paper retained.");
    const size_t count=escpPrinterSpool.records().size();
    const uint64_t rejected=escpPrinterSpool.overflow(),revision=escpPrinterSpool.revision();
    if(!count&&!rejected)return;
    if(fl_choice("Finish the guest print job and save any output you need first. Discard the current document and start new paper?","Cancel","New paper",0)!=1)return;
    if(!drainEscpPrinter()||escpPrinterSpool.records().size()!=count||escpPrinterSpool.overflow()!=rejected||escpPrinterSpool.revision()!=revision)
      throw std::runtime_error("Printer output changed; paper retained.");
    escpPrinterSpool.newPaper();if(escpPrinterPreview)escpPrinterPreview->refresh();
  }catch(const std::exception& e){errorMessage(e.what());}
}

void Ep128EmuGUI::menuCallback_Machine_PrinterFast(Fl_Widget *,void* v)
{
  Ep128EmuGUI& g=*static_cast<Ep128EmuGUI*>(v);
  const Fl_Menu_Item* m=g.mainMenuBar->find_item("Machine/Printer/Fast printing");
  g.escpPrinterFast=m&&m->value()!=0;
  if(g.escpPrinterSpool.parallelMechanical()==g.escpPrinterFast){
    updateCbmPrinterAudio(false);
    printerSoundRoute=CbmPrinterSound::PrinterSoundRoute();
    g.escpPrinterSpool.setParallelMechanical(!g.escpPrinterFast);
    if(g.escpPrinterPreview&&g.escpPrinterPreview->shown())g.escpPrinterPreview->refresh();
  }
  g.updateMenu();
}

void Ep128EmuGUI::menuCallback_Machine_PrinterPreview(Fl_Widget *,void* v)
{
  static_cast<Ep128EmuGUI*>(v)->showEscpPrinterPreview();
}

void Ep128EmuGUI::menuCallback_Machine_PrinterFormatText(Fl_Widget *, void *v)
{
  reinterpret_cast<Ep128EmuGUI *>(v)->setPrinterOutputFormat(0);
}

void Ep128EmuGUI::menuCallback_Machine_PrinterFormatRaw(Fl_Widget *, void *v)
{
  reinterpret_cast<Ep128EmuGUI *>(v)->setPrinterOutputFormat(1);
}

void Ep128EmuGUI::menuCallback_Machine_PrinterCapture(Fl_Widget *, void *v)
{
  Ep128EmuGUI& gui_ = *reinterpret_cast<Ep128EmuGUI *>(v);
  const Fl_Menu_Item *m =
      gui_.mainMenuBar->find_item("Machine/Printer/Capture printer output");
  const bool enable = (m && m->value() != 0);
  if (!enable && gui_.printerOutputFormat==2) {
    try { if(!gui_.drainEscpPrinter()) {gui_.updateMenu();return;} }
    catch (...) {gui_.updateMenu();gui_.errorMessage("Printer is busy; capture unchanged.");return;}
  }
  if (!enable) {
    if (gui_.printerAutoName || gui_.printerOutputFile)
      gui_.pollPrinterOutput();
    gui_.closePrinterOutputFile();
  }
  gui_.printerCaptureEnabled = enable;
  gui_.printerCaptureOptInVersion = 1;
  if (gui_.lockVMThread()) {
    static_cast<Ep128::Ep128VM&>(gui_.vm).setPrinterCaptureEnabled(enable);
    gui_.unlockVMThread();
  }
  gui_.updateMenu();
}

void Ep128EmuGUI::menuCallback_Machine_PrinterAutoListing(Fl_Widget *, void *v)
{
  Ep128EmuGUI& g = *reinterpret_cast<Ep128EmuGUI *>(v);
  if (typeid(g.vm) != typeid(Ep128::Ep128VM)) return;
  if (g.cbmMftEnabled) {
    g.errorMessage("Disable CBM-MFT to capture standard PRINTER: output.");
    return;
  }
  if (!g.lockVMThread()) return;
  const bool playing = g.vm.getIsPlayingDemo();
  g.unlockVMThread();
  if (playing) {
    g.errorMessage("Automatic listing capture is not available during demo playback.");
    return;
  }
  g.setPrinterOutputFormat(0);
  if (g.printerOutputFormat != 0) return;
  g.pollPrinterOutput();
  g.closePrinterOutputFile();
  if (!g.lockVMThread()) return;
  if (g.vm.getIsPlayingDemo()) {
    g.unlockVMThread();
    g.errorMessage("Automatic listing capture is not available during demo playback.");
    return;
  }
  g.printerAutoDirectory = g.vm.getWorkingDirectory();
  static_cast<Ep128::Ep128VM&>(g.vm).setPrinterCaptureEnabled(true);
  g.unlockVMThread();
  g.printerCaptureEnabled = true;
  g.printerCaptureOptInVersion = 1;
  g.printerAutoName = true;
  g.printerAutoPolls = 0;
  g.updateMenu();
}

void Ep128EmuGUI::menuCallback_Machine_PrinterNewFile(Fl_Widget *, void *v)
{
  Ep128EmuGUI& gui_ = *reinterpret_cast<Ep128EmuGUI *>(v);
  gui_.pollPrinterOutput(); // preserve all previously acknowledged bytes
  gui_.closePrinterOutputFile();
  gui_.printerCaptureEnabled = true;
  gui_.printerCaptureOptInVersion = 1;
  if (gui_.lockVMThread()) {
    static_cast<Ep128::Ep128VM&>(gui_.vm).setPrinterCaptureEnabled(true);
    gui_.unlockVMThread();
  }
  gui_.updateMenu();
}

void Ep128EmuGUI::menuCallback_Machine_TapePlay(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.vmThread.tapePlay();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
    return;
  }
  gui_.tapeButtonState = 1;
}

void Ep128EmuGUI::menuCallback_Machine_TapeStop(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.vmThread.tapeStop();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
    return;
  }
  gui_.tapeButtonState = 0;
}

void Ep128EmuGUI::menuCallback_Machine_TapeRecord(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.vmThread.tapeRecord();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
    return;
  }
  gui_.tapeButtonState = 2;
}

void Ep128EmuGUI::menuCallback_Machine_TapeRewind(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.vmThread.tapeSeek(0.0);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_TapePrvCP(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.vmThread.tapeSeekToCuePoint(false, 30.0);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_TapeBwd10s(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.oldTapePosition >= 0L)
      gui_.vmThread.tapeSeek(double(gui_.oldTapePosition) / 10.0 - 10.0);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_TapeBwd60s(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.oldTapePosition >= 0L)
      gui_.vmThread.tapeSeek(double(gui_.oldTapePosition) / 10.0 - 60.0);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_TapeNxtCP(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.oldTapePosition >= 0L)
    gui_.vmThread.tapeSeekToCuePoint(true, 30.0);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_TapeFwd10s(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.oldTapePosition >= 0L)
      gui_.vmThread.tapeSeek(double(gui_.oldTapePosition) / 10.0 + 10.0);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_TapeFwd60s(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.oldTapePosition >= 0L)
      gui_.vmThread.tapeSeek(double(gui_.oldTapePosition) / 10.0 + 60.0);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_AddCP(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.lockVMThread()) {
      try {
        gui_.vm.tapeAddCuePoint();
      }
      catch (...) {
        gui_.unlockVMThread();
        throw;
      }
      gui_.unlockVMThread();
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_DeleteCP(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.lockVMThread()) {
      try {
        gui_.vm.tapeDeleteNearestCuePoint();
      }
      catch (...) {
        gui_.unlockVMThread();
        throw;
      }
      gui_.unlockVMThread();
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_DeleteCPs(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.lockVMThread()) {
      try {
        gui_.vm.tapeDeleteAllCuePoints();
      }
      catch (...) {
        gui_.unlockVMThread();
        throw;
      }
      gui_.unlockVMThread();
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_TapeClose(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.config["tape.imageFile"] = std::string("");
    gui_.applyEmulatorConfiguration();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_NMI(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& g = *(reinterpret_cast<Ep128EmuGUI *>(v));
  if (typeid(g.vm) != typeid(ZX128::ZX128VM))
    return;
  try {
    if (g.betaDOSInputStep >= 0 || g.archiveAutoRunPhase >= 0)
      throw std::runtime_error("NMI: another automated keyboard sequence is running");
    if (!g.lockVMThread())
      return;
    bool accepted = false;
    try {
      accepted = static_cast<ZX128::ZX128VM&>(g.vm).requestNMI();
      if (accepted)
        g.vmThread.clearRewindHistoryLocked();
    }
    catch (...) { g.unlockVMThread(); throw; }
    g.unlockVMThread();
    if (!accepted)
      g.errorMessage("NMI: demo active or NMI already pending");
  }
  catch (std::exception& e) { g.errorMessage(e.what()); }
}

void Ep128EmuGUI::menuCallback_Machine_DiskMagic(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& g = *(reinterpret_cast<Ep128EmuGUI *>(v));
  if (typeid(g.vm) != typeid(ZX128::ZX128VM))
    return;
  try {
    if (g.betaDOSInputStep >= 0 || g.archiveAutoRunPhase >= 0)
      throw std::runtime_error("Magic: another automated keyboard sequence is running");
    if (!g.lockVMThread())
      return;
    bool accepted = false;
    try {
      accepted = static_cast<ZX128::ZX128VM&>(g.vm).requestDiskMagic();
      if (accepted)
        g.vmThread.clearRewindHistoryLocked();
    }
    catch (...) { g.unlockVMThread(); throw; }
    g.unlockVMThread();
    if (!accepted)
      g.errorMessage("Magic: disk interface disabled, demo active or NMI already pending");
  }
  catch (std::exception& e) { g.errorMessage(e.what()); }
}

void Ep128EmuGUI::menuCallback_Machine_Reset(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.vmThread.reset(false);
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
    gui_.armBetaDOSAutoEnterIfReady();
#endif
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_ColdReset(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.vmThread.reset(true);
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
    gui_.armBetaDOSAutoEnterIfReady();
#endif
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_ResetFreqs(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.config.vmConfigurationChanged = true;
    gui_.applyEmulatorConfiguration();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_ResetAll(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
    gui_.cancelBetaDOSAutoEnter();
#endif
    gui_.finishArchiveFileIOOverride(false, false);
    bool resetCompleted = false;
    if (gui_.lockVMThread()) {
      try {
        // Shift+F11 bypasses the ordinary queued Reset message. Invalidate
        // BOTH past and recorded future while the VM is still stopped.
        gui_.vmThread.clearRewindHistoryLocked();
        // Shift+F11 is a synchronous configuration authority transition.
        // Obsolete Archive Drag & Run FILE: messages must not replay after it.
        gui_.vmThread.invalidateQueuedFileIOStateLocked();
        gui_.vm.stopDemo();
        gui_.config.vmConfigurationChanged = true;
        gui_.config.memoryConfigurationChanged = true;
        gui_.config.applySettings();
        gui_.vm.reset(true);
        resetCompleted = true;
      }
      catch (...) {
        gui_.unlockVMThread();
        throw;
      }
      gui_.unlockVMThread();
    }
    // GUI window refresh must happen after the VM lock is released.
    if (resetCompleted)
      gui_.setSnapshotRuntimeMemoryActive(false);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_QuickCfgL1(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    const char  *fName = "tvvmcfg1.cfg";
    if (typeid(gui_.vm) == typeid(Ep128::Ep128VM))
      fName = "epvmcfg1.cfg";
    else if (typeid(gui_.vm) == typeid(ZX128::ZX128VM))
      fName = "zxvmcfg1.cfg";
    else if (typeid(gui_.vm) == typeid(CPC464::CPC464VM))
      fName = "cpvmcfg1.cfg";
    int fileMachineType =
        Ep128Emu::ConfigurationDB::getMachineTypeMetadata(fName, true);
    std::string restartFileName = ep128emuHomeFilePath(fName);
    if (!gui_.prepareMachineTypedLoad(
            fileMachineType, restartFileName, 2, false))
      return;
    gui_.config.loadQuickTimingProfile(fName, true);
    // Keep snapshot RAM/ROMs and the current FILE: runtime authority.
    gui_.applyEmulatorConfiguration(true, false, true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_QuickCfgL2(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    const char  *fName = "tvvmcfg2.cfg";
    if (typeid(gui_.vm) == typeid(Ep128::Ep128VM))
      fName = "epvmcfg2.cfg";
    else if (typeid(gui_.vm) == typeid(ZX128::ZX128VM))
      fName = "zxvmcfg2.cfg";
    else if (typeid(gui_.vm) == typeid(CPC464::CPC464VM))
      fName = "cpvmcfg2.cfg";
    int fileMachineType =
        Ep128Emu::ConfigurationDB::getMachineTypeMetadata(fName, true);
    std::string restartFileName = ep128emuHomeFilePath(fName);
    if (!gui_.prepareMachineTypedLoad(
            fileMachineType, restartFileName, 2, false))
      return;
    gui_.config.loadQuickTimingProfile(fName, true);
    // Keep snapshot RAM/ROMs and the current FILE: runtime authority.
    gui_.applyEmulatorConfiguration(true, false, true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Machine_QuickCfgS1(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.saveQuickConfig(1);
}

void Ep128EmuGUI::menuCallback_Machine_QuickCfgS2(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.saveQuickConfig(2);
}

void Ep128EmuGUI::menuCallback_Machine_Configure(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.machineConfigWindow->show();
}

void Ep128EmuGUI::menuCallback_Options_DpySize1(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  if (gui_.pixelPerfectEnabled) {
    gui_.pixelPerfectEnabled = false;
    gui_.applyPixelPerfectDisplayState();
  }
  gui_.resizeWindow(384, 288);
}

void Ep128EmuGUI::menuCallback_Options_DpySize2(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  if (gui_.pixelPerfectEnabled) {
    gui_.pixelPerfectEnabled = false;
    gui_.applyPixelPerfectDisplayState();
  }
  gui_.resizeWindow(768, 576);
}

void Ep128EmuGUI::menuCallback_Options_DpySize3(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  if (gui_.pixelPerfectEnabled) {
    gui_.pixelPerfectEnabled = false;
    gui_.applyPixelPerfectDisplayState();
  }
  gui_.resizeWindow(1152, 864);
}

void Ep128EmuGUI::menuCallback_Options_DpyMode(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  switch (gui_.displayMode) {
  case 0:
    gui_.displayMode = 2;
    break;
  case 2:
    gui_.displayMode = 3;
    break;
  case 3:
    gui_.displayMode = 1;
    break;
  default:
    gui_.displayMode = 0;
    break;
  }
}

void Ep128EmuGUI::menuCallback_Options_DpyPixelPerfect(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.pixelPerfectEnabled = true;
  gui_.applyPixelPerfectDisplayState();
}

void Ep128EmuGUI::menuCallback_Options_MenuSizeStandard(
    Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.largeMenuEnabled = false;
  gui_.applyMenuSize();
}

void Ep128EmuGUI::menuCallback_Options_MenuSizeLarge(
    Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.largeMenuEnabled = true;
  gui_.applyMenuSize();
}

void Ep128EmuGUI::menuCallback_Options_DpyConfig(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.displaySettingsWindow->show();
}

void Ep128EmuGUI::menuCallback_Options_TapeREMDisplay(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  const Fl_Menu_Item *m = gui_.mainMenuBar->find_item(
      "Options/Display/Tape REM indicators");
  if (m) gui_.tapeREMDisplayEnabled = (m->value() != 0);
  gui_.applyTapeREMDisplay();
  gui_.mainWindow->redraw();
}

void Ep128EmuGUI::menuCallback_Options_RuntimeHUD(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  const Fl_Menu_Item *m =
      gui_.mainMenuBar->find_item("Options/Display/Runtime status display");
  gui_.runtimeHUDEnabled = (m && m->value() != 0);
  Ep128Emu::VMThread::VMThreadStatus status(gui_.vmThread);
  gui_.updateRuntimeStatusDisplay(status);
  gui_.updateRecordingStatusDisplay();
  gui_.updateDisplay_windowTitle();
  gui_.mainWindow->redraw();
}

#ifdef ENABLE_A02_2DFX
void Ep128EmuGUI::menuCallback_Machine_TwoDFXDebug(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *reinterpret_cast<Ep128EmuGUI *>(v);
  if (typeid(gui_.vm) != typeid(Ep128::Ep128VM) &&
      typeid(gui_.vm) != typeid(TVC64::TVC64VM))
    return;
  if (!gui_.a02DebugWindow) {
    // Standalone window: do not attach it to the emulator's status group.
    Fl_Group *previousGroup = Fl_Group::current();
    Fl_Group::current((Fl_Group *) 0);
    Fl_Double_Window *panel =
        new Fl_Double_Window(414, 296, "2DFX - Status LEDs");
    gui_.a02DebugWindow = panel;
    panel->color(fl_rgb_color(48, 48, 48));
    panel->begin();
    gui_.a02DebugStatusText = new Fl_Box(16, 10, 380, 26);
    gui_.a02DebugStatusText->labelsize(14);
    gui_.a02DebugStatusText->labelcolor(FL_WHITE);
    gui_.a02DebugStatusText->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
    static const char *const names[8] = {
      "B7  COLLISION_DETECTED",
      "B6  2DFX_PRESENT",
      "B5  RENDER_OVERRUN (timing not modeled)",
      "B4  RASTER_INT4",
      "B3  RASTER_INT3",
      "B2  RASTER_INT2",
      "B1  RASTER_INT1",
      "B0  RENDER_TIME (timing not modeled)"
    };
    for (int i = 0; i < 8; i++) {
      const int y = 48 + i * 25;
      Fl_Box *led = new Fl_Box(19, y + 3, 14, 14);
      led->box(FL_OVAL_BOX);
      led->color(fl_rgb_color(88, 90, 92));
      gui_.a02DebugLEDs[i] = led;
      Fl_Box *name = new Fl_Box(45, y, 355, 21, names[i]);
      name->labelsize(12);
      name->labelcolor(FL_WHITE);
      name->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
    }
    Fl_Box *note = new Fl_Box(16, 253, 382, 32,
        "0 = active (green). B5/B0 are not timed in the portable core.");
    note->labelsize(11);
    note->labelcolor(FL_WHITE);
    note->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_WRAP);
    panel->end();
    Fl_Group::current(previousGroup);
  }
  gui_.a02DebugLastStatus = -1;
  gui_.positionAuxiliaryWindow(gui_.a02DebugWindow);
  gui_.a02DebugWindow->show();
  gui_.updateA02DebugPanel();
}

void Ep128EmuGUI::toggleA02Layer(unsigned layer, bool& show)
{
  if (!a02Enabled || !lockVMThread()) { updateMenu(); return; }
  if (typeid(vm) == typeid(Ep128::Ep128VM))
    static_cast<Ep128::Ep128VM&>(vm).setA02ShowLayer(layer, !show);
  else if (typeid(vm) == typeid(TVC64::TVC64VM))
    static_cast<TVC64::TVC64VM&>(vm).setA02ShowLayer(layer, !show);
  else { unlockVMThread(); updateMenu(); return; }
  show = !show;
  unlockVMThread();
  updateMenu();
  emulatorWindow->redraw();
}

void Ep128EmuGUI::menuCallback_Machine_TwoDFXNative(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*reinterpret_cast<Ep128EmuGUI *>(v);
  g.toggleA02Layer(Ep128Emu::A02TwoDFX::ShowNativeLayer, g.a02ShowNative);
}

void Ep128EmuGUI::menuCallback_Machine_TwoDFXBack(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*reinterpret_cast<Ep128EmuGUI *>(v);
  g.toggleA02Layer(TWODFX_DISPLAY_BACK, g.a02ShowBack);
}

void Ep128EmuGUI::menuCallback_Machine_TwoDFXFront(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*reinterpret_cast<Ep128EmuGUI *>(v);
  g.toggleA02Layer(TWODFX_DISPLAY_FRONT, g.a02ShowFront);
}

void Ep128EmuGUI::menuCallback_Machine_TwoDFXSprites(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& g = *reinterpret_cast<Ep128EmuGUI *>(v);
  const Fl_Menu_Item *m = g.mainMenuBar->find_item("Debug/2DFX/Show Sprites");
  if (!m || !g.a02Enabled || !g.lockVMThread()) { g.updateMenu(); return; }
  const bool show = !g.a02ShowSprites;
  if (typeid(g.vm) == typeid(Ep128::Ep128VM))
    static_cast<Ep128::Ep128VM&>(g.vm).setA02ShowSprites(show);
  else if (typeid(g.vm) == typeid(TVC64::TVC64VM))
    static_cast<TVC64::TVC64VM&>(g.vm).setA02ShowSprites(show);
  else { g.unlockVMThread(); g.updateMenu(); return; }
  g.a02ShowSprites = show;
  g.unlockVMThread();
  g.updateMenu();
  // The next real scanout uses the selected view. Never run the paused VM
  // just to repaint a previously flattened host frame.
  g.emulatorWindow->redraw();
}

void Ep128EmuGUI::selectA02Model(bool newer)
{
  if (newer == a02Model122) { updateMenu(); return; }
  if (!lockVMThread()) { updateMenu(); return; }
  try {
    if (typeid(vm) == typeid(Ep128::Ep128VM))
      static_cast<Ep128::Ep128VM&>(vm).setA02Model122(newer);
    else if (typeid(vm) == typeid(TVC64::TVC64VM))
      static_cast<TVC64::TVC64VM&>(vm).setA02Model122(newer);
    else throw std::runtime_error("2DFX is supported on Enterprise and TVC only");
  } catch (const std::exception& e) {
    unlockVMThread(); updateMenu(); errorMessage(e.what()); return;
  }
  unlockVMThread();
  a02Model122 = a02Profile122 = newer;
  a02EngineActive = false;
  a02DebugLastStatus = -1;
  updateA02DebugPanel(); updateMenu(); mainWindow->redraw();
}
void Ep128EmuGUI::menuCallback_A02Model114(Fl_Widget *, void *v)
{
  static_cast<Ep128EmuGUI *>(v)->selectA02Model(false);
}
void Ep128EmuGUI::menuCallback_A02Model122(Fl_Widget *, void *v)
{
  static_cast<Ep128EmuGUI *>(v)->selectA02Model(true);
}

void Ep128EmuGUI::menuCallback_Machine_TwoDFX(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *reinterpret_cast<Ep128EmuGUI *>(v);
  const Fl_Menu_Item *m = gui_.mainMenuBar->find_item("Machine/2DFX/Enabled");
  const bool requested = (m && m->value() != 0);
  if (requested == gui_.a02Enabled)
    return;
  if (!gui_.lockVMThread()) {
    gui_.updateMenu();  // revert the check mark if VM cannot be locked
    return;
  }
  try {
    if (typeid(gui_.vm) == typeid(Ep128::Ep128VM))
      static_cast<Ep128::Ep128VM&>(gui_.vm).setA02Enabled(requested);
    else if (typeid(gui_.vm) == typeid(TVC64::TVC64VM))
      static_cast<TVC64::TVC64VM&>(gui_.vm).setA02Enabled(requested);
    else
      throw std::runtime_error("2DFX is supported on Enterprise and TVC only");
  }
  catch (const std::exception& e) {
    gui_.unlockVMThread();
    gui_.updateMenu();
    gui_.errorMessage(e.what());
    return;
  }
  gui_.unlockVMThread();
  gui_.a02Enabled = requested;
  gui_.a02ProfileEnabled = requested;
  gui_.a02StartupDemoOverride = false;
  gui_.a02EngineActive = false;  // physical green LED starts dark
  gui_.a02DebugLastStatus = -1;
  gui_.updateA02DebugPanel();
  gui_.updateMenu();
  // Port switch changes status group width and its top-row threshold.
  gui_.oldWindowWidth = -1;
  gui_.updateDisplay_windowSize();
  gui_.mainWindow->redraw();
}
#endif

// Quick load is an explicit user action at an empty BASIC command line.
void Ep128EmuGUI::menuCallback_CbmMftQuickLoad(Fl_Widget *, void *v)
{
  Ep128EmuGUI& g = *static_cast<Ep128EmuGUI *>(v);
  try {
    if (typeid(g.vm) != typeid(Ep128::Ep128VM) || !g.cbmMftEnabled)
      throw std::runtime_error("Enable Enterprise CBM-MFT first");
    if (g.cbmQuickLoadPending || g.archiveAutoRunPhase >= 0 ||
        g.guestFileIOPickerActive.load(std::memory_order_acquire))
      throw std::runtime_error("Another guest load is in progress");
    if (Ep128Emu::VMThread::VMThreadStatus(g.vmThread).isPaused)
      throw std::runtime_error("Resume the emulator at an empty BASIC prompt first");
    const std::string path = Ep128EmuCbmBundle::bundledDriverPath();
    // Explicit menu/button action at an empty BASIC prompt.
    if (!g.lockVMThread()) throw std::runtime_error("CBM-MFT: VM is busy");
    try {
      Ep128::Ep128VM& ep = static_cast<Ep128::Ep128VM&>(g.vm);
      g.cbmQuickLoadPending = ep.startCbmMFTQuickLoad(path.c_str());
      g.vmThread.resetKeyboardLocked();
      g.vmThread.clearRewindHistoryLocked();
    }
    catch (...) { g.unlockVMThread(); throw; }
    g.unlockVMThread();
    g.updateMenu();
  }
  catch (const std::exception& e) { g.errorMessage(e.what()); }
}

// Only the VM owns IEC hardware. Commit GUI preferences only after
// successful VM operations. No disk or ROM is opened writable.
static std::vector<uint8_t> readCbmMftROM(const std::string& path)
{
  const std::string resolved = Ep128EmuCbmBundle::resolveDriveROMPath(path);
  std::FILE *f = Ep128Emu::fileOpen(resolved.c_str(), "rb");
  if (!f) throw std::runtime_error(path.empty()
      ? "Bundled 1541-II DOS ROM missing; select a valid 16 KiB DOS ROM"
      : "Selected 1541 or 1541-II DOS ROM could not be opened");
  uint8_t bytes[16385];
  size_t n = std::fread(bytes, 1, sizeof(bytes), f);
  bool valid = n == 16384 && !std::ferror(f);
  std::fclose(f);
  if (!valid) throw std::runtime_error("1541 or 1541-II DOS ROM must be exactly 16 KiB");
  return std::vector<uint8_t>(bytes, bytes + n);
}

void Ep128EmuGUI::syncCbmMftColdReset(uint32_t publishedEpoch)
{
  if (publishedEpoch == cbmColdResetEpochSeen ||
      typeid(vm) != typeid(Ep128::Ep128VM))
    return;
  // A queued snapshot may predate a subsequent enable. Reconcile only
  // on the rare epoch change, using the actual VM under its owner lock.
  if (!lockVMThread()) return;
  Ep128::Ep128VM& ep = static_cast<Ep128::Ep128VM&>(vm);
  cbmColdResetEpochSeen = ep.getCbmMFTColdResetEpoch();
  const bool enabled = ep.getCbmMFTEnabled();
  unlockVMThread();
  if (cbmMftEnabled != enabled) {
    cbmMftEnabled = cbmMftProfileEnabled = enabled;
    if (!enabled) cbmQuickLoadPending = 0U;
    if (machineConfigWindow && machineConfigWindow->shown()) machineConfigWindow->updateCbmMftControls();
    if (diskConfigWindow && diskConfigWindow->shown()) diskConfigWindow->updateCbmMftControls();
    updateMenu();
  }
}

bool& Ep128EmuGUI::cbmDriveEnabled(unsigned unit) {
  return unit==8 ? cbmMftDrive8Enabled : cbmMftExtraEnabled[unit-9];
}
bool& Ep128EmuGUI::cbmDriveProtect(unsigned unit) {
  return unit==8 ? cbmMftDiskProtect : cbmMftExtraProtect[unit-9];
}
std::string& Ep128EmuGUI::cbmDriveROM(unsigned unit) {
  return unit==8 ? cbmMftROMPath : cbmMftExtraROM[unit-9];
}
std::string& Ep128EmuGUI::cbmDriveDisk(unsigned unit) {
  return unit==8 ? cbmMftDiskPath : cbmMftExtraDisk[unit-9];
}

void Ep128EmuGUI::toggleCbmMftDrive(unsigned unit)
{
  try {
    if (typeid(vm)!=typeid(Ep128::Ep128VM) || unit<8 || unit>11) return;
    bool requested=!cbmDriveEnabled(unit);
    if (cbmMftEnabled) {
      std::vector<uint8_t> rom;
      if (requested) rom=readCbmMftROM(cbmDriveROM(unit));
      if (!lockVMThread()) throw std::runtime_error("CBM-MFT: VM is busy");
      try {
        Ep128::Ep128VM& ep=static_cast<Ep128::Ep128VM&>(vm);
        if (requested) ep.enableCbmMFTDrive(unit,rom.data(),rom.size(),cbmDriveDisk(unit).c_str(),cbmDriveProtect(unit));
        else ep.disableCbmMFTDrive(unit);
        vmThread.clearRewindHistoryLocked();
      } catch (...) { unlockVMThread(); throw; }
      unlockVMThread();
    }
    cbmDriveEnabled(unit)=requested;
  } catch (const std::exception& e) { errorMessage(e.what()); }
  if (diskConfigWindow && diskConfigWindow->shown()) diskConfigWindow->updateCbmMftControls();
  updateMenu();
}

void Ep128EmuGUI::toggleCbmMftPrinter()
{
  try {
    if (typeid(vm)!=typeid(Ep128::Ep128VM)) return;
    const bool requested=!cbmMftPrinterEnabled;
    if (cbmMftEnabled) {
      if (!lockVMThread()) throw std::runtime_error("CBM-MFT: VM is busy");
      try {
        static_cast<Ep128::Ep128VM&>(vm).setCbmMFTPrinterEnabled(requested);
        vmThread.clearRewindHistoryLocked();
      } catch (...) { unlockVMThread(); throw; }
      unlockVMThread();
    }
    cbmMftPrinterEnabled=requested;
  } catch (const std::exception& e) { errorMessage(e.what()); }
}

bool Ep128EmuGUI::drainCbmMftPrinter()
{
  if (exitFlag || nativePickerGate.busy() ||
      guestFileIOPickerActive.load(std::memory_order_acquire) ||
      typeid(vm)!=typeid(Ep128::Ep128VM)) return false;
  cbmPrinterSpool.drain(static_cast<Ep128::Ep128VM&>(vm));
  return true;
}

void Ep128EmuGUI::refreshCbmMftPrinterPreview()
{
  if (cbmPrinterPreview && cbmPrinterPreview->shown()) cbmPrinterPreview->refresh();
}

void Ep128EmuGUI::pollCbmMftPrinter()
{
  if (typeid(vm)!=typeid(Ep128::Ep128VM) ||
      (!cbmPrinterSpool.hasStaging() && !static_cast<Ep128::Ep128VM&>(vm).hasCbmMFTPrinterPending()) ||
      cbmPrinterPollTimer.getRealTime()<0.05) return;
  cbmPrinterPollTimer.reset();
  try { if (drainCbmMftPrinter()) refreshCbmMftPrinterPreview(); }
  catch (...) { /* queued bytes are retained; retry outside the VM callback */ }
}

// FLTK menus run their own Fl::wait() loop. Keep the sole printer service
// owner in that event loop too, without re-entering updateDisplay or invoking
// any modal chooser. ESC/P takes only its existing bounded 10 ms VM lock.
void Ep128EmuGUI::cbmPrinterServiceTimeout(void* userData)
{
  Ep128EmuGUI& g=*static_cast<Ep128EmuGUI*>(userData);
  if(g.exitFlag || typeid(g.vm)!=typeid(Ep128::Ep128VM)) return;
  const bool fenced=g.nativePickerGate.busy() ||
      g.guestFileIOPickerActive.load(std::memory_order_acquire);
  Ep128Emu::VMThread::VMThreadStatus vmThreadStatus(g.vmThread);
  if(vmThreadStatus.threadStatus!=0) { updateCbmPrinterAudio(false); return; }
  const CbmPrinterSound::PrinterSource source=CbmPrinterSound::selectSource(
      g.cbmPrinterSoundEnabled&&!fenced,g.cbmMftEnabled,g.cbmMftPrinterEnabled,
      g.printerCaptureEnabled,g.printerOutputFormat);
  const bool printerSoundAllowed=g.config.vm.speedPercentage==100U &&
      !vmThreadStatus.basicHostSpeedActive &&
      !g.archiveAutoRunSpeedOverrideActive &&
      !vmThreadStatus.isPaused && !vmThreadStatus.isPlayingDemo;
  try {
    if(!fenced && (g.cbmPrinterSoundEnabled || g.cbmPrinterSpool.hasStaging() ||
       static_cast<Ep128::Ep128VM&>(g.vm).hasCbmMFTPrinterPending()))
      g.pollCbmMftPrinter();
    // A native FLTK menu blocks updateDisplay; keep draining parallel
    // capture here even with sound disabled. Never invoke the text/RAW
    // file chooser from a timer. Explicit export/format transitions still
    // flush synchronously through their existing drainEscpPrinter boundary.
    if(!fenced && g.printerOutputFormat==2 &&
       (g.printerCaptureEnabled || !g.escpPrinterPending.empty() ||
        g.escpPrinterRejected!=g.escpPrinterLastCommitted))
      g.drainEscpPrinter();
    CbmPrinterSound::MotionBatch pacedMotion;
    using namespace std::chrono;
    const double now=duration<double>(steady_clock::now().time_since_epoch()).count();
    if(g.escpPrinterSpool.advanceParallel(now,!fenced,&pacedMotion)&&g.escpPrinterPreview&&g.escpPrinterPreview->shown())g.escpPrinterPreview->refresh();
    if(printerSoundRoute.tick(g.cbmPrinterSpool,g.escpPrinterSpool,source,
                              printerSoundAllowed,updateCbmPrinterAudio,g.escpPrinterSpool.parallelMechanical()?&pacedMotion:nullptr))
      g.refreshCbmMftPrinterPreview();
  } catch (...) { /* retain raw spool and retry; never enter a modal dialog */ }
  // Re-arm only after finishing, so nested waits cannot re-enter this owner.
  if(!g.exitFlag) Fl::add_timeout(0.025,&cbmPrinterServiceTimeout,userData);
}

void Ep128EmuGUI::showCbmMftPrinterPreview()
{
  try {
    if (typeid(vm)!=typeid(Ep128::Ep128VM)) return;
    if (!drainCbmMftPrinter()) throw std::runtime_error("CBM-MFT: VM is busy");
    if (!cbmPrinterPreview) {
      Fl_Group* previous=Fl_Group::current();
      Fl_Group::current(0);
      struct PrinterActions {
        static void raw(void* owner) { static_cast<Ep128EmuGUI*>(owner)->saveCbmMftPrinterOutput(); }
        static bool drain(void* owner) { return static_cast<Ep128EmuGUI*>(owner)->drainCbmMftPrinter(); }
        static void newPaper(void* owner) { static_cast<Ep128EmuGUI*>(owner)->newCbmMftPrinterPaper(); }
        static std::FILE* choose(void* owner) {
          Ep128EmuGUI& gui=*static_cast<Ep128EmuGUI*>(owner);
          std::string name="cbm-mft-printer.pdf";
          if (!gui.browseFile(name,gui.cbmMftPrinterDirectory,"PDF document\t*.pdf",Fl_Native_File_Chooser::BROWSE_SAVE_FILE,"Save printer preview PDF (new file)")) return 0;
          std::FILE* f=Ep128Emu::fileOpen(name.c_str(),"wbx");
          if(!f)throw std::runtime_error("Cannot create a new PDF file; choose a different name");
          return f;
        }
      };
      try { cbmPrinterPreview=new CbmPrinterPreviewWindow(cbmPrinterSpool,PrinterActions::choose,this,PrinterActions::raw,PrinterActions::newPaper,PrinterActions::drain); }
      catch (...) { Fl_Group::current(previous); throw; }
      Fl_Group::current(previous);
      positionAuxiliaryWindow(cbmPrinterPreview);
    }
    cbmPrinterPreview->refresh(); cbmPrinterPreview->show();
  } catch (const std::exception& e) { errorMessage(e.what()); }
}

void Ep128EmuGUI::closeCbmMftPrinterPreview()
{
  if (cbmPrinterPreview) { cbmPrinterPreview->hide(); delete cbmPrinterPreview; cbmPrinterPreview=0; }
}

void Ep128EmuGUI::saveCbmMftPrinterOutput()
{
  try {
    if (typeid(vm)!=typeid(Ep128::Ep128VM)) return;
    if (!drainCbmMftPrinter()) throw std::runtime_error("CBM-MFT: VM is busy");
    const std::string bytes=cbmPrinterSpool.bytes();
    if (bytes.empty()) { errorMessage("No buffered CBM-MFT printer output."); return; }
    std::string name="cbm-mft-printer.raw";
    if (!browseFile(name,cbmMftPrinterDirectory,"RAW printer bytes\t*.raw",Fl_Native_File_Chooser::BROWSE_SAVE_FILE,"Save CBM-MFT raw output (new file)")) return;
    std::FILE* f=Ep128Emu::fileOpen(name.c_str(),"wbx");
    if (!f) throw std::runtime_error("Cannot create a new output file; choose a different name. Buffered data retained.");
    const bool wrote=std::fwrite(bytes.data(),1,bytes.size(),f)==bytes.size();
    const bool closed=std::fclose(f)==0;
    if (!wrote || !closed) throw std::runtime_error("Printer export failed; partial file may remain. Buffered data retained.");
    // The exported snapshot is not a document boundary. Leave the live
    // spool and parser state untouched, including partially received ESCs.
    refreshCbmMftPrinterPreview();
    if (cbmPrinterSpool.overflow()) errorMessage("CBM-MFT printer transport previously overflowed. Some bytes were not acknowledged; inspect the guest job.");
  } catch (const std::exception& e) { errorMessage(e.what()); }
}

void Ep128EmuGUI::newCbmMftPrinterPaper()
{
  try {
    if (typeid(vm)!=typeid(Ep128::Ep128VM)) return;
    if (!drainCbmMftPrinter()) throw std::runtime_error("CBM-MFT: VM is busy");
    const size_t count=cbmPrinterSpool.records().size();
    const uint64_t revision=cbmPrinterSpool.revision(), rejected=cbmPrinterSpool.overflow();
    if (!count&&!rejected) return;
    if (fl_choice("Finish the guest print job and save any output you need first. Discard the current document and start new paper?", "Cancel", "New paper", 0)!=1) return;
    if (!drainCbmMftPrinter()) throw std::runtime_error("CBM-MFT: VM is busy; paper retained");
    if (cbmPrinterSpool.records().size()!=count || cbmPrinterSpool.revision()!=revision || cbmPrinterSpool.overflow()!=rejected) {
      refreshCbmMftPrinterPreview();
      throw std::runtime_error("Printer output changed during confirmation. Paper retained; finish printing before trying again");
    }
    cbmPrinterSpool.newPaper();
    updateCbmPrinterAudio(false);
    refreshCbmMftPrinterPreview();
  } catch (const std::exception& e) { errorMessage(e.what()); }
}

void Ep128EmuGUI::applyCbmMftEnabled(bool enabled)
{
  if (typeid(vm) != typeid(Ep128::Ep128VM))
    throw std::runtime_error("CBM-MFT requires Enterprise");
  std::vector<uint8_t> rom[4];
  Ep128::Ep128VM::CbmMFTDriveConfig drives[4] = {};
  if (enabled) {
    for (unsigned i=0;i<4;++i) if (cbmDriveEnabled(i+8)) {
      rom[i]=readCbmMftROM(cbmDriveROM(i+8));
      drives[i].rom=rom[i].data(); drives[i].size=rom[i].size();
      drives[i].disk=cbmDriveDisk(i+8).c_str(); drives[i].readOnly=cbmDriveProtect(i+8);
    }
  }
  if (!lockVMThread()) throw std::runtime_error("CBM-MFT: VM is busy");
  try {
    Ep128::Ep128VM& ep = static_cast<Ep128::Ep128VM&>(vm);
    if (enabled) ep.enableCbmMFTConfigured(drives,cbmMftEOI,cbmMftPrinterEnabled);
    else ep.disableCbmMFT();
    cbmColdResetEpochSeen = ep.getCbmMFTColdResetEpoch();
    vmThread.clearRewindHistoryLocked();
  } catch (...) { unlockVMThread(); throw; }
  unlockVMThread();
  cbmMftEnabled = cbmMftProfileEnabled = enabled;
}

void Ep128EmuGUI::menuCallback_CbmMftEnable(Fl_Widget *, void *v)
{
  Ep128EmuGUI& g = *static_cast<Ep128EmuGUI *>(v);
  try { g.applyCbmMftEnabled(!g.cbmMftEnabled); }
  catch (const std::exception& e) { g.errorMessage(e.what()); }
  if (g.diskConfigWindow && g.diskConfigWindow->shown()) g.diskConfigWindow->updateCbmMftControls();
  g.updateMenu();
}

void Ep128EmuGUI::syncCbmMftMedia()
{
  if (typeid(vm) != typeid(Ep128::Ep128VM) || !cbmMftEnabled) return;
  if (!lockVMThread()) throw std::runtime_error("CBM-MFT: VM is busy");
  try { static_cast<Ep128::Ep128VM&>(vm).syncCbmMFTDisk(); }
  catch (...) { unlockVMThread(); throw; }
  unlockVMThread();
}

void Ep128EmuGUI::menuCallback_CbmMftProtect(Fl_Widget *, void *v, unsigned unit)
{
  Ep128EmuGUI& g = *static_cast<Ep128EmuGUI *>(v);
  try {
    if (typeid(g.vm) != typeid(Ep128::Ep128VM) || (!g.cbmMftEnabled || !g.cbmDriveEnabled(unit)) ||
        g.cbmDriveDisk(unit).empty()) return;
    const bool requested = !g.cbmDriveProtect(unit);
    if (!requested &&
        fl_choice("Allow writes to this D64?\\nChanges are saved to the image file.",
                  "Cancel", "Allow writes", (const char *) 0) != 1) return;
    if (!g.lockVMThread()) throw std::runtime_error("CBM-MFT: VM is busy");
    try {
      Ep128::Ep128VM& ep = static_cast<Ep128::Ep128VM&>(g.vm);
      if (!ep.getCbmMFTHaveDisk(unit)) throw std::runtime_error("No D64 mounted");
      if (requested) ep.mountCbmMFTDisk(g.cbmDriveDisk(unit).c_str(),unit);
      else ep.mountCbmMFTDiskWritable(g.cbmDriveDisk(unit).c_str(),unit);
      g.cbmDriveProtect(unit) = ep.getCbmMFTDiskReadOnly(unit);
      g.vmThread.clearRewindHistoryLocked();
    } catch (...) {
      Ep128::Ep128VM& ep = static_cast<Ep128::Ep128VM&>(g.vm);
      if (!ep.getCbmMFTHaveDisk(unit)) g.cbmDriveDisk(unit).clear();
      g.cbmDriveProtect(unit) = ep.getCbmMFTDiskReadOnly(unit);
      g.unlockVMThread(); throw;
    }
    g.unlockVMThread();
  } catch (const std::exception& e) { g.errorMessage(e.what()); }
  g.updateMenu();
}

void Ep128EmuGUI::menuCallback_CbmMftROM(Fl_Widget *, void *v, unsigned unit)
{
  Ep128EmuGUI& g = *static_cast<Ep128EmuGUI *>(v);
  try {
    if (g.cbmMftEnabled && g.cbmDriveEnabled(unit)) throw std::runtime_error("Disable this CBM drive before changing ROM");
    std::string path;
    if (!g.browseFile(path, g.romImageDirectory, "1541 DOS ROM\t*.{rom,bin}",
                      Fl_Native_File_Chooser::BROWSE_FILE, "Select original 1541 or 1541-II DOS ROM (16 KiB)")) return;
    readCbmMftROM(path);
    g.cbmDriveROM(unit).swap(path);
  } catch (const std::exception& e) { g.errorMessage(e.what()); }
  g.updateMenu();
}

void Ep128EmuGUI::insertCbmMftDisk(std::string path, unsigned unit, bool readOnly)
{
  if (!lockVMThread()) throw std::runtime_error("CBM-MFT: VM is busy");
  try {
    Ep128::Ep128VM& ep = static_cast<Ep128::Ep128VM&>(vm);
    if (ep.getCbmMFTHaveDisk(unit) && path == cbmDriveDisk(unit)) {
      unlockVMThread(); return;
    }
    try {
      if (readOnly) ep.mountCbmMFTDisk(path.c_str(),unit);
      else ep.mountCbmMFTDiskWritable(path.c_str(),unit);
    }
    catch (...) {
      if (!ep.getCbmMFTHaveDisk(unit)) { cbmDriveDisk(unit).clear(); cbmDriveProtect(unit) = true; }
      throw;
    }
    readOnly = ep.getCbmMFTDiskReadOnly(unit);
    vmThread.clearRewindHistoryLocked();
  } catch (...) { unlockVMThread(); throw; }
  unlockVMThread();
  cbmDriveDisk(unit).swap(path);
  cbmDriveProtect(unit) = readOnly;
}

void Ep128EmuGUI::menuCallback_CbmMftDisk(Fl_Widget *, void *v, unsigned unit)
{
  Ep128EmuGUI& g = *static_cast<Ep128EmuGUI *>(v);
  try {
    if (typeid(g.vm) != typeid(Ep128::Ep128VM) || !g.cbmMftEnabled || !g.cbmDriveEnabled(unit)) return;
    std::string path;
    if (!g.browseFile(path, g.cbmMftDiskDirectory, "D64 images\t*.d64",
                      Fl_Native_File_Chooser::BROWSE_FILE, "Insert or change D64 (read-only)")) return;
    g.insertCbmMftDisk(path,unit);
  } catch (const std::exception& e) { g.errorMessage(e.what()); }
  g.updateMenu();
}

int Ep128EmuGUI::cbmMftActiveDrive()
{
  if(typeid(vm)!=typeid(Ep128::Ep128VM) || !cbmMftEnabled) return -1;
  // Passive GUI polling must not open modal errors or wait on a
  // guest-owned native picker. -2 means transiently unavailable.
  if(exitFlag || nativePickerGate.busy() ||
     guestFileIOPickerActive.load(std::memory_order_acquire) ||
     vmThread.lock(10)!=0) return -2;
  int unit=-1;
  try {
    Ep128::Ep128VM& ep=static_cast<Ep128::Ep128VM&>(vm);
    unit=ep.getCbmMFTDefaultDrive();
    if(ep.getCbmNativeSelectPending()) unit=-2;
    else if(unit<0 && ep.getCbmNativeSelectAvailable()) unit=-3;
  }
  catch (...) { unlockVMThread(); return -1; }
  unlockVMThread();
  return unit;
}

void Ep128EmuGUI::menuCallback_CbmMftActive(Fl_Widget *, void *v, unsigned unit)
{
  Ep128EmuGUI& g=*static_cast<Ep128EmuGUI *>(v);
  if(unit<8 || unit>11 || typeid(g.vm)!=typeid(Ep128::Ep128VM) ||
     !g.cbmMftEnabled || !g.cbmDriveEnabled(unit)) return;
  try {
    // The portable route delegates the operation to the native extension.
    // The deliberate Select click requires an empty command line; never infer one
    // from a kernel fingerprint or inject RST/PC/SP into a guest application.
    if(g.exitFlag || g.nativePickerGate.busy() ||
       g.guestFileIOPickerActive.load(std::memory_order_acquire)) return;
    if(g.vmThread.lock(100)!=0)
      throw Ep128Emu::Exception("CBM-MFT: VM is busy");
    bool native=false;
    try {
      native=static_cast<Ep128::Ep128VM&>(g.vm).getCbmNativeSelectAvailable();
    } catch (...) {g.unlockVMThread();throw;}
    g.unlockVMThread();
    if(native) {
      if(g.cbmQuickLoadPending || g.archiveAutoRunPhase>=0 ||
         Ep128Emu::VMThread::VMThreadStatus(g.vmThread).isPaused)
        throw Ep128Emu::Exception("Resume at an empty BASIC prompt first");
      if(g.exitFlag || g.nativePickerGate.busy() ||
         g.guestFileIOPickerActive.load(std::memory_order_acquire) ||
         g.cbmQuickLoadPending || g.archiveAutoRunPhase>=0 ||
         Ep128Emu::VMThread::VMThreadStatus(g.vmThread).isPaused)
        throw Ep128Emu::Exception("CBMKEEP: guest busy");
      if(!g.lockVMThread()) return;
      try {
        static_cast<Ep128::Ep128VM&>(g.vm).startCbmNativeSelect(unit);
      } catch (...) {g.unlockVMThread();throw;}
      g.unlockVMThread();
      return;
    }
    // Legacy selection without the exact CBMKEEP ROM, unchanged.
    // A single click tolerates a short editor/IRQ phase. Never advance the
    // guest artificially, pump nested GUI callbacks, or wait with VM locked.
    Ep128Emu::Timer deadline;
    unsigned lockMisses=0, guardMisses=0;
    std::string lastRefusal;
    do {
      if(g.exitFlag || g.nativePickerGate.busy() ||
         g.guestFileIOPickerActive.load(std::memory_order_acquire)) return;
      const int lockResult=g.vmThread.lock(10);
      if(lockResult<0) return;
      if(lockResult==0) {
        bool selected=false;
        try {
          Ep128::Ep128VM& ep=static_cast<Ep128::Ep128VM&>(g.vm);
          const uint64_t before=ep.getRewindHostIOEpoch();
          selected=ep.trySetCbmMFTDefaultDrive(unit,&lastRefusal);
          if(selected && ep.getRewindHostIOEpoch()!=before)
            g.vmThread.clearRewindHistoryLocked();
        }
        catch (...) { g.unlockVMThread(); throw; }
        g.unlockVMThread();
        if(selected) return;
        ++guardMisses;
      } else ++lockMisses;
      if(deadline.getRealTime()>=0.250) break;
      Ep128Emu::Timer::wait(0.003);
    } while(deadline.getRealTime()<0.250);
    char counts[96];
    std::snprintf(counts,sizeof(counts),"CBM-MFT: Select %u refused\nLock misses=%u, guard misses=%u\n",unit,lockMisses,guardMisses);
    std::string message=counts;
    message+=lastRefusal.empty() ? "VM_LOCK_TIMEOUT" : lastRefusal;
    g.errorMessage(message.c_str());
  }
  catch(const std::exception& e) { g.errorMessage(e.what()); }
}

void Ep128EmuGUI::menuCallback_CbmMftNew(Fl_Widget *, void *v, unsigned unit)
{
  Ep128EmuGUI& g = *static_cast<Ep128EmuGUI *>(v);
  try {
    if (typeid(g.vm) != typeid(Ep128::Ep128VM) || !g.cbmMftEnabled || !g.cbmDriveEnabled(unit)) return;
    std::string path;
    if (!g.browseFile(path, g.cbmMftDiskDirectory, "D64 images\t*.d64",
                      Fl_Native_File_Chooser::BROWSE_SAVE_FILE, "Create new empty D64 (never overwrites)")) return;
    Ep128Emu::addFileNameExtension(path, "d64");
    const size_t n=path.size();
    if (n<4 || path[n-4]!='.' || (path[n-3]!='d' && path[n-3]!='D') || path[n-2]!='6' || path[n-1]!='4')
      throw std::runtime_error("New image must have a .d64 extension");
    // Protected is the default button; writable requires an explicit choice.
    // Ask before creating a file so Cancel/Escape does not change anything.
    const int mode = fl_choice("Create and insert a new empty D64?\n"
                               "Writable allows formatting and saving to this file.",
                               "Cancel", "Protected", "Writable");
    if (mode != 1 && mode != 2) return;
    Ep128EmuCbmD64::createEmpty(path.c_str());
    try { g.insertCbmMftDisk(path,unit,mode == 1); }
    catch (const std::exception& e) {
      throw std::runtime_error(std::string("D64 created, but not inserted: ")+e.what());
    }
  } catch (const std::exception& e) { g.errorMessage(e.what()); }
  g.updateMenu();
}

void Ep128EmuGUI::menuCallback_CbmMftEject(Fl_Widget *, void *v, unsigned unit)
{
  Ep128EmuGUI& g = *static_cast<Ep128EmuGUI *>(v);
  try {
    if (typeid(g.vm) != typeid(Ep128::Ep128VM) || !g.cbmMftEnabled || !g.cbmDriveEnabled(unit)) return;
    if (g.cbmMftEnabled) {
      if (!g.lockVMThread()) throw std::runtime_error("CBM-MFT: VM is busy");
      try {
        static_cast<Ep128::Ep128VM&>(g.vm).ejectCbmMFTDisk(unit);
        g.vmThread.clearRewindHistoryLocked();
      } catch (...) { g.unlockVMThread(); throw; }
      g.unlockVMThread();
    }
    g.cbmDriveDisk(unit).clear();
    g.cbmDriveProtect(unit) = true;
  } catch (const std::exception& e) { g.errorMessage(e.what()); }
  g.updateMenu();
}

void Ep128EmuGUI::menuCallback_CbmMftEOI(Fl_Widget *, void *v)
{
  Ep128EmuGUI& g = *static_cast<Ep128EmuGUI *>(v);
  const bool requested = !g.cbmMftEOI;
  try {
    if (g.cbmMftEnabled) {
      if (!g.lockVMThread()) throw std::runtime_error("CBM-MFT: VM is busy");
      try {
        static_cast<Ep128::Ep128VM&>(g.vm).setCbmMFTEOICompatibility(requested);
        g.vmThread.clearRewindHistoryLocked();
      } catch (...) { g.unlockVMThread(); throw; }
      g.unlockVMThread();
    }
    g.cbmMftEOI = requested;
  } catch (const std::exception& e) { g.errorMessage(e.what()); }
  g.updateMenu();
}

void Ep128EmuGUI::menuCallback_Options_DiagToggle(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  const Fl_Menu_Item *item=gui_.mainMenuBar->find_item(
      "Options/Diagnostics/Enable diagnostic logging");
  const bool on=(item && item->value()!=0);
  if (!Ep128EmuDiagnostic::configure(on)) {
    gui_.diagnosticLoggingEnabled=false;
    gui_.updateMenu();
    fl_alert("Cannot write diagnostic log in user profile.");
    return;
  }
  gui_.diagnosticLoggingEnabled=on;
  if (on) {
    Ep128EmuDiagnostic::event("APP","ep128emu " EP128EMU_CUSTOM_VERSION);
    Ep128EmuDiagnostic::event("MACHINE",ep128emuMachineShortName(gui_.vm));
  }
  gui_.updateMenu();
}

void Ep128EmuGUI::menuCallback_Options_DiagPath(Fl_Widget *o, void *v)
{
  (void) o;(void) v;
  try {
    const std::string path=Ep128EmuDiagnostic::logPath();
    Fl::copy(path.c_str(),int(path.size()),1);
    fl_message("Diagnostic log path copied to clipboard:\n%s\n"
               "Enable logging, reproduce the problem, and share this file.",
               path.c_str());
  }
  catch (...) { fl_alert("Cannot determine diagnostic log location."); }
}

void Ep128EmuGUI::menuCallback_Options_InformationDialogs(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  const Fl_Menu_Item *item = gui_.mainMenuBar->find_item(
      "Options/Notifications/Show informational dialogs");
  gui_.showInformationalDialogs = (item && item->value() != 0);
  gui_.updateMenu();
}

void Ep128EmuGUI::applyFloppyStepSoundLocked()
{
  if(typeid(vm)==typeid(Ep128::Ep128VM))
    static_cast<Ep128::Ep128VM&>(vm).setFloppyStepSoundEnabled(
      floppyStepSoundEnabled&&config.vm.speedPercentage==100U&&
      !archiveAutoRunSpeedOverrideActive);
}

void Ep128EmuGUI::applyTapeRelaySoundLocked()
{
  if(typeid(vm)==typeid(Ep128::Ep128VM))
    static_cast<Ep128::Ep128VM&>(vm).setTapeQuietRelaySoundEnabled(
      tapeRelayClickEnabled && config.vm.speedPercentage==100U &&
      !archiveAutoRunSpeedOverrideActive);
}

void Ep128EmuGUI::setFloppyStepTimingModel(int mode)
{
  if(typeid(vm)!=typeid(Ep128::Ep128VM)||mode<0||mode>2||mode==floppyStepTimingModel)return;
  if(!lockVMThread()){updateMenu();return;}
  const bool ok=static_cast<Ep128::Ep128VM&>(vm).setFloppyStepTimingModel(unsigned(mode));
  if(ok){floppyStepTimingModel=mode;vmThread.clearRewindHistory();}
  unlockVMThread();updateMenu();
  if(!ok)errorMessage("Floppy drive is busy; timing unchanged.");
}

void Ep128EmuGUI::menuCallback_Options_FloppyTimingFast(Fl_Widget*,void* v)
{static_cast<Ep128EmuGUI*>(v)->setFloppyStepTimingModel(0);}
void Ep128EmuGUI::menuCallback_Options_FloppyTiming1770(Fl_Widget*,void* v)
{static_cast<Ep128EmuGUI*>(v)->setFloppyStepTimingModel(1);}
void Ep128EmuGUI::menuCallback_Options_FloppyTiming1772(Fl_Widget*,void* v)
{static_cast<Ep128EmuGUI*>(v)->setFloppyStepTimingModel(2);}
void Ep128EmuGUI::menuCallback_Options_FloppyStepSound(Fl_Widget*,void* v)
{
  Ep128EmuGUI& g=*static_cast<Ep128EmuGUI*>(v);
  const Fl_Menu_Item* item=g.mainMenuBar->find_item("Options/Sound/Floppy step click (timed mode)");
  if(!g.lockVMThread()){g.updateMenu();return;}
  g.floppyStepSoundEnabled=item&&item->value();
  g.applyFloppyStepSoundLocked();
  g.unlockVMThread();g.updateMenu();
}

void Ep128EmuGUI::menuCallback_Options_TapeRelayClick(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  const Fl_Menu_Item *m =
      gui_.mainMenuBar->find_item("Options/Sound/Tape remote relay click");
  if(!gui_.lockVMThread()){gui_.updateMenu();return;}
  gui_.tapeRelayClickEnabled = (m && m->value() != 0);
  gui_.applyTapeRelaySoundLocked();
  gui_.unlockVMThread();
  gui_.updateMenu();
}

void Ep128EmuGUI::menuCallback_Options_CbmPrinterSound(Fl_Widget *o, void *v)
{
  (void)o;
  Ep128EmuGUI& g=*static_cast<Ep128EmuGUI*>(v);
  const Fl_Menu_Item *m=g.mainMenuBar->find_item("Options/Sound/Printer sound (CBM-MFT and Epson)");
  g.cbmPrinterSoundEnabled=(m && m->value()!=0);
  if(g.cbmPrinterSoundEnabled && !prepareCbmPrinterAudio()){
    g.cbmPrinterSoundEnabled=false;
    g.updateMenu();
    g.errorMessage("Cannot open printer sound output device");
  }
  if(!g.cbmPrinterSoundEnabled){
    g.cbmPrinterSpool.soundActivity(false,false);
    g.escpPrinterSpool.soundActivity(false,false);
    printerSoundRoute=CbmPrinterSound::PrinterSoundRoute();
    cbmPrinterAudio.close();
    if(g.cbmPrinterSpool.setPreviewLimit(CbmPrinterSpool::unlimitedPreview()))g.refreshCbmMftPrinterPreview();
  }
}

void Ep128EmuGUI::menuCallback_Options_SndIncVol(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    Ep128Emu::ConfigurationDB::ConfigurationVariable& cv =
        gui_.config["sound.volume"];
    cv = double(cv) * 1.2589;
    gui_.applyEmulatorConfiguration(true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Options_SndDecVol(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    Ep128Emu::ConfigurationDB::ConfigurationVariable& cv =
        gui_.config["sound.volume"];
    cv = double(cv) * 0.7943;
    gui_.applyEmulatorConfiguration(true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Options_SndConfig(Fl_Widget *o, void *v)
{
#ifdef WIN32
  ep128emuWindowsGuiTrace("CALLBACK-ALT-U-SOUND", -1, 0, 0);
#endif
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.soundSettingsWindow->show();
}

void Ep128EmuGUI::menuCallback_Options_FloppyRmA(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.config["floppy.a.imageFile"] = "";
    gui_.applyEmulatorConfiguration(true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Options_FloppyRmB(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.config["floppy.b.imageFile"] = "";
    gui_.applyEmulatorConfiguration(true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Options_FloppyRmC(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.config["floppy.c.imageFile"] = "";
    gui_.applyEmulatorConfiguration(true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Options_FloppyRmD(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.config["floppy.d.imageFile"] = "";
    gui_.applyEmulatorConfiguration(true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Options_FloppyRmv(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    gui_.config["floppy.a.imageFile"] = "";
    gui_.config["floppy.b.imageFile"] = "";
    gui_.config["floppy.c.imageFile"] = "";
    gui_.config["floppy.d.imageFile"] = "";
    gui_.applyEmulatorConfiguration(true);
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Options_FloppyRpA(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.lockVMThread()) {
      try {
        Ep128Emu::ConfigurationDB::ConfigurationVariable& cv =
            gui_.config["floppy.a.imageFile"];
        std::string tmp = std::string(cv);
        cv = "";
        gui_.applyEmulatorConfiguration();
        cv = tmp;
        gui_.applyEmulatorConfiguration();
      }
      catch (...) {
        gui_.unlockVMThread();
        throw;
      }
      gui_.unlockVMThread();
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Options_FloppyRpB(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.lockVMThread()) {
      try {
        Ep128Emu::ConfigurationDB::ConfigurationVariable& cv =
            gui_.config["floppy.b.imageFile"];
        std::string tmp = std::string(cv);
        cv = "";
        gui_.applyEmulatorConfiguration();
        cv = tmp;
        gui_.applyEmulatorConfiguration();
      }
      catch (...) {
        gui_.unlockVMThread();
        throw;
      }
      gui_.unlockVMThread();
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Options_FloppyRpC(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.lockVMThread()) {
      try {
        Ep128Emu::ConfigurationDB::ConfigurationVariable& cv =
            gui_.config["floppy.c.imageFile"];
        std::string tmp = std::string(cv);
        cv = "";
        gui_.applyEmulatorConfiguration();
        cv = tmp;
        gui_.applyEmulatorConfiguration();
      }
      catch (...) {
        gui_.unlockVMThread();
        throw;
      }
      gui_.unlockVMThread();
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Options_FloppyRpD(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.lockVMThread()) {
      try {
        Ep128Emu::ConfigurationDB::ConfigurationVariable& cv =
            gui_.config["floppy.d.imageFile"];
        std::string tmp = std::string(cv);
        cv = "";
        gui_.applyEmulatorConfiguration();
        cv = tmp;
        gui_.applyEmulatorConfiguration();
      }
      catch (...) {
        gui_.unlockVMThread();
        throw;
      }
      gui_.unlockVMThread();
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Options_FloppyRpl(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    if (gui_.lockVMThread()) {
      try {
        Ep128Emu::ConfigurationDB::ConfigurationVariable& cvA =
            gui_.config["floppy.a.imageFile"];
        Ep128Emu::ConfigurationDB::ConfigurationVariable& cvB =
            gui_.config["floppy.b.imageFile"];
        Ep128Emu::ConfigurationDB::ConfigurationVariable& cvC =
            gui_.config["floppy.c.imageFile"];
        Ep128Emu::ConfigurationDB::ConfigurationVariable& cvD =
            gui_.config["floppy.d.imageFile"];
        std::string tmpA = std::string(cvA);
        std::string tmpB = std::string(cvB);
        std::string tmpC = std::string(cvC);
        std::string tmpD = std::string(cvD);
        cvA = "";
        cvB = "";
        cvC = "";
        cvD = "";
        gui_.applyEmulatorConfiguration();
        cvA = tmpA;
        cvB = tmpB;
        cvC = tmpC;
        cvD = tmpD;
        gui_.applyEmulatorConfiguration();
      }
      catch (...) {
        gui_.unlockVMThread();
        throw;
      }
      gui_.unlockVMThread();
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}




namespace {
  static void c09SharedWindowClose(Fl_Widget *w,void *) { w->hide(); }
  class C09SharedDiskWindow {
    struct WidgetState {
      Fl_Widget *w;
      Fl_Callback *callback;
      void *data;
      std::string label;
      bool visible,active,readOnly;
      Fl_Color cursorColor;
      int x,y,width,height;
    };
    Ep128EmuGUI_DiskConfigWindow& d;
    Fl_Window& w;
    int originalChildren;
    Fl_Callback *originalCallback;
    void *originalUserData;
    bool originalModal,originalNonModal;
    std::vector<WidgetState> saved;
  public:
    explicit C09SharedDiskWindow(Ep128EmuGUI_DiskConfigWindow& dialog)
      : d(dialog),w(*dialog.window),originalChildren(w.children()),
        originalCallback(w.callback()),originalUserData(w.user_data()),
        originalModal(w.modal()),originalNonModal(w.non_modal() && !w.modal()) {
      d.updateWindow(); // Snapshot genuine legacy fields before ZX presentation.
      w.callback(c09SharedWindowClose);





      w.clear_modal_states();
      w.begin(); // Only guest-selected and TR-DOS footer controls are added.
    }
    void remember(Fl_Widget *widget) {
      WidgetState state;
      state.w=widget;
      state.callback=widget->callback();
      state.data=widget->user_data();
      state.label=widget->label()?widget->label():"";
      state.visible=(widget->visible()!=0);
      state.active=(widget->active()!=0);
      Fl_Input *input=dynamic_cast<Fl_Input*>(widget);
      state.readOnly=(input ? input->readonly()!=0 : false);
      state.cursorColor=(input ? input->cursor_color() : FL_FOREGROUND_COLOR);
      state.x=widget->x();state.y=widget->y();
      state.width=widget->w();state.height=widget->h();
      saved.push_back(state);
    }
    ~C09SharedDiskWindow() {
      w.hide();
      while(w.children()>originalChildren) {
        Fl_Widget *child=w.child(w.children()-1);
        w.remove(child);
        delete child;
      }
      for(std::vector<WidgetState>::reverse_iterator i=saved.rbegin();
          i!=saved.rend();++i) {
        i->w->callback(i->callback,i->data);
        i->w->copy_label(i->label.c_str());
        i->w->resize(i->x,i->y,i->width,i->height);
        if(Fl_Input *input=dynamic_cast<Fl_Input*>(i->w)) {
          input->readonly(i->readOnly);
          input->cursor_color(i->cursorColor);
        }
        if(i->active)i->w->activate();else i->w->deactivate();
        if(i->visible)i->w->show();else i->w->hide();
      }
      w.callback(originalCallback,originalUserData);
      w.clear_modal_states();
      if(originalModal)w.set_modal();
      else if(originalNonModal)w.set_non_modal();
      w.end();
      d.updateWindow(); // Restore previous machine's legacy media paths.
    }
    C09SharedDiskWindow(const C09SharedDiskWindow&) = delete;
    C09SharedDiskWindow& operator=(const C09SharedDiskWindow&) = delete;
  };
}

#include "disk_file_identity.hpp"
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
namespace {
  enum C09ZXDiskAction { C09Close, C09Insert, C09Eject, C09Protect,
                         C09EnterDOS, C09AutoDOS, C09Refresh };
  struct C09ZXDiskSelection {
    int action,slot;
    Fl_Window *window;
    Ep128EmuGUI *gui;

    bool speccy;
    std::string insertPath;
  };
  struct C09ZXDiskButton {C09ZXDiskSelection *sel;int action,slot;};



  static uint64_t c09SessionSequence=0;
  struct C09ZXDiskSession {
    Ep128EmuGUI *gui;
    Ep128EmuGUI_DiskConfigWindow *dialog;
    Fl_Window *window;
    C09SharedDiskWindow *shell;
    C09ZXDiskSelection chosen;
    C09ZXDiskButton buttons[15];
    unsigned controllerGeneration, selectedDrive;
    bool speccy,beta,active,lastInputReady;
    uint64_t sessionToken;
    bool pending,actionBusy,refreshPending;
    Fl_Button *enterButton,*autoButton;
    bool mounted[4],canProtect[4];
    std::string paths[4];
    Fl_Button *inserts[4],*ejects[4],*protects[4];
    Fl_Box *guest;
    C09ZXDiskSession(Ep128EmuGUI& owner)
      :gui(&owner),dialog(0),window(0),shell(0),
       controllerGeneration(0),selectedDrive(0),
       speccy(false),beta(false),active(false),lastInputReady(false),
       sessionToken(++c09SessionSequence),pending(false),actionBusy(false),
       refreshPending(false),enterButton(0),autoButton(0),guest(0) {
      chosen.action=C09Close;
      chosen.slot=0;
      chosen.window=0;
      chosen.gui=&owner;
      chosen.speccy=false;
      for(unsigned n=0;n<4U;++n) {
        mounted[n]=false;canProtect[n]=false;
        inserts[n]=ejects[n]=protects[n]=0;
      }
    }
    ~C09ZXDiskSession() { delete shell; }
    C09ZXDiskSession(const C09ZXDiskSession&) = delete;
    C09ZXDiskSession& operator=(const C09ZXDiskSession&) = delete;
  };
  static C09ZXDiskSession *c09ZXDiskSession=0;

  static void c09ZXDiskButtonClick(Fl_Widget*,void *data) {
    C09ZXDiskSession *st=c09ZXDiskSession;
    if(!st || st->pending || st->actionBusy) return;
    C09ZXDiskButton *b=static_cast<C09ZXDiskButton*>(data);
    if(!b || b->sel!=&st->chosen) return;
    // Queue the action only. No native modal call may retain references
    // to callback data or temporary row widgets across nested events.
    st->chosen.action=b->action;
    st->chosen.slot=b->slot;
    st->chosen.insertPath.clear();
    if(b->action==C09Close) st->window->hide();
    else st->pending=true;
  }
}
#endif

#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
// The Spectrum controller uses the original FLTK disk dialog and owns only
// temporary widget state. Unlike the former nested callback, it is truly async.
# include "four_drive_dialog.inc"
#endif

void Ep128EmuGUI::menuCallback_Options_FloppyCfg(Fl_Widget *o,void *v)
{
  (void)o;
  Ep128EmuGUI& g=*(reinterpret_cast<Ep128EmuGUI*>(v));
  if(typeid(g.vm)!=typeid(ZX128::ZX128VM)) {
    g.diskConfigWindow->show(); // Original Enterprise / CPC / TVC path.
    return;
  }
#if defined(__APPLE__) || defined(WIN32) || defined(__linux__)
  if(c09ZXDiskSession) {
    if(c09ZXDiskSession->gui==&g && c09ZXDiskSession->window &&
       c09ZXDiskSession->window->shown())
      c09ZXDiskSession->window->show();
    return;
  }
  g.c09DiskPanelOpen_(false);
#else
  fl_message("Spectrum disk manager unavailable on this unsupported host platform");
#endif
}

void Ep128EmuGUI::menuCallback_Options_PPriority(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  int     n = -2;
  for (int i = 4; i <= 8; i++) {
    if (gui_.getMenuItem(i).value() != 0)
      n = i - 6;
  }
  try {
    gui_.config["vm.processPriority"] = n;
    gui_.applyEmulatorConfiguration();
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

void Ep128EmuGUI::menuCallback_Options_AppShortcuts(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI& gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.shortcutConfigWindow->show();
}

void Ep128EmuGUI::menuCallback_Options_KbdConfig(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.keyboardConfigWindow->show();
}

void Ep128EmuGUI::setDefaultFileIODevice(bool isFILE)
{
  if (typeid(vm) != typeid(Ep128::Ep128VM)) return;
  try {
    if (archiveAutoRunPhase >= 0 || cbmQuickLoadPending)
      throw std::runtime_error("Another automated load is running.");
    if (Ep128Emu::VMThread::VMThreadStatus(vmThread).isPaused)
      throw std::runtime_error("Resume at an empty BASIC prompt first.");
    if (!lockVMThread()) return;
    try {
      Ep128::Ep128VM& ep = static_cast<Ep128::Ep128VM&>(vm);
      if (!ep.getIsFileIOEnabled())
        throw std::runtime_error("Enable Enterprise FILE I/O first.");
      if (ep.getIsRecordingDemo() || ep.getIsDemoRecordingPending() ||
          ep.getIsPlayingDemo())
        throw std::runtime_error("Stop demo recording or playback before changing the default device.");
      if (ep.getDefaultDeviceCommandPending())
        throw std::runtime_error("A native default-device command is already pending.");
      // Queue after earlier keyboard events, including the menu's focus
      // reset and a shortcut's modifier press. The native EXOS command,
      // not the host flag, changes the live default device.
      vmThread.requestDefaultDeviceCommand(isFILE);
    }
    catch (...) { unlockVMThread(); throw; }
    unlockVMThread();
  }
  catch (const std::exception& e) { errorMessage(e.what()); }
}

void Ep128EmuGUI::menuCallback_Options_DefaultFILE(Fl_Widget *, void *v)
{
  static_cast<Ep128EmuGUI *>(v)->setDefaultFileIODevice(true);
}

void Ep128EmuGUI::menuCallback_Options_DefaultDISK(Fl_Widget *, void *v)
{
  static_cast<Ep128EmuGUI *>(v)->setDefaultFileIODevice(false);
}

void Ep128EmuGUI::menuCallback_Options_FileIODir(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  try {
    Ep128Emu::ConfigurationDB::ConfigurationVariable& cv =
        gui_.config["fileio.workingDirectory"];
    std::string tmp;
    std::string tmp2 = std::string(cv);
    if (gui_.browseFile(tmp, tmp2, "*",
                        Fl_Native_File_Chooser::BROWSE_DIRECTORY,
                        "Select working directory for the emulated machine")) {
      // An explicit FileIO directory selection ends an archive runtime
      // override.  If Standard 128K is active, first return to the user's
      // persistent machine configuration so this explicit user change is not
      // discarded by the session-only persistence guard on exit.
      if (gui_.archiveTemporaryConfigActive)
        gui_.rollbackArchiveTemporaryConfiguration();
      cv = tmp;
      gui_.config.fileioSettingsChanged = true;
      gui_.finishArchiveFileIOOverride(false, false);
    }
  }
  catch (std::exception& e) {
    gui_.errorMessage(e.what());
  }
}

namespace {
struct PokeDialogState {
  Fl_Window& window;
  Fl_Multiline_Input& input;
  Fl_Box& errorBox;
  std::vector<Ep128EmuPoke::Poke> entries;
  bool accepted;

  PokeDialogState(Fl_Window& w, Fl_Multiline_Input& i, Fl_Box& e)
    : window(w), input(i), errorBox(e), accepted(false)
  {
  }
  static void apply(Fl_Widget *, void *data)
  {
    PokeDialogState& d = *static_cast<PokeDialogState *>(data);
    std::string error;
    if (!Ep128EmuPoke::parse(d.input.value(), d.entries, error)) {
      d.errorBox.copy_label(error.c_str());
      d.input.take_focus();
      return;
    }
    d.accepted = true;
    d.window.hide();
  }
  static void cancel(Fl_Widget *, void *data)
  {
    static_cast<PokeDialogState *>(data)->window.hide();
  }
};

bool choosePokes(Fl_Window *parent, Ep128Emu::VMThread& worker,
                 std::vector<Ep128EmuPoke::Poke>& entries)
{
  Fl_Window dialog(565, 355, "Enter POKE");
  Fl_Box description(20, 12, 525, 66,
    "Enter address and value (decimal by default).\n"
    "One POKE per line, e.g. 32768, 0 or POKE 32768,0.\n"
    "Use ';' to separate entries or $ / 0x for hexadecimal.");
  description.align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT);
  Fl_Multiline_Input input(20, 82, 525, 155);
  input.textfont(FL_COURIER);
  input.maximum_size(16385);
  Fl_Box note(20, 241, 525, 40,
    "Uses currently mapped CPU RAM only; select the correct bank.\n"
    "Applying POKEs clears Frame Navigation history.");
  note.align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT);
  note.labelsize(12);
  Fl_Box errorBox(20, 283, 525, 26, "");
  errorBox.align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT | FL_ALIGN_WRAP);
  errorBox.labelsize(12);
  errorBox.labelcolor(FL_RED);
  Fl_Button cancel(355, 317, 90, 28, "Cancel");
  Fl_Button apply(455, 317, 90, 28, "Apply");
  PokeDialogState state(dialog, input, errorBox);
  apply.callback(&PokeDialogState::apply, &state);
  cancel.callback(&PokeDialogState::cancel, &state);
  dialog.callback(&PokeDialogState::cancel, &state);
  dialog.set_modal();
  dialog.end();
  if (parent) {
    dialog.position(parent->x() + ((parent->w() - dialog.w()) >> 1),
                    parent->y() + ((parent->h() - dialog.h()) >> 1));
  }
  dialog.show();
  input.take_focus();
  while (dialog.shown() && parent && parent->shown() &&
         !Ep128Emu::VMThread::VMThreadStatus(worker).threadStatus)
    Fl::wait(0.1);
  if (!state.accepted || !parent || !parent->shown() ||
      Ep128Emu::VMThread::VMThreadStatus(worker).threadStatus) {
    dialog.hide();
    return false;
  }
  entries.swap(state.entries);
  return true;
}
} // namespace

void Ep128EmuGUI::menuCallback_Debug_EnterPoke(Fl_Widget *, void *v)
{
  Ep128EmuGUI& g = *static_cast<Ep128EmuGUI *>(v);
  if (g.debugWindow->active() || g.debugWindowShowFlag ||
      (g.cbm1541Debugger && g.cbm1541Debugger->active())) {
    g.errorMessage("Close the debugger before entering POKEs.");
    return;
  }
  if (g.exitFlag || g.nativePickerGate.busy() ||
      g.guestFileIOPickerActive.load(std::memory_order_acquire))
    return;
  if (g.archiveAutoRunPhase >= 0 || g.betaDOSInputStep >= 0 ||
      g.cbmQuickLoadPending) {
    g.errorMessage("Wait for the automatic load to finish.");
    return;
  }
  static bool dialogActive = false;
  if (dialogActive)
    return;
  struct Guard {
    bool& active;
    Guard(bool& a) : active(a) { active = true; }
    ~Guard() { active = false; }
  } activeGuard(dialogActive);
  const Ep128Emu::VMThread::VMThreadStatus status(g.vmThread);
  if (status.threadStatus)
    return;
  if (status.isPlayingDemo || status.isRecordingDemo ||
      status.isDemoRecordingPending) {
    g.errorMessage("Stop demo recording or playback before entering POKEs.");
    return;
  }
  const bool wasPaused = status.isPaused;
  if (!wasPaused)
    g.vmThread.pause(true);
  std::string error;
  try {
    std::vector<Ep128EmuPoke::Poke> entries;
    if (choosePokes(g.mainWindow, g.vmThread, entries)) {
      if (g.lockVMThread()) {
        try {
          const Ep128Emu::VMThread::VMThreadStatus current(g.vmThread);
          if (current.isDemoRecordingPending)
            error = "Stop demo recording or playback before entering POKEs.";
          else
            (void) Ep128EmuPoke::applyLocked(
                g.vm, entries,
                [&g]() { g.vmThread.clearRewindHistoryLocked(); }, error);
        }
        catch (...) {
          g.unlockVMThread();
          throw;
        }
        g.unlockVMThread();
      }
      else
        error = "Virtual machine is busy. No POKEs applied.";
    }
  }
  catch (const std::exception& e) {
    error = e.what();
  }
  catch (...) {
    error = "Unable to apply POKEs.";
  }
  if (!g.exitFlag && g.mainWindow->shown() &&
      !Ep128Emu::VMThread::VMThreadStatus(g.vmThread).threadStatus) {
    if (!wasPaused)
      g.vmThread.pause(false);
    if (!error.empty())
      g.errorMessage(error.c_str());
  }
}

void Ep128EmuGUI::menuCallback_Debug_OpenDebugger(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  if(gui_.cbm1541Debugger && gui_.cbm1541Debugger->active()){
    gui_.errorMessage("Close the 1541 debugger before opening the main debugger");
    return;
  }
  if (!gui_.debugWindow->active()) {
    if (gui_.debugWindowShowFlag)
      return;
    if (!gui_.lockVMThread())
      return;
    gui_.debugWindowOpenFlag = true;
  }
  gui_.debugWindow->show();
}

void Ep128EmuGUI::menuCallback_Debug_Cbm1541(Fl_Widget*,void* v)
{
  auto& g=*static_cast<Ep128EmuGUI*>(v);
  if(g.debugWindow->active()||g.debugWindowShowFlag){
    g.errorMessage("Close the main debugger before opening the 1541 debugger");return;
  }
  if(!g.cbmMftEnabled){g.errorMessage("Enable Enterprise CBM-MFT first");return;}
  if(!g.cbm1541Debugger)g.cbm1541Debugger=new Cbm1541DebuggerWindow(g);
  g.cbm1541Debugger->open();
}
void Ep128EmuGUI::shutdownCbm1541Debugger()
{
  if(cbm1541Debugger)cbm1541Debugger->shutdown();
}
void Ep128EmuGUI::destroyCbm1541Debugger()
{
  delete cbm1541Debugger;cbm1541Debugger=nullptr;
}

void Ep128EmuGUI::menuCallback_Help_About(Fl_Widget *o, void *v)
{
  (void) o;
  Ep128EmuGUI&  gui_ = *(reinterpret_cast<Ep128EmuGUI *>(v));
  gui_.aboutWindow->show();
}

