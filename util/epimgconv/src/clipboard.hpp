// Clipboard images use FLTK's native Windows, X11/Wayland and macOS support.
#ifndef EPIMGCONV_CLIPBOARD_HPP
#define EPIMGCONV_CLIPBOARD_HPP

#include <FL/Fl_Window.H>
#include <FL/Fl_Shared_Image.H>

class Ep128ImgConvGUI;

class Ep128ImgConvGUI_Window : public Fl_Window {
 private:
  Ep128ImgConvGUI *gui;
  bool pastePending = false, pasteObsolete = false;
 public:
  Ep128ImgConvGUI_Window(int w, int h, const char *label = 0)
    : Fl_Window(w, h, label), gui(0) {}
  void setGUI(Ep128ImgConvGUI *value) { gui = value; }
  void sourceChanged() { pasteObsolete = pastePending; }
  virtual int handle(int event);
};

#endif
