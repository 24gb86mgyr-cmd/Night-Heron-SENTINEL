#include "../firmware/CentinelV8/src/Protocol.h"
#include <cassert>
#include <cstdio>
int main(){
 nh::Request r;char a[]="@C5 a1b2c3d4 PING";assert(nh::parse(a,r)&&r.framed&&!strcmp(r.id,"a1b2c3d4")&&!strcmp(r.command,"PING"));
 char b[]="@C5 ! PING";assert(!nh::parse(b,r));char c[]="NEXUS STATUS";assert(nh::parse(c,r)&&!r.framed);
 nh::Line l;for(int i=0;i<128;i++)assert(!l.feed('X'));assert(l.feed('\n')==-1);l.reset();l.feed('P');l.feed('\r');assert(l.feed('\n')==1&&!strcmp(l.buf,"P"));
 l.reset();l.feed('P');l.feed('\r');l.feed('X');assert(l.feed('\n')==-1);
 assert(nh::elapsed(10,0xfffffff0u,26));assert(!nh::elapsed(10,0xfffffff0u,27));assert(nh::lowerHex("00af",4));assert(!nh::lowerHex("00AF",4));
 puts("PASS frame parser, limits, CRLF, hex and timer rollover");
}
