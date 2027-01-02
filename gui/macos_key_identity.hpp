#ifndef EP128EMU_MACOS_KEY_IDENTITY_HPP
#define EP128EMU_MACOS_KEY_IDENTITY_HPP

#include <FL/Enumerations.H>

namespace Ep128EmuMacKey {

// Physical ANSI positions as used by FLTK's Darwin fallback. The host
// layout supplies the unmodified ASCII symbol where possible; digit
// positions, ISO and Escape retain FLTK's existing identity.
inline int physicalBase(unsigned vk)
{
  static const char keys[0x33] = {
    'a','s','d','f','h','g','z','x','c','v',0,'b','q','w','e','r',
    'y','t','1','2','3','4','6','5','=','9','7','-','8','0',']','o',
    'u','[','i','p',0,'l','j','\'','k',';','\\',',','/','n','m','.',
    0,' ','`'
  };
  if (vk == 0x0a) return FL_Iso_Key;
  if (vk == 0x35) return FL_Escape;
  return (vk < sizeof(keys) ? int(keys[vk]) : 0);
}

inline int stableKey(unsigned vk, unsigned unmodified)
{
  const int base = physicalBase(vk);
  if (!base || base >= 0xff00 || (base >= '0' && base <= '9'))
    return base;
  if (unmodified >= 'A' && unmodified <= 'Z')
    unmodified += 'a' - 'A';
  return (unmodified >= 32 && unmodified < 127 ? int(unmodified) : base);
}

// TVC's standard matrix follows the Hungarian physical key positions.
// This adaptation is used only with the verified legacy stock bindings.
inline int tvcHungarianKey(unsigned vk, int key)
{
  switch (vk) {
  case 0x06: return 'z';  // TVC Y
  case 0x10: return 'y';  // TVC Z
  case 0x1b: return '-';  // TVC Ü
  case 0x2c: return '/';  // TVC minus
  case 0x0a: return '`';  // TVC 0
  case 0x32: return FL_Escape; // TVC Í
  case 0x35: return FL_End;    // TVC Escape on the legacy STOP binding
  default: return key;
  }
}

struct Event {
  int physical = -1;
  int key = 0;
  bool hungarian = false;
};

} // namespace Ep128EmuMacKey
#endif
