#ifndef EP128EMU_BASIC_LISTING_FILENAME_HPP
#define EP128EMU_BASIC_LISTING_FILENAME_HPP

#include "system.hpp"
#include <cerrno>
#include <cstdio>
#include <string>

namespace Ep128Emu {

// A name hint, NOT a test that the printer stream originated from LLIST.
inline std::string basicListingStem(const std::string& bytes)
{
  const size_t end = bytes.find_first_of("\r\n");
  if (end == std::string::npos || end > 256)
    return "";
  size_t p = 0;
  while (p < end && bytes[p] == ' ') ++p;
  const size_t digit = p;
  while (p < end && bytes[p] >= '0' && bytes[p] <= '9') ++p;
  if (p == digit || p >= end || bytes[p] != ' ') return "";
  while (p < end && bytes[p] == ' ') ++p;
  if (p+7 >= end) return "";
  const char *word = "PROGRAM";
  for (size_t i=0; i<7; ++i) {
    char c=bytes[p+i];
    if(c>='a'&&c<='z') c=char(c-'a'+'A');
    if(c!=word[i]) return "";
  }
  p+=7;
  while(p<end && bytes[p]==' ') ++p;
  if(p>=end || bytes[p++]!='"') return "";
  const size_t q=bytes.find('"',p);
  if(q==std::string::npos || q>=end || q==p || q-p>28) return "";
  for(size_t i=q+1;i<end;++i) if(bytes[i]!=' ') return "";
  std::string name=bytes.substr(p,q-p);
  const size_t sep=name.find_last_of("/\\:");
  if(sep!=std::string::npos) name.erase(0,sep+1);
  const size_t dot=name.find_last_of('.');
  if(dot!=std::string::npos) name.erase(dot);
  if(name.empty() || name=="." || name=="..") return "";
  for(char& c:name) {
    if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'))
      c='_';
  }
  std::string upper=name;
  for(char& c:upper) if(c>='a'&&c<='z') c=char(c-'a'+'A');
  if(upper=="CON"||upper=="PRN"||upper=="AUX"||upper=="NUL"||
      (upper.size()==4 && (upper.compare(0,3,"COM")==0||upper.compare(0,3,"LPT")==0) &&
       upper[3]>='0'&&upper[3]<='9'))
    name="_"+name;
  return name;
}

// directory is the trusted host FILE: working directory, already normalized
// by VirtualMachine. Never let a guest PROGRAM string choose a directory.
inline std::FILE* createBasicListingFile(const std::string& directory,
                                          const std::string& bytes,
                                          std::string& path)
{
  std::string stem=basicListingStem(bytes);
  const bool unnamed=stem.empty();
  if(unnamed) stem="BASIC";
  for(unsigned n=(unnamed?1U:0U);n<=9999U;++n) {
    char suffix[16]="";
    if(n) std::snprintf(suffix,sizeof(suffix),"-%03u",n);
    path=directory+stem+suffix+".txt";
    std::FILE* f=fileOpen(path.c_str(),"wbx");
    if(f) return f;
    if(errno!=EEXIST) return 0;
  }
  errno=EEXIST;
  return 0;
}
}
#endif
