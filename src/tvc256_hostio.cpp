// TVC256++ 0.24 read-only host bridge; protocol adapted from the upstream
// Sandor Vass / Zoltan Balogh routines. No guest-controlled host writes.
#include "tvc256_hostio.hpp"
#include "tvcmem.hpp"
#include "vm.hpp"
#include "system.hpp"
#include <algorithm>
#include <cstring>
#include <limits>
#include <sys/stat.h>
#include <fcntl.h>
#ifdef WIN32
#include <windows.h>
#include <io.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif
namespace TVC64 {namespace {
constexpr uint8_t bad=0x93,missing=0x84,denied=0x8a,noPath=0x85;
uint32_t le(const uint8_t*p,unsigned n){uint32_t v=0;for(unsigned i=0;i<n;i++)v|=uint32_t(p[i])<<(8*i);return v;}
void put(std::vector<uint8_t>&b,size_t off,uint32_t v,unsigned n){for(unsigned i=0;i<n;i++)b[off+i]=uint8_t(v>>(8*i));}
std::string lower(std::string s){for(char&c:s)if(c>='A'&&c<='Z')c=char(c+32);return s;}
std::string baseName(const std::string&s){size_t i=s.rfind('/');return i==std::string::npos?s:s.substr(i+1);}
std::string join(const std::string&a,const std::string&b){return a.empty()?b:(a.back()=='/'||a.back()=='\\'?a+b:a+"/"+b);}
#ifdef WIN32
std::wstring wide(const std::string&s){std::vector<wchar_t>b(s.size()+2);Ep128Emu::convertUTF8(b.data(),s.c_str(),b.size());return b.data();}
bool safeWin(const std::string&root,const std::string&rel,bool dir){std::string p=root;size_t i=0;while(i<rel.size()){size_t e=rel.find('/',i);p=join(p,rel.substr(i,e-i));DWORD a=GetFileAttributesW(wide(p).c_str());if(a==INVALID_FILE_ATTRIBUTES||(a&FILE_ATTRIBUTE_REPARSE_POINT))return false;if(e!=std::string::npos&&!(a&FILE_ATTRIBUTE_DIRECTORY))return false;if(e==std::string::npos)return bool(a&FILE_ATTRIBUTE_DIRECTORY)==dir;i=e+1;}return dir;}
#else
// Open each component relative to an already-open directory, never follow a child symlink.
int openDir(const std::string&root,const std::string&rel){int fd=::open(root.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);if(fd<0)return -1;size_t i=0;while(i<rel.size()){size_t e=rel.find('/',i);std::string part=rel.substr(i,e-i);int next=openat(fd,part.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);::close(fd);if(next<0)return -1;fd=next;if(e==std::string::npos)break;i=e+1;}return fd;}
#endif
}
void TVC256HostIO::close(){if(file){std::fclose(file);file=nullptr;}dir.clear();dirOpen=false;dirPos=0;cwd.clear();++epoch_;}
void TVC256HostIO::restoreDirectory(const std::string& s){
  if(s.size()>255||(!s.empty()&&s[0]=='/'))throw Ep128Emu::Exception("invalid TVC256 host directory state");
  size_t i=0;while(i<s.size()){size_t e=s.find('/',i);std::string c=s.substr(i,e-i);if(c.empty()||c=="."||c=="..")throw Ep128Emu::Exception("invalid TVC256 directory component");for(unsigned char x:c)if(x<32||x==127||x=='\\'||x==':')throw Ep128Emu::Exception("invalid TVC256 directory component");if(e==std::string::npos)break;i=e+1;}cwd=s;
}
bool TVC256HostIO::path(const std::string&in,std::string&out)const{
 if(!vm||vm->getWorkingDirectory().empty()||in.size()>255)return false;out=(in.empty()||in[0]!='/')?cwd:std::string();size_t i=0;
 while(i<in.size()){size_t e=in.find('/',i);std::string p=in.substr(i,e-i);if(p.empty()||p=="."){}else if(p==".."){if(out.empty())return false;size_t k=out.rfind('/');out=k==std::string::npos?std::string():out.substr(0,k);}else{for(unsigned char c:p)if(c<32||c==127||c=='\\'||c==':'||c=='*'||c=='?'||c=='\"'||c=='|'||c=='<'||c=='>')return false;if(p.back()=='.'||p.back()==' ')return false;out=join(out,p);}if(e==std::string::npos)break;i=e+1;}return out.size()<=255;
}
bool TVC256HostIO::list(const std::string&rel,std::vector<Entry>&out)const{
 out.clear();if(!vm)return false;const std::string root=vm->getWorkingDirectory();
#ifdef WIN32
 if(!safeWin(root,rel,true))return false;WIN32_FIND_DATAW f;HANDLE h=FindFirstFileW(wide(join(join(root,rel),"*")).c_str(),&f);if(h==INVALID_HANDLE_VALUE)return false;do{std::string name;Ep128Emu::convertToUTF8(name,f.cFileName);if(name=="."||name==".."||name.size()>255||(f.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))continue;bool isDir=bool(f.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY);if(f.nFileSizeHigh&&!isDir)continue;out.push_back({name,isDir?0u:f.nFileSizeLow,uint8_t(isDir?0x10:0x20)});if(out.size()>4096){FindClose(h);return false;}}while(FindNextFileW(h,&f));FindClose(h);
#else
 int fd=openDir(root,rel);if(fd<0)return false;DIR*d=fdopendir(fd);if(!d){::close(fd);return false;}while(auto* e=readdir(d)){std::string name=e->d_name;if(name=="."||name==".."||name.size()>255)continue;struct stat st;if(fstatat(fd,name.c_str(),&st,AT_SYMLINK_NOFOLLOW)!=0||(!S_ISREG(st.st_mode)&&!S_ISDIR(st.st_mode)))continue;if(st.st_size<0||uint64_t(st.st_size)>0xffffffffu)continue;out.push_back({name,S_ISDIR(st.st_mode)?0u:uint32_t(st.st_size),uint8_t(S_ISDIR(st.st_mode)?0x10:0x20)});if(out.size()>4096){closedir(d);return false;}}closedir(d);
#endif
 std::sort(out.begin(),out.end(),[](const Entry&a,const Entry&b){return a.name<b.name;});return true;
}
bool TVC256HostIO::stat(const std::string&rel,Entry&result)const{if(rel.empty()){result={"/",0,0x10};return true;}size_t i=rel.rfind('/');std::vector<Entry> entries;if(!list(i==std::string::npos?std::string():rel.substr(0,i),entries))return false;std::string n=baseName(rel);for(const auto&e:entries)if(e.name==n){result=e;return true;}for(const auto&e:entries)if(lower(e.name)==lower(n)){result=e;return true;}return false;}
std::FILE* TVC256HostIO::open(const std::string&rel)const{
 Entry e;if(!stat(rel,e)||e.attr==0x10)return nullptr;size_t i=rel.rfind('/');std::string parent=i==std::string::npos?std::string():rel.substr(0,i),root=vm->getWorkingDirectory();
#ifdef WIN32
 std::string name=join(parent,e.name);if(!safeWin(root,name,false))return nullptr;HANDLE h=CreateFileW(wide(join(root,name)).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);if(h==INVALID_HANDLE_VALUE)return nullptr;BY_HANDLE_FILE_INFORMATION info;if(!GetFileInformationByHandle(h,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))){CloseHandle(h);return nullptr;}int fd=_open_osfhandle(intptr_t(h),_O_RDONLY|_O_BINARY);if(fd<0){CloseHandle(h);return nullptr;}std::FILE*f=_fdopen(fd,"rb");if(!f)_close(fd);return f;
#else
 int fd=openDir(root,parent);if(fd<0)return nullptr;int f=openat(fd,e.name.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);::close(fd);if(f<0)return nullptr;struct stat st;if(fstat(f,&st)!=0||!S_ISREG(st.st_mode)){::close(f);return nullptr;}std::FILE*p=fdopen(f,"rb");if(!p)::close(f);return p;
#endif
}
uint8_t TVC256HostIO::call(Memory&m,uint8_t cmd,const uint8_t*in,size_t n,std::vector<uint8_t>&out,bool io,size_t cap){
 out.clear();if(!vm||!vm->getIsFileIOEnabled()||vm->getIsPlayingDemo()||vm->getIsRecordingDemo())return denied;
 ++epoch_; auto space=[&](size_t k){if(k>cap)return false;out.resize(k,0);return true;};auto stringAt=[&](size_t k,std::string&s){if(k>=n||in[k]>n-k-1)return false;s.assign(reinterpret_cast<const char*>(in+k+1),in[k]);return s.find('\0')==std::string::npos;};
 std::string name,rel;Entry e;uint32_t len=0;size_t off=io?0:4;
 switch(cmd){
 case 1:{if(n<3||!stringAt(2,name))return missing;if(in[0]&0x3e)return denied;if(file)return 0x92;
   if(name.empty()){std::string chosen;if(vm->openFileInWorkingDirectory(file,chosen,"rb",false)!=0||!file)return missing;std::string basename;Ep128Emu::splitPath(chosen,rel,basename);e={basename,0,0x20};}
   else{if(!path(name,rel)||!stat(rel,e)||e.attr==0x10)return missing;file=open(rel);if(!file)return missing;}
   if(e.name.size()>255||!space(9+e.name.size())){std::fclose(file);file=nullptr;return bad;}if(std::fseek(file,0,SEEK_END)!=0){std::fclose(file);file=nullptr;return missing;}long size=std::ftell(file);std::string f=lower(e.name);fileBase=f.size()>=4&&f.substr(f.size()-4)==".cas"?128:0;if(size<0||uint64_t(size)>0xffffffffu||uint64_t(size)<fileBase||std::fseek(file,long(fileBase),SEEK_SET)!=0){std::fclose(file);file=nullptr;return missing;}fileSize=uint32_t(size)-fileBase;put(out,0,1,4);put(out,4,fileSize,4);out[8]=uint8_t(e.name.size());std::memcpy(out.data()+9,e.name.data(),e.name.size());return 0;}
 case 2:if(n<4||le(in,4)!=1||!file)return missing;std::fclose(file);file=nullptr;return 0;
 case 3:if(n<6||le(in,4)!=1||!file)return missing;len=std::min<uint32_t>(1534,le(in+4,2));if(cap<off+2)return bad;len=std::min<uint32_t>(len,uint32_t(cap-off-2));if(!space(off+2+len))return bad;if(!io)put(out,0,1,4);len=uint32_t(std::fread(out.data()+off+2,1,len,file));put(out,off,len,2);out.resize(off+2+len);return std::ferror(file)?missing:0;
 case 9:{if(n<10||le(in,4)!=1||!file)return missing;len=le(in+4,3);uint32_t d=le(in+7,3),start=(d&0x800000)?(0x68u<<14)+(d&0x7fffff):(0xe8u<<14)+d,end=(d&0x800000)?(0xe8u<<14):(0xf8u<<14);if(start>end||len>end-start||!space(off+3))return bad;if(!io)put(out,0,1,4);uint32_t k=0;for(;k<len;k++){int c=std::fgetc(file);if(c==EOF)break;m.writeRaw(start+k,uint8_t(c));}put(out,off,k,3);return std::ferror(file)?missing:0;}
 case 10:if(n<8||le(in,4)!=1||!file)return missing;len=le(in+4,4);if(len>fileSize||uint64_t(len)+fileBase>uint64_t(std::numeric_limits<long>::max()))return bad;return std::fseek(file,long(len+fileBase),SEEK_SET)==0?0:bad;
 case 5:if(!stringAt(0,name)||!path(name,rel)||!list(rel,dir)||!space(4))return noPath;dirOpen=true;dirPos=0;put(out,0,1,4);return 0;
 case 6:if(n<4||le(in,4)!=1||!dirOpen)return noPath;dirOpen=false;dir.clear();dirPos=0;return 0;
 case 7:if(n<4||le(in,4)!=1||!dirOpen)return noPath;if(!space(off+274))return bad;if(!io)put(out,0,1,4);if(dirPos<dir.size()){e=dir[dirPos++];out[off]=uint8_t(e.name.size());std::memcpy(out.data()+off+1,e.name.data(),e.name.size());out[off+256]=e.attr;put(out,off+257,e.size,4);if(e.name.size()>12){out[off+261]=12;std::memcpy(out.data()+off+262,e.name.data(),12);}}return 0;
 case 11:name="/"+cwd;if(!space(name.size()+2))return bad;out[0]=uint8_t(name.size());std::memcpy(out.data()+1,name.data(),name.size());return 0;
 case 12:{std::vector<Entry> tmp;if(!stringAt(0,name)||!path(name,rel)||!list(rel,tmp))return noPath;cwd=rel;dir.clear();dirOpen=false;return 0;}
 case 16:if(!stringAt(0,name)||!path(name,rel)||!stat(rel,e)||!space(261))return missing;out[0]=uint8_t(e.name.size());std::memcpy(out.data()+1,e.name.data(),e.name.size());put(out,256,e.size,4);out[260]=e.attr;return 0;
 case 17:return 0;
 case 4:case 8:case 13:case 14:case 15:return denied;
 case 18:case 19:return 0xef;
 default:return bad;
 }
}
}
