#ifndef EP128EMU_MACOS_ACTIVITY_HPP
#define EP128EMU_MACOS_ACTIVITY_HPP
#include <stddef.h>

#ifdef __APPLE__
class Fl_Window;
#include "macos_key_identity.hpp"
Ep128EmuMacKey::Event ep128emuMacOSGuestKeyEvent(int rawKey, bool isPress);
void *ep128emuBeginMacOSRealtimeActivity();
void ep128emuEndMacOSRealtimeActivity(void *activityToken);
void ep128emuSetMacOSTitlebarStatus(Fl_Window *window, const char *text,
                                 bool visible);
void ep128emuActivateMacOSWindow(Fl_Window *window);
// Set the running Dock icon to match EP, ZX, CPC or TVC; Finder .app icon stays fixed.
void ep128emuSetMacOSMachineDockIcon(int machineIconIndex);
float ep128emuGetMacOSBackingScale(Fl_Window *window);
int ep128emuGetMacOSWindowFrameExtraHeight(Fl_Window *window);
void ep128emuResizeMacOSWindowExact(Fl_Window *window, int x, int y, int w, int h);
void ep128emuRememberMacOSDragSourceApplication();
bool ep128emuHideRememberedMacOSDragSourceApplication();
void ep128emuUnhideRememberedMacOSDragSourceApplication();
void ep128emuClearRememberedMacOSDragSourceApplication();
// Asynchronous host-only acoustic relay click (does not alter DAVE audio).
bool ep128emuPrepareMacOSRelayClick();
bool ep128emuPlayMacOSRelayClick();
// Short, quiet, host-only screenshot confirmation; no guest audio changes.
bool ep128emuPrepareMacOSScreenshotChime();
bool ep128emuPlayMacOSScreenshotChime();
// Independent, bounded host-only printer effect.
#endif

#endif
