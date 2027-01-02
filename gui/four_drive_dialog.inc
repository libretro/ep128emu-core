// The old menu callback blocked the real GUI update loop in a nested
// Fl::wait(0.016). Opening this panel must return immediately so the main
// emulator window keeps receiving keystrokes, menus and FPS/speed updates.
// FLTK 1.4 resets readonly inputs to the start on value(), including
// repeated assignments to a horizontally scrolled input. Only replace a
// changed path; at initial presentation or replacement show the filename
// end without moving focus or selecting text. Full paths remain copyable.
static void c09SetImagePathView(Fl_Input *input,const char *path,bool initial)
{
  if(!initial && std::strcmp(input->value(),path)==0)return;
  input->value(path);
  input->insert_position(input->size(),input->size());
  input->redraw();
}

void Ep128EmuGUI::c09DiskPanelOpen_(bool restoreFocusAfterDisable)
{
  Ep128EmuGUI& g=*this;
  if(c09ZXDiskSession || typeid(g.vm)!=typeid(ZX128::ZX128VM) ||
     !g.mainWindow->shown() || g.exitFlag || g.restartMachineType>=0)
    return;
    bool speccy=false,beta=false,mounted[4]={false,false,false,false};
    bool protectedMedia[4]={false,false,false,false};
    bool canProtect[4]={true,true,true,true};
    unsigned selectedDrive=0;
    std::string paths[4];
    if(!g.lockVMThread(100)) {
      g.errorMessage("Spectrum disk manager: VM busy; retry");return;
    }
    try {
      ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(g.vm);
      ZX128::SpeccyDOSBus *sp=zx.getSpeccyDOSForTesting();
      ZX128::BetaDiskBus *bd=zx.getBetaDiskForTesting();
      speccy=(sp!=0);beta=(bd!=0);
      if(speccy && beta)
        throw std::runtime_error("Spectrum disk manager: conflicting controllers");
      if(sp)selectedDrive=sp->getDriveNumber();
      if(bd)selectedDrive=bd->getSelectedDriveNumber();
      for(unsigned n=0;n<4;++n) {
        if(sp) {
          Ep128Emu::FloppyDrive& drive=sp->getDrive(n);
          mounted[n]=drive.haveDisk();
          paths[n]=(n==0 ? g.speccyDOSMountedSDDPath : g.c09SpeccyImagePath[n]);
          protectedMedia[n]=(mounted[n] ? drive.getIsWriteProtected() :
              (n==0 ? g.speccyDOSWriteProtect : g.c09SpeccyWriteProtect[n]));
          canProtect[n]=!mounted[n] || drive.isNativeSDDWritable();
        }
        else if(bd) {
          mounted[n]=bd->isDiskMounted(n);
          paths[n]=g.c09BetaImagePath[n];
          protectedMedia[n]=(mounted[n] ? bd->isWriteProtected(n) :
              (n==0 ? g.betaDiskWriteProtect : g.c09BetaWriteProtect[n]));
          canProtect[n]=!mounted[n] || bd->isWritableCopyMounted(n);
        }
      }
    }
    catch (const std::exception& e) {
      g.unlockVMThread();g.errorMessage(e.what());return;
    }
    g.unlockVMThread();
  C09ZXDiskSession *st=new C09ZXDiskSession(g);
  try {
    // Snapshot the GUI-owned firmware lifecycle after reading its VM state.
    const unsigned controllerGeneration=c09ZXDiskControllerGeneration;



    Ep128EmuGUI_DiskConfigWindow& d=*g.diskConfigWindow;
    Fl_Window& window=*d.window;
    st->shell=new C09SharedDiskWindow(d);
    C09SharedDiskWindow& sharedShell=*st->shell;
    st->chosen.action=C09Close;
    st->chosen.slot=0;
    st->chosen.window=&window;
    st->chosen.gui=&g;
    st->chosen.speccy=speccy;
    st->chosen.insertPath.clear();
    C09ZXDiskSelection& chosen=st->chosen;
    C09ZXDiskButton *buttons=st->buttons;int nButtons=0;
    const bool active=speccy||beta;
    // Initial snapshot is not enough: TR-DOS auto-enter may finish while
    // this modeless dialog remains open. Track it and re-enable actions
    // when the short guest keyboard sequence releases its safety guard.
    const bool idleInput=g.betaDOSInputStep<0 && g.archiveAutoRunPhase<0;
    st->lastInputReady=idleInput;
    Fl_Button *inserts[4]={d.floppyAInsertButton,d.floppyBInsertButton,
                           d.floppyCInsertButton,d.floppyDInsertButton};
    Fl_Button *ejects[4]={d.floppyAEjectButton,d.floppyBEjectButton,
                          d.floppyCEjectButton,d.floppyDEjectButton};
    Fl_Button *protects[4]={d.floppyAProtectButton,d.floppyBProtectButton,
                            d.floppyCProtectButton,d.floppyDProtectButton};
    Fl_Box *mediaInfo[4]={d.floppyAMediaInfo,d.floppyBMediaInfo,
                          d.floppyCMediaInfo,d.floppyDMediaInfo};
    Fl_Input *filenames[4]={d.floppyAImageFileValuator,
                            d.floppyBImageFileValuator,
                            d.floppyCImageFileValuator,
                            d.floppyDImageFileValuator};
    Fl_Value_Input *tracks[4]={d.floppyATracksValuator,
                               d.floppyBTracksValuator,
                               d.floppyCTracksValuator,
                               d.floppyDTracksValuator};
    Fl_Value_Input *sides[4]={d.floppyASidesValuator,
                              d.floppyBSidesValuator,
                              d.floppyCSidesValuator,
                              d.floppyDSidesValuator};
    Fl_Value_Input *sectors[4]={d.floppyASectorsPerTrackValuator,
                                d.floppyBSectorsPerTrackValuator,
                                d.floppyCSectorsPerTrackValuator,
                                d.floppyDSectorsPerTrackValuator};
    Fl_Choice *bytes[4]={d.floppyABytesPerSectorValuator,
                         d.floppyBBytesPerSectorValuator,
                         d.floppyCBytesPerSectorValuator,
                         d.floppyDBytesPerSectorValuator};
    d.diskConfigTabs->value(d.diskConfigTabs->child(0)); // Floppy
    for(int n=0;n<4;++n) {
      sharedShell.remember(inserts[n]);
      sharedShell.remember(ejects[n]);
      sharedShell.remember(protects[n]);
      sharedShell.remember(filenames[n]);
      sharedShell.remember(mediaInfo[n]);
      sharedShell.remember(tracks[n]);
      sharedShell.remember(sides[n]);
      sharedShell.remember(sectors[n]);
      sharedShell.remember(bytes[n]);
      filenames[n]->readonly(1);  // Existing EP media configuration is untouched.
      c09SetImagePathView(filenames[n],mounted[n] ? paths[n].c_str() : "",true);
      // Original legacy editable inputs have a bright yellow caret (color 3).
      // Hide that caret in ZX's read-only display fields, not in EP/CPC/TVC.
      filenames[n]->cursor_color(filenames[n]->color());
      if(n>=2)filenames[n]->copy_label(
          speccy ? (n==2?"2: ":"3: ") : (n==2?"C: ":"D: "));
      if(n<2) {
        Fl_Button *physical=(n==0?d.floppyADeviceButton:d.floppyBDeviceButton);
        sharedShell.remember(physical);
        physical->copy_label(speccy?(n==0?"0:":"1:"):(n==0?"A:":"B:"));
        physical->deactivate(); // EP host floppy-device picker is not ZX media.
      }
      // The ZX ROM/controller determines the disk geometry from the media.
      // Showing editable fields without applying them would silently lie.
      int t=-1,h=-1,r=-1,sectorIndex=2;
      char mediaLabel[165]={0};
      if(mounted[n] && !paths[n].empty()) {
        const Ep128Emu::C09DiskMedia m=Ep128Emu::inspectC09DiskMedia(paths[n]);
        if(m.identified()) {
          t=m.tracks;h=m.sides;r=m.sectors;
          sectorIndex=(m.bytesPerSector==128?0:
                       m.bytesPerSector==256?1:
                       m.bytesPerSector==1024?3:2);
          std::snprintf(mediaLabel,sizeof(mediaLabel),"%s",
              speccy?"SpeccyDOS SDD":"TR-DOS TRD");
        }
      }
      mediaInfo[n]->copy_label(mediaLabel);
      tracks[n]->value(double(t));
      sides[n]->value(double(h));
      sectors[n]->value(double(r));
      bytes[n]->value(sectorIndex);
      tracks[n]->deactivate();sides[n]->deactivate();
      sectors[n]->deactivate();bytes[n]->deactivate();
      Fl_Button *actions[3]={inserts[n],ejects[n],protects[n]};
      for(int op=0;op<3;++op) {
        const int action=op==0?C09Insert:op==1?C09Eject:C09Protect;
        buttons[nButtons].sel=&chosen;
        buttons[nButtons].action=action;
        buttons[nButtons].slot=n;
        actions[op]->callback(c09ZXDiskButtonClick,&buttons[nButtons++]);
        if(op==2)actions[op]->copy_label(
            protectedMedia[n]?"Unprotect":"Protect");
        if(!active || (op==0 && mounted[n]) || (op==1 && !mounted[n]) ||
           (op==2 && !canProtect[n]) || (beta && !idleInput))
          actions[op]->deactivate();
        else actions[op]->activate();
      }
    }
    // Legacy Apply/Clear would modify EP/CPC/TVC configuration: hide them
    // while the guest-owned ZX controller is active. Retain genuine tab rows.
    sharedShell.remember(d.floppyClearAllButton);
    sharedShell.remember(d.floppyApplyButton);
    sharedShell.remember(d.floppyOKButton);
    d.floppyClearAllButton->hide();
    d.floppyApplyButton->hide();
    d.floppyOKButton->copy_label("Close");
    buttons[nButtons].sel=&chosen;buttons[nButtons].action=C09Close;
    buttons[nButtons].slot=0;
    d.floppyOKButton->callback(c09ZXDiskButtonClick,&buttons[nButtons++]);
    char guestInfo[160];
    const char *systemLabel=speccy?"SpeccyDOS / SDD":beta?"TR-DOS / TRD":
        "No Spectrum disk controller";
    std::snprintf(guestInfo,sizeof(guestInfo),"%s | Selected drive: %c",
                  systemLabel,
                  speccy?char('0'+selectedDrive):char('A'+selectedDrive));
    // Wider left-aligned label fits both the selected-drive wording and
    // existing Beta Disk buttons beginning at x=355.
    Fl_Box *guest=new Fl_Box(10,413,337,28);
    st->guest=guest;
    guest->copy_label(guestInfo);
    guest->labelsize(12);
    guest->align(FL_ALIGN_LEFT|FL_ALIGN_INSIDE);
    if(beta) {
      Fl_Button *enter=new Fl_Button(355,415,110,25,"Enter TR-DOS");
      st->enterButton=enter;
      buttons[nButtons].sel=&chosen;buttons[nButtons].action=C09EnterDOS;
      buttons[nButtons].slot=0;
      enter->callback(c09ZXDiskButtonClick,&buttons[nButtons++]);
      if(!idleInput)enter->deactivate();
      Fl_Button *autob=new Fl_Button(470,415,136,25,
          g.betaDOSAutoEnterOnReset?"Auto-enter: ON":"Auto-enter: OFF");
      st->autoButton=autob;
      buttons[nButtons].sel=&chosen;buttons[nButtons].action=C09AutoDOS;
      buttons[nButtons].slot=0;
      autob->callback(c09ZXDiskButtonClick,&buttons[nButtons++]);
    }
    window.end();
    st->dialog=&d;st->window=&window;
    st->controllerGeneration=controllerGeneration;
    st->selectedDrive=selectedDrive;
    st->speccy=speccy;st->beta=beta;st->active=active;
    for(unsigned i=0;i<4U;++i) {
      st->mounted[i]=mounted[i];st->canProtect[i]=canProtect[i];
      st->paths[i]=paths[i];
      st->inserts[i]=inserts[i];
      st->ejects[i]=ejects[i];
      st->protects[i]=protects[i];
    }
    c09ZXDiskSession=st;
    c09DiskPanelOpen=true;
    c09DiskPanelOwner=&g;
    if(!window.shown())g.positionAuxiliaryWindow(&window);
    window.show();
    if(restoreFocusAfterDisable && !active)
      c09RestoreEmulatorFocusAfterROMDisable(g.mainWindow,g.emulatorWindow);
    Fl::add_timeout(0.016,&Ep128EmuGUI::c09DiskPanelTick_,&g);
  }
  catch(const std::exception& e) {
    if(c09ZXDiskSession==st) {
      c09ZXDiskSession=0;c09DiskPanelOpen=false;c09DiskPanelOwner=0;
    }
    delete st;
    g.errorMessage(e.what());
  }
  catch(...) {
    if(c09ZXDiskSession==st) {
      c09ZXDiskSession=0;c09DiskPanelOpen=false;c09DiskPanelOwner=0;
    }
    delete st;
    g.errorMessage("Spectrum disk panel: could not create controls");
  }
}

