#ifndef EP128EMU_GUI_CBM1541_DEBUGGER_HPP
#define EP128EMU_GUI_CBM1541_DEBUGGER_HPP
class Ep128EmuGUI;
class Cbm1541DebuggerWindow {
  class Impl;
  Impl* p_;
  Cbm1541DebuggerWindow(const Cbm1541DebuggerWindow&);
  Cbm1541DebuggerWindow& operator=(const Cbm1541DebuggerWindow&);
 public:
  explicit Cbm1541DebuggerWindow(Ep128EmuGUI&);
  ~Cbm1541DebuggerWindow();
  void open();
  void poll();
  void shutdown();
  bool active() const;
  bool stopped() const;
};
#endif
