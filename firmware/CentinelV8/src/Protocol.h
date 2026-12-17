#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
namespace nh {
// LINE_CAP, not LINE_MAX: POSIX <limits.h> (pulled in transitively once the BLE
// library is in the build) defines a LINE_MAX macro that would expand this.
constexpr size_t LINE_CAP=127;
inline bool lowerHex(const char* s,size_t n){if(strlen(s)!=n)return false;for(size_t i=0;i<n;i++)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;return true;}
inline bool same(const char* a,const char* b,size_t n){unsigned d=0;for(size_t i=0;i<n;i++)d|=(unsigned char)a[i]^(unsigned char)b[i];return d==0;}
inline bool idOK(const char* s){size_t n=strlen(s);if(!n||n>32)return false;for(size_t i=0;i<n;i++){char c=s[i];if(!((c>='0'&&c<='9')||(c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='-'||c=='_'))return false;}return true;}
struct Request{char id[33]{};const char* command=nullptr;bool framed=false;};
inline bool parse(char* line,Request& r){r=Request{};if(!*line)return false;for(const char* p=line;*p;p++)if(*p<32||*p>126)return false;
 if(!strncmp(line,"@C5 ",4)){char* id=line+4;char* end=strchr(id,' ');if(!end)return false;*end=0;if(!idOK(id)||!end[1])return false;strcpy(r.id,id);r.command=end+1;r.framed=true;}
 else {if(*line=='@')return false;r.command=line;}return true;}
struct Line{char buf[LINE_CAP+1]{};size_t n=0;bool invalid=false,cr=false;
 void reset(){n=0;invalid=cr=false;buf[0]=0;}
 int feed(uint8_t c){if(c=='\n'){buf[n]=0;return invalid?-1:1;}if(c=='\r'&&!cr){cr=true;return 0;}if(cr||c<32||c>126||n>=LINE_CAP)invalid=true;else if(!invalid)buf[n++]=char(c);return 0;}
};
inline bool elapsed(uint32_t now,uint32_t then,uint32_t interval){return uint32_t(now-then)>=interval;}
}