void Ep128EmuGUI::c09DiskPanelClose_(bool restoreFocus)
{
  Fl::remove_timeout(&Ep128EmuGUI::c09DiskPanelTick_,this);
  C09ZXDiskSession *st=c09ZXDiskSession;
  if(!st || st->gui!=this) return;
  // Reset the global pointer before RAII restores original FLTK callbacks.
  c09ZXDiskSession=0;c09DiskPanelOpen=false;c09DiskPanelOwner=0;
  delete st;
  if(restoreFocus && !c09PendingQuit && restartMachineType<0 &&
     mainWindow && mainWindow->shown())
    c09RestoreEmulatorFocusAfterROMDisable(mainWindow,emulatorWindow);
}

// Refresh the existing controls after a completed operation. The FLTK
// window, callback targets and footer widgets are not rebuilt or hidden.
void Ep128EmuGUI::c09DiskPanelRefresh_()
{
  C09ZXDiskSession *st=c09ZXDiskSession;
  if(!st || st->gui!=this || !st->window->shown() ||
     c09ZXDiskControllerGeneration!=st->controllerGeneration) return;
  if(nativePickerGate.busy() || guestFileIOPickerActive.load(std::memory_order_acquire))return;
  if(vmThread.lock(10)!=0)return;
  bool mounted[4]={false,false,false,false};
  bool wp[4]={false,false,false,false},canProtect[4]={false,false,false,false};
  std::string paths[4];
  try {
    ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(vm);
    ZX128::SpeccyDOSBus *sp=zx.getSpeccyDOSForTesting();
    ZX128::BetaDiskBus *bd=zx.getBetaDiskForTesting();
    if(st->speccy!=bool(sp)||st->beta!=bool(bd)){vmThread.unlock();return;}
    for(unsigned n=0;n<4;++n) {
      if(sp) {
        Ep128Emu::FloppyDrive& d=sp->getDrive(n);
        mounted[n]=d.haveDisk();
        paths[n]=(n==0?speccyDOSMountedSDDPath:c09SpeccyImagePath[n]);
        wp[n]=mounted[n]?d.getIsWriteProtected():(n==0?speccyDOSWriteProtect:c09SpeccyWriteProtect[n]);
        canProtect[n]=!mounted[n]||d.isNativeSDDWritable();
      }else if(bd) {
        mounted[n]=bd->isDiskMounted(n);
        paths[n]=c09BetaImagePath[n];
        wp[n]=mounted[n]?bd->isWriteProtected(n):(n==0?betaDiskWriteProtect:c09BetaWriteProtect[n]);
        canProtect[n]=!mounted[n]||bd->isWritableCopyMounted(n);
      }
    }
  }catch(...){vmThread.unlock();return;}
  vmThread.unlock();
  Ep128EmuGUI_DiskConfigWindow& d=*st->dialog;
  Fl_Input *names[4]={d.floppyAImageFileValuator,d.floppyBImageFileValuator,
                       d.floppyCImageFileValuator,d.floppyDImageFileValuator};
  Fl_Box *info[4]={d.floppyAMediaInfo,d.floppyBMediaInfo,d.floppyCMediaInfo,d.floppyDMediaInfo};
  Fl_Value_Input *tracks[4]={d.floppyATracksValuator,d.floppyBTracksValuator,d.floppyCTracksValuator,d.floppyDTracksValuator};
  Fl_Value_Input *sides[4]={d.floppyASidesValuator,d.floppyBSidesValuator,d.floppyCSidesValuator,d.floppyDSidesValuator};
  Fl_Value_Input *sectors[4]={d.floppyASectorsPerTrackValuator,d.floppyBSectorsPerTrackValuator,d.floppyCSectorsPerTrackValuator,d.floppyDSectorsPerTrackValuator};
  Fl_Choice *bytes[4]={d.floppyABytesPerSectorValuator,d.floppyBBytesPerSectorValuator,d.floppyCBytesPerSectorValuator,d.floppyDBytesPerSectorValuator};
  const bool ready=!st->beta || (betaDOSInputStep<0 && archiveAutoRunPhase<0);
  for(unsigned n=0;n<4;++n) {
    st->mounted[n]=mounted[n];st->canProtect[n]=canProtect[n];st->paths[n]=paths[n];
    c09SetImagePathView(names[n],mounted[n]?paths[n].c_str():"",false);
    int t=-1,h=-1,r=-1,b=2;
    const char *label="";
    if(mounted[n]&&!paths[n].empty()) {
      // Disk geometry is display-only; a removed or inaccessible file must
      // not disturb the live mount or the callback/session lifetime.
      try {
        const Ep128Emu::C09DiskMedia m=Ep128Emu::inspectC09DiskMedia(paths[n]);
        if(m.identified()) {
          t=m.tracks;h=m.sides;r=m.sectors;
          b=m.bytesPerSector==128?0:m.bytesPerSector==256?1:m.bytesPerSector==1024?3:2;
          label=st->speccy?"SpeccyDOS SDD":"TR-DOS TRD";
        }
      }catch(...){}
    }
    info[n]->copy_label(label);
    tracks[n]->value(t);sides[n]->value(h);sectors[n]->value(r);bytes[n]->value(b);
    st->protects[n]->copy_label(wp[n]?"Unprotect":"Protect");
    if(st->active&&ready&&!mounted[n])st->inserts[n]->activate();else st->inserts[n]->deactivate();
    if(st->active&&ready&&mounted[n])st->ejects[n]->activate();else st->ejects[n]->deactivate();
    if(st->active&&ready&&canProtect[n])st->protects[n]->activate();else st->protects[n]->deactivate();
  }
  if(st->enterButton){if(ready)st->enterButton->activate();else st->enterButton->deactivate();}
  if(st->autoButton)st->autoButton->copy_label(betaDOSAutoEnterOnReset?"Auto-enter: ON":"Auto-enter: OFF");
  st->lastInputReady=ready;st->refreshPending=false;
  st->window->redraw();
}

