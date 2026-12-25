
// ep128emu -- portable Enterprise 128 emulator
// Copyright (C) 2003-2016 Istvan Varga <istvanv@users.sourceforge.net>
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

#ifndef EP128EMU_GUI_HPP
#define EP128EMU_GUI_HPP

#include "ep128emu.hpp"
#include "fileio.hpp"
#include "system.hpp"
#include "display.hpp"
#include "fldisp.hpp"
#ifndef DISABLE_OPENGL_DISPLAY
#  include "gldisp.hpp"
#endif
#include "joystick.hpp"
#include "soundio.hpp"
#include "vm.hpp"
#include "vmthread.hpp"
#include "cfg_db.hpp"
#include "emucfg.hpp"
#include "script.hpp"
#if defined(__APPLE__) || defined(WIN32)
#  include "speccydos_media.hpp"
#  include "betadisk_media.hpp"
#  include "betadisk_bundled_rom.hpp"
#  include "betadisk_trdos_keyboard.hpp"
#endif

#include <FL/Fl_Menu_Item.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_File_Chooser.H>
#include <FL/Fl_Native_File_Chooser.H>

class Ep128EmuGUI;

// The menu takes input ownership even when FLTK does not send FL_UNFOCUS.
class Ep128EmuMenuBar : public Fl_Menu_Bar {
 public:
  Ep128EmuMenuBar(int x, int y, int w, int h, const char *label = 0)
    : Fl_Menu_Bar(x, y, w, h, label) {}
  virtual int handle(int event);
};

// Keep platform-specific BetaDisk cleanup out of FLUID-generated C++.
void ep128emuShutdownBetaPre(Ep128EmuGUI&);
void ep128emuShutdownBetaPost(Ep128EmuGUI&);
class Ep128EmuGUI_DiskConfigWindow;
class Ep128EmuGUI_DisplayConfigWindow;
class Ep128EmuGUI_KbdConfigWindow;
class Ep128EmuGUI_SoundConfigWindow;
class Ep128EmuGUI_MachineConfigWindow;
class Ep128EmuGUI_DebugWindow;
class Ep128EmuGUI_AboutWindow;
class Ep128EmuGUI_ShortcutConfigWindow;
class Ep128EmuGUIMonitor;
class Ep128EmuGUI_LuaScript;
class Ep128EmuGUI_ScrollableOutput;

#include "drive_folder_history.hpp"
#include "zx_disk_remount.hpp"
#include "native_picker_gate.hpp"
#include "debugger.hpp"
#include "shortcut_cfg.hpp"
#include <atomic>
#include <map>
#include "cbm_printer_spool.hpp"
class CbmPrinterPreviewWindow;
class Cbm1541DebuggerWindow;
#include "gui_fl.hpp"
#include "disk_cfg_fl.hpp"
#include "disp_cfg_fl.hpp"
#include "kbd_cfg_fl.hpp"
#include "snd_cfg_fl.hpp"
#include "vm_cfg_fl.hpp"
#include "debug_fl.hpp"
#include "about_fl.hpp"
#include "monitor.hpp"

#endif  // EP128EMU_GUI_HPP

