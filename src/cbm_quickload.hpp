#ifndef EP128EMU_CBM_QUICKLOAD_HPP
#define EP128EMU_CBM_QUICKLOAD_HPP

#include <cstdint>
#include <cstddef>
#include <vector>
#include <string>
#include <array>
#include <algorithm>
// Existing dependency-free host SHA256 implementation; no FLTK or OS API.
#include "../gui/c15_sha256.hpp"

namespace Ep128EmuCbmQuickLoad {

// Read-only EXOS 2.1 / EXOS 2.4 UK scan-chain contract, qualified against
// native guest execution and kernel disassembly C647/C8B0/CA16. Addresses
// are physical: FF system segment, root at BFC0..BFC2 (page 2 view).
static const uint32_t root = 0x3FFFC0U;
static const uint32_t rstVector = 0x3FFFF8U;
static const char* const driverSHA256 =
    "b112984ecac2d43bdf64a3aaa8364bc395c5ed2b60e9f2cb8361a1b2115b125c";
static const size_t driverSize = 2912U;
static const char* const tapeSHA256 =
    "2b0b2dfd0318655b090ddbc9345d15c72fa35284fb95a6d64fd52a9b8d93f4aa";
static const size_t tapeSize = 3478U;
template<class Read> inline bool knownFileIO(Read read)
{
  std::vector<uint8_t> bytes(16384);
  for(size_t i=0;i<bytes.size();++i) bytes[i]=read(0x40000U+uint32_t(i));
  return Ep128EmuC15SHA256::hex(bytes)==
      "752ca9938e9d7748f6a4d2a05803d5d98641fe7b9c482271903baed2f8633af2";
}
enum State { Idle, Running, Complete, Failed, Cancelled };
enum FileState { NoFile, Armed, Opened, Closed, FileError };
enum Resident { InvalidChain = -1, Absent = 0, Present = 1 };

template<class Read> inline bool knownKernel(Read read)
{
  std::vector<uint8_t> bytes(16384);
  for(size_t i=0;i<bytes.size();++i) bytes[i]=read(uint32_t(i));
  const std::string hash=Ep128EmuC15SHA256::hex(bytes);
  return hash=="4a460fb59fa4d45f838581e5a42df9169c5111be12ddb29a43cbb02c757d785d" ||
         hash=="21d7d1e4fcb0b9d6089c071b512100c790e9271911558ce0fb675e98887f405d";
}
template<class Read> inline uint16_t word(Read read,uint32_t p)
{
  return uint16_t(unsigned(read(p)) | (unsigned(read(p+1U))<<8));
}
template<class Read> inline bool knownIECCode(Read read,uint32_t p)
{
  // Compare immutable IEC routines, not writable driver state. Normalize
  // only relocation words documented by the exact type-7 reference decoder.
  static const unsigned first=0x2DCU,last=0x4B5U;
  static const unsigned reloc[]={
    735,738,749,754,759,776,800,815,821,824,828,831,835,841,
    863,870,880,886,893,900,911,919,922,943,954,966,973,978,
    981,984,987,1009,1012,1020,1023,1026,1041,1050,1058,1064,
    1069,1076,1097,1100,1107,1119,1128,1134,1139,1146,1151,
    1154,1197,1202};
  if((p&0x3FFFU)+last>0x4000U ||
     read(p)!=0x79 || read(p+1)!=0xFD || read(p+2)!=0x21)
    return false;
  std::vector<uint8_t> code(last-first);
  for(unsigned i=first;i<last;++i) code[i-first]=read(p+i);
  for(unsigned i:reloc) {
    const unsigned j=i-first;
    const uint16_t v=uint16_t(word(read,p+i)-(p&0x3FFFU));
    code[j]=uint8_t(v);code[j+1]=uint8_t(v>>8);
  }
  return Ep128EmuC15SHA256::hex(code)==
      "d1846ddb318bff84abb8feaf3333d08bc1652b517fd498b7d6dfa26e7f51653e";
}
template<class Read,class IsRAM> inline Resident resident(Read read,IsRAM isRAM,uint32_t* owner=0)
{
  if(owner) *owner=0;
  if(!isRAM(0xFF)) return InvalidChain;
  uint32_t link=root;
  uint32_t seen[256];
  for(size_t i=0;i<256U;++i) {
    const uint8_t seg=read(link+2);
    if(!seg) return Absent;
    const uint16_t addr=word(read,link);
    if(!isRAM(seg) || addr<0x4003 || addr>=0x8000) return InvalidChain;
    const uint32_t p=uint32_t(seg)*0x4000U+(addr&0x3FFFU);
    if(std::find(seen,seen+i,p)!=seen+i) return InvalidChain;
    seen[i]=p;
    if(knownIECCode(read,p)) { if(owner) *owner=p; return Present; }
    link=p-3;
  }
  return InvalidChain;
}

// The original EXOS variable handler has one relocation operand.
template<class Read> inline bool knownUnitVariable(Read read,uint32_t p)
{
  if ((p&0x3FFFU)+0x8D3U>0x4000U) return false;
  const uint16_t off=uint16_t(p&0x3FFFU);
  if (word(read,p+0x51U)!=uint16_t(off+0xC8C7U)) return false;
  std::vector<uint8_t> code(0x31U);
  for(unsigned i=0;i<code.size();++i) code[i]=read(p+0x4FU+i);
  code[2]=0xC7; code[3]=0x08;
  return Ep128EmuC15SHA256::hex(code)==
      "a1ca8ab1e750554af3b93e2d34ae033bd15729fdaf52b13a9e9c8809605e8c5b";
}
// Only at explicit quick-load boundaries: conservative duplicate veto for
// the bundled stock driver. Bytes in allocated RAM are not proof of EXOS
// registration, and absence is not proof against a modified driver.
template<class Read,class IsRAM> inline bool stockDriverCodePresent(Read read,IsRAM isRAM)
{
  for (unsigned seg=0; seg<256U; ++seg) {
    if (!isRAM(uint8_t(seg))) continue;
    for (unsigned off=0; off+0x8D3U<=0x4000U; ++off) {
      const uint32_t p=uint32_t(seg)*0x4000U+off;
      if (read(p)==0x79U && read(p+1)==0xFDU && read(p+2)==0x21U &&
          knownIECCode(read,p) && knownUnitVariable(read,p)) return true;
    }
  }
  return false;
}
template<class Read,class IsRAM> inline uint32_t unitOwner(Read read,IsRAM isRAM)
{
  uint32_t p=0;
  if(resident(read,isRAM,&p)!=Present || !knownUnitVariable(read,p)) return 0;
  return p;
}
// Optional CBMKEEP 1.3–1.6, exact private ROM in its qualified slot 05h.
 // Never infer its state from a signature, a fixed RAM address, or a filename.
template<class Read> inline bool knownKeepROM(Read read)
{
  const uint32_t base=5U*0x4000U;
  if(read(base)!='E'||read(base+1)!='X') return false;
  std::vector<uint8_t> bytes(16384);
  for(unsigned i=0;i<bytes.size();++i) bytes[i]=read(base+i);
  const std::string hash=Ep128EmuC15SHA256::hex(bytes);
  return hash=="09c3c11e5670b7a6330c8449b64df2abd0c1a0f757f166fd3d951c3f9c3f7e8a" ||
         hash=="5610edad091389f97f945a5328d0a80bf6fbf4fbb0a2567e2b9a1825a9d22bb8" ||
         hash=="a17db429c07b5ed11bec256bfe76492ce99655e01fb79757e81790f1f824d5df" ||
         hash=="baf61400d3cdd97cfd186e8f122596299b48fa4eee5c8815e855da7c9c834ced";
}
// Stable passive descriptor for native keyboard commands only. Never
// use this declaration to locate or write a guest RAM owner.
template<class Read> inline bool hasKeepInterface(Read read, unsigned seg=5U)
{
  const uint32_t p=seg*0x4000U+0x3FF0U;
  const uint8_t magic[8]={'C','B','M','K','E','E','P',0};
  for(unsigned i=0;i<8;++i) if(read(p+i)!=magic[i]) return false;
  return true;
}
template<class Read> inline bool validKeepInterface(Read read, unsigned seg)
{
  const uint32_t base=seg*0x4000U,p=base+0x3FF0U;
  const uint8_t header[10]={'E','X','O','S','_','R','O','M',0,0};
  for(unsigned i=0;i<10;++i) if(read(base+i)!=header[i]) return false;
  if(read(p+8)!=1 || read(p+9)!=1) return false;
  for(unsigned i=10;i<16;++i) if(read(p+i)!=0) return false;
  return true;
}
template<class Read> inline bool nativeKeepROM(Read read)
{
  if(!hasKeepInterface(read)) return knownKeepROM(read);
  return validKeepInterface(read,5U);
}
// Scan actual ROM owners, not RAM, and reject ambiguous or unsupported
// declarations. Native EXOS command routing and init order remain guest-owned.
template<class Read,class IsROM> inline int findKeepInterface(Read read,IsROM isROM)
{
  int found=-1;
  for(unsigned seg=0;seg<256;++seg) {
    if(!isROM(uint8_t(seg)) || !hasKeepInterface(read,seg)) continue;
    if(found>=0 || !validKeepInterface(read,seg)) return -2;
    found=int(seg);
  }
  return found;
}
template<class Read,class IsROM> inline bool nativeKeepROM(Read read,IsROM isROM)
{
  const int seg=findKeepInterface(read,isROM);
  if(seg==-2) return false;
  if(seg>=0)
    return seg==5 || !isROM(5) || !knownKeepROM(read);
  return isROM(5) && knownKeepROM(read);
}
// Caller has verified exact EXOS, FF RAM and the exact slot05 ROM.
// C303-C313 allocates downwards from BF95; BF97 is the initial upper
// boundary, also the zero terminator of the ROM descriptor table.
template<class Read> inline uint32_t keepStateOwner(Read read)
{
  const uint32_t sys=0x3FC000U;
  const unsigned end=word(read,0x3FFF9CU);
  const unsigned low=word(read,0x3FFF95U),high=word(read,0x3FFF97U);
  if(low<0x83E8U||low>=high||high>=end||end>0xBF00U||
     (end-high)%4U||(end-high)/4U>64U) return 0;
  unsigned previous=256,upper=high;
  uint32_t state=0;
  for(unsigned a=end-4;a>=high;a-=4) {
    const uint32_t e=sys+(a&0x3FFFU);
    const unsigned seg=read(e);
    if(a==high) return !seg&&state&&upper==low ? state : 0;
    if(!seg||seg>=previous) return 0;
    previous=seg;
    const unsigned ram=read(e-1),iy=word(read,e-3);
    if(ram==0xFFU) {
      if(iy<low||iy>=upper) return 0;
      if(seg==5U) {
        if(upper-iy!=1U||state) return 0;
        const uint32_t candidate=sys+(iy&0x3FFFU);
        const unsigned value=read(candidate);
        if(value!=0&&(value<8||value>11)) return 0;
        state=candidate;
      }
      upper=iy;
    } else if(seg==5U) return 0;
  }
  return 0;
}
// Conservative guard for the measured EXOS 2.1/2.4 UK editor context.
// Nested EXOS calls can temporarily unmap the driver. Inspect saved maps,
// active EXOS stack and open secondary addresses, not just current maps.
template<class Read> inline const char* unitSelectionRefusal(Read read,uint32_t p,const uint8_t* pages,uint16_t sp)
{
  const uint8_t owner=uint8_t(p>>14);
  for(unsigned i=0;i<4;++i) if(pages[i]==owner) return "DRIVER_MAPPED";
  for(unsigned i=0;i<13;++i) if(read(p+0x8A2U+i)!=0) return "CBM_CHANNEL_OPEN";
  const uint8_t depth=read(0x3FFF79U);
  if(depth<0x81U || depth>0x83U) return "EXOS_DEPTH";
  if(pages[2]!=0xFF) return "EXOS_PAGE2";
  if(sp<0xB000U || sp>0xB1FDU) return "EXOS_SP";
  if(word(read,0x3FF1FDU)!=0xC948U) return "EXOS_EDITOR_MARKER";
  for(unsigned i=0;i<3;++i) if(read(0x3FFFFDU+i)==owner) return "DRIVER_SAVED_MAP";
  // C42A starts the outer EXOS frame at B217. C42D saves the
  // pre-entry depth, C432 saves AF', C436 saves the *previous*
  // BFFE/BFFF shadows and C441 saves the previous BFFD shadow.
  // C47C restores physical page 1 using the live BFFD before C47F
  // restores its old shadow; C484 restores the previous pair only
  // after saving the live return maps. These outer shadow/register
  // bytes can equal the driver segment without a live driver frame.
  // Do not exempt any inner saved map or an unverified outer frame.
  bool outerVerified=false;
  for(unsigned a=sp;a<0xB217U;++a) {
    if(read(0x3F4000U+a)!=owner) continue;
    if(a!=0xB210U && a!=0xB211U && a!=0xB212U && a!=0xB214U)
      return "DRIVER_STACK_MAP";
    if(!outerVerified) {
      if(read(0x3FF216U)!=0) return "DRIVER_STACK_MAP";
      // Exact kernel already verified by the transaction caller.
      // EXOS copies C3AA..C3E4 to B217..B251 at boot.
      for(unsigned i=0;i<0x3BU;++i)
        if(read(0x3FF217U+i)!=read(0x3AAU+i))
          return "DRIVER_STACK_MAP";
      outerVerified=true;
    }
  }
  return 0;
}
template<class Read> inline bool unitSelectionQuiescent(Read read,uint32_t p,const uint8_t* pages,uint16_t sp)
{
  return unitSelectionRefusal(read,p,pages,sp)==0;
}
// Exact existing Enterprise keyboard mapping; normal emulated key input,
// not an EXOS call hook or guest RAM/code injection.
struct Key { uint8_t code; bool shift; };
static const Key command[] = {
  {52,false},{74,false},{14,false},{11,false},{70,false},{30,true},
  {12,false},{72,false},{52,false},{21,false},{53,false},{3,false},
  {2,false},{64,false},{68,false},{21,false},{5,false},{20,false},
  {30,true},{62,false}
};
static const size_t commandSize=sizeof(command)/sizeof(command[0]);
// LOAD "TAPE:CBM.EXT"; same native keyboard mechanism.
static const Key tapeCommand[] = {
  {52,false},{74,false},{14,false},{11,false},{70,false},{30,true},
  {20,false},{14,false},{76,false},{21,false},{53,false},{3,false},
  {2,false},{64,false},{68,false},{21,false},{5,false},{20,false},
  {30,true},{62,false}
};
static const uint64_t tapeTimeoutUS=45000000U;
static const uint64_t keyUS=60000U;
static const uint64_t settleUS=200000U;
static const uint64_t timeoutUS=8000000U;
} // namespace
#endif
