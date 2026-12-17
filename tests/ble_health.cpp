#include "../firmware/CentinelV8/src/BleHealth.h"
#include <cassert>
#include <cstdio>
#include <cstring>
int main(){
 uint8_t out[8];char hex[17];
 // v7.1.1 observed record: schema 1, flags 0x05, seq 5, uptime 125 s.
 nh::packHealth(1,0x05,5,125,out);nh::hexlify(out,8,hex);
 assert(!strcmp(hex,"010505007d000000"));
 // Little-endian sequence and uptime.
 nh::packHealth(1,0,0x1234,0x89abcdefu,out);
 assert(out[2]==0x34&&out[3]==0x12&&out[4]==0xef&&out[5]==0xcd&&out[6]==0xab&&out[7]==0x89);
 // Flag mapping (bit0 wifi, bit1 psram, bit2 heap<64KiB).
 assert(nh::healthFlags(true,false,1000)==0x05);   // wifi + heaplow
 assert(nh::healthFlags(true,false,200000)==0x01); // wifi only
 assert(nh::healthFlags(true,true,200000)==0x03);  // wifi + psram
 assert(nh::healthFlags(false,true,200000)==0x02); // psram only
 assert(nh::healthFlags(false,false,0xffffffffu)==0x00);
 puts("PASS ble health packer, LE layout, flag mapping");
}