// A GUI-only timer ticks while the panel is open. Returning from the
// menu callback lets the application's real updateDisplay() loop run:
// keyboard, menus, FPS/CPU indicators and guest input are no longer starved.
void Ep128EmuGUI::c09DiskPanelTick_(void *userData)
{
  Ep128EmuGUI& g=*static_cast<Ep128EmuGUI*>(userData);
  C09ZXDiskSession *st=c09ZXDiskSession;
  if(!st || st->gui!=&g) return;
  if(!g.mainWindow->shown() || g.exitFlag || g.restartMachineType>=0 ||
     typeid(g.vm)!=typeid(ZX128::ZX128VM)) {
    g.c09DiskPanelClose_(false);
    return;
  }
  Ep128Emu::VMThread::VMThreadStatus status(g.vmThread);
  if(status.threadStatus!=0) {
    g.exitFlag=true;
    g.c09DiskPanelClose_(false);
    return;
  }
  if(c09ZXDiskControllerGeneration!=st->controllerGeneration) {
    const bool previousControllerActive=st->active;
    g.c09DiskPanelClose_(false);
    g.c09DiskPanelOpen_(previousControllerActive);
    return;
  }
  if(!st->window->shown()) {g.c09DiskPanelClose_(true);return;}
  if(g.nativePickerGate.busy()) {
    Fl::repeat_timeout(0.016,&Ep128EmuGUI::c09DiskPanelTick_,&g);
    return;
  }
  if(st->refreshPending && !st->pending)g.c09DiskPanelRefresh_();
  if(!st->pending) {
    // The outer GUI loop now refreshes all disk LEDs and frame statistics.
    // This tick only tracks the guest-selected drive and late BetaDOS input.
    unsigned selectedDrive=status.selectedFloppyDrive;
    if(st->active && selectedDrive<4U && selectedDrive!=st->selectedDrive) {
      st->selectedDrive=selectedDrive;
      char label[160];
      const char *systemLabel=st->speccy ? "SpeccyDOS / SDD" :
                              st->beta ? "TR-DOS / TRD" :
                                         "No Spectrum disk controller";
      std::snprintf(label,sizeof(label),"%s | Selected drive: %c",
                    systemLabel,st->speccy?char('0'+selectedDrive):
                                                    char('A'+selectedDrive));
      st->guest->copy_label(label);
      st->guest->redraw();
    }
    if(st->beta) {
      const bool ready=g.betaDOSInputStep<0 && g.archiveAutoRunPhase<0;
      if(ready!=st->lastInputReady) {
        st->lastInputReady=ready;
        if(st->enterButton) {if(ready)st->enterButton->activate();else st->enterButton->deactivate();}
        for(unsigned n=0;n<4U;++n) {
          if(ready && !st->mounted[n])st->inserts[n]->activate();
          else st->inserts[n]->deactivate();
          if(ready && st->mounted[n])st->ejects[n]->activate();
          else st->ejects[n]->deactivate();
          if(ready && st->canProtect[n])st->protects[n]->activate();
          else st->protects[n]->deactivate();
        }
      }
    }
    Fl::repeat_timeout(0.016,&Ep128EmuGUI::c09DiskPanelTick_,&g);
    return;
  }
  // Keep the same window and callbacks alive. The timer owns a copy of
  // the request; no pointer into the session is used after native show
  // without rechecking its unique lifetime token and controller generation.
  C09ZXDiskSelection chosen=st->chosen;
  const uint64_t token=st->sessionToken;
  const unsigned generation=st->controllerGeneration;
  const bool speccy=st->speccy,beta=st->beta,active=st->active;
  bool mounted[4];std::string paths[4];
  for(unsigned n=0;n<4U;++n) {
    mounted[n]=st->mounted[n];paths[n]=st->paths[n];
  }
  st->pending=false;st->actionBusy=true;
  try {
    if(chosen.action==C09EnterDOS) {
      if(beta)menuCallback_Machine_BetaDiskEnterDOS((Fl_Widget*)0,&g);
    } else if(chosen.action==C09AutoDOS) {
      if(beta) {
        g.betaDOSAutoEnterOnReset=!g.betaDOSAutoEnterOnReset;
        if(!g.betaDOSAutoEnterOnReset)g.cancelBetaDOSAutoEnter();
        else g.armBetaDOSAutoEnterIfReady();
        g.updateMenu();
      }
    } else if(active && chosen.slot>=0 && chosen.slot<4) {
      const unsigned slot=unsigned(chosen.slot);
      if(beta && (g.betaDOSInputStep>=0 || g.archiveAutoRunPhase>=0))
        throw std::runtime_error("Beta Disk: wait for pending keyboard action");
      std::string insertPath;
      if(chosen.action==C09Insert) {
        char title[100];
        std::snprintf(title,sizeof(title),"Insert %s into drive %c",
            speccy?"SDD":"TRD",speccy?char('0'+slot):char('A'+slot));
        if(!g.browseDiskImage(insertPath,
            speccy?Ep128EmuDiskFolderHistory::SpeccyDOS:Ep128EmuDiskFolderHistory::TRDOS,
            slot,speccy?"SpeccyDOS SDD images\t*.sdd":"TR-DOS TRD images\t*.trd",
            title))insertPath.clear();
        if(!c09ZXDiskSession || c09ZXDiskSession->sessionToken!=token) return;
        if(c09ZXDiskControllerGeneration!=generation || g.exitFlag ||
           g.restartMachineType>=0 || !g.mainWindow->shown() ||
           !c09ZXDiskSession->window->shown()) {
          // Never mount against a replacement/closed controller.
          insertPath.clear();
        }
      }
      if(chosen.action!=C09Insert || !insertPath.empty()) {
      if(chosen.action==C09Insert) {
        const Ep128Emu::C09DiskMedia media=
             Ep128Emu::inspectC09DiskMedia(insertPath);
        if(speccy && media.type!=Ep128Emu::C09DiskMedia::SpeccySDD)
          throw std::runtime_error("SpeccyDOS: use validated 640 KiB .sdd image");
        if(beta && media.type!=Ep128Emu::C09DiskMedia::BetaTRD)
          throw std::runtime_error("Beta Disk: use validated .trd image");
        for(unsigned other=0;other<4;++other)if(other!=slot && mounted[other]
                && c09ZXSameHostImage(insertPath,paths[other]))
          throw std::runtime_error("Disk already mounted in another drive");
      }
      if(!g.lockVMThread())
        throw std::runtime_error("Spectrum disk manager: VM is busy");
      try {
        ZX128::ZX128VM& zx=static_cast<ZX128::ZX128VM&>(g.vm);
        ZX128::SpeccyDOSBus *sp=zx.getSpeccyDOSForTesting();
        ZX128::BetaDiskBus *bd=zx.getBetaDiskForTesting();
        if(c09ZXDiskControllerGeneration!=generation || speccy!=bool(sp) || beta!=bool(bd))
          throw std::runtime_error("Disk controller changed; retry operation");
        if(chosen.action==C09Insert) {
          // Repeat duplicate-image test after file picker under VM lock.
          for(unsigned other=0;other<4;++other)if(other!=slot) {
            const bool occupied=sp?sp->getDrive(other).haveDisk():
                                   bd->isDiskMounted(other);
            const std::string& old=sp?
                (other==0?g.speccyDOSMountedSDDPath:g.c09SpeccyImagePath[other]):
                g.c09BetaImagePath[other];
            if(occupied && (old.empty() || c09ZXSameHostImage(insertPath,old)))
              throw std::runtime_error("Image already in use or unknown on other drive");
          }
          if(sp) {
            Ep128Emu::FloppyDrive& drive=sp->getDrive(slot);
            if(drive.haveDisk())throw std::runtime_error("Eject old SDD first");
            // Retain the qualified native SDD RW path and its RO fallback.
            try {drive.setDiskImageFile(insertPath,80,2,16,256,false,true);}
            catch (...) {drive.setDiskImageFile(insertPath,80,2,16,256,true);}
            const bool wp=slot==0?g.speccyDOSWriteProtect:
                                       g.c09SpeccyWriteProtect[slot];
            drive.setUserWriteProtected(wp);
            g.c09SpeccyImagePath[slot]=insertPath;
            if(slot==0)g.speccyDOSMountedSDDPath=insertPath;
          }
          else if(bd) {
            if(bd->isDiskMounted(slot))
              throw std::runtime_error("Eject old TRD first");
            const Ep128EmuBetaMedia::StagedTRD media=
                  Ep128EmuBetaMedia::inspectTRDWritableExisting(insertPath);
            std::vector<uint8_t> rom(16384U);
            for(size_t i=0;i<rom.size();++i)
              rom[i]=bd->readROM(uint16_t(i));
            if(Ep128EmuBetaMedia::writableROMApproved(rom)) {
              try {bd->mountWritableTRD(slot,media.path,media.tracks,media.sides);}
              catch (...) {bd->mountProtectedExisting(slot,media.path,
                                                        media.tracks,media.sides);}
            }
            else bd->mountProtectedExisting(slot,media.path,
                                              media.tracks,media.sides);
            const bool wp=slot==0?g.betaDiskWriteProtect:
                                       g.c09BetaWriteProtect[slot];
            bd->setWriteProtected(slot,wp || !bd->isWritableCopyMounted(slot));
            g.c09BetaImagePath[slot]=insertPath;
          }
          g.vmThread.clearRewindHistory();
        }
        else if(chosen.action==C09Eject) {
          if(sp) {
            Ep128Emu::FloppyDrive& drive=sp->getDrive(slot);
            if(!drive.syncNativeSDD())
              throw std::runtime_error("SpeccyDOS: SDD sync failed; eject cancelled");
            drive.setDiskImageFile("",80,2,16,256);
            g.c09SpeccyImagePath[slot].clear();
            if(slot==0)g.speccyDOSMountedSDDPath.clear();
          }
          else if(bd) {
            bd->ejectReadOnly(slot);
            g.c09BetaImagePath[slot].clear();
          }
          g.vmThread.clearRewindHistory();
        }
        else if(chosen.action==C09Protect) {
          if(sp) {
            Ep128Emu::FloppyDrive& drive=sp->getDrive(slot);
            if(drive.haveDisk() && !drive.isNativeSDDWritable())
              throw std::runtime_error("SpeccyDOS: read-only image; eject to change mode");
            const bool wp=!(slot==0?g.speccyDOSWriteProtect:
                                      g.c09SpeccyWriteProtect[slot]);
            g.c09SpeccyWriteProtect[slot]=wp;
            if(slot==0)g.speccyDOSWriteProtect=wp;
            if(drive.haveDisk())drive.setUserWriteProtected(wp);
          }
          else if(bd) {
            if(bd->isDiskMounted(slot) && !bd->isWritableCopyMounted(slot))
              throw std::runtime_error("Beta Disk: image/ROM is read-only");
            const bool wp=!(slot==0?g.betaDiskWriteProtect:
                                      g.c09BetaWriteProtect[slot]);
            g.c09BetaWriteProtect[slot]=wp;
            if(slot==0)g.betaDiskWriteProtect=wp;
            if(bd->isDiskMounted(slot))bd->setWriteProtected(slot,wp);
          }
        }
      }
      catch (...) {g.unlockVMThread();throw;}
      g.unlockVMThread();
      g.updateMenu();
      if(beta && chosen.action==C09Insert)
        g.armBetaDOSAutoEnterIfReady();
      }
    }
  }
  catch(const std::exception& e) {g.errorMessage(e.what());}
  catch(...) {g.errorMessage("Spectrum disk operation failed");}
  st=c09ZXDiskSession;
  if(!st || st->sessionToken!=token) return;
  st->actionBusy=false;
  if(!st->window->shown() || g.exitFlag || g.restartMachineType>=0 ||
     !g.mainWindow->shown()) {g.c09DiskPanelClose_(false);return;}
  if(c09ZXDiskControllerGeneration!=generation) {
    const bool wasActive=st->active;
    g.c09DiskPanelClose_(false);
    g.c09DiskPanelOpen_(wasActive);
    return;
  }
  st->refreshPending=true;
  g.c09DiskPanelRefresh_();
  Fl::repeat_timeout(0.016,&Ep128EmuGUI::c09DiskPanelTick_,&g);
}
