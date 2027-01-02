// Independent GUI-only disk-image picker history; no emulator state changes.
#ifndef EP128EMU_DRIVE_FOLDER_HISTORY_HPP
#define EP128EMU_DRIVE_FOLDER_HISTORY_HPP
#include <stdexcept>
#include <string>

class Ep128EmuDiskFolderHistory {
public:
  enum Family { Enterprise = 0, CPC = 1, TVC = 2,
                SpeccyDOS = 3, TRDOS = 4, FamilyCount = 5 };
  enum { DrivesPerFamily = 4 };
private:
  std::string directories[FamilyCount][DrivesPerFamily];
  static void check(unsigned int family, unsigned int drive) {
    if (family >= FamilyCount || drive >= DrivesPerFamily)
      throw std::out_of_range("invalid disk picker drive identity");
  }
public:
  static std::string configKey(unsigned int family, unsigned int drive) {
    check(family, drive);
    static const char *names[FamilyCount] = {
      "enterprise", "cpc", "tvc", "speccydos", "trdos"
    };
    std::string key("gui.diskImageDirectory.");
    key += names[family];
    key += '.';
    key += char((family == SpeccyDOS ? '0' : 'a') + int(drive));
    return key;
  }
  std::string& entry(unsigned int family, unsigned int drive) {
    check(family, drive);
    return directories[family][drive];
  }
  const std::string& entry(unsigned int family, unsigned int drive) const {
    check(family, drive);
    return directories[family][drive];
  }
  // The native picker reports the selected file's parent in dir. Cancel,
  // error and eject never write the saved folder. Empty slots use a neutral
  // initial directory independent of every other device or drive.
  template <typename Picker>
  bool select(unsigned int family, unsigned int drive,
              std::string& selectedFile, const std::string& initialDirectory,
              Picker picker) {
    std::string& saved = entry(family, drive);
    std::string dir(saved.empty() ? initialDirectory : saved);
    if (!picker(selectedFile, dir))
      return false;
    if (!dir.empty())
      saved = dir;
    return true;
  }
};
#endif
