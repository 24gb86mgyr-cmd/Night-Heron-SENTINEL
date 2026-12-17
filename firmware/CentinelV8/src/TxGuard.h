#pragma once
#include <stddef.h>
#include <stdint.h>
// Bounded, backpressure-aware TCP writer for the CENTINEL v8 serve() loop.
//
// Why this exists: the serve() loop is single-threaded. A plain WiFiClient
// write() blocks until the lwIP send buffer drains or the socket's (long,
// default) timeout expires. If the peer goes half-open mid-transaction (a
// Cardputer brownout, USB or Wi-Fi drop) the buffer never drains, so a single
// response write can freeze the whole loop for tens of seconds -- NEXUS
// telemetry, BLE refresh and the serial CLI all stall with it. That is a
// candidate mechanism for the historical intermittent session stall.
//
// TxCore never issues a write larger than the currently free send-buffer space,
// so no single write can block; when the window is closed it waits only up to a
// fixed budget, then marks the peer dead and discards the rest. The caller
// closes a dead peer, freeing the single connection slot. The budget resets on
// any forward progress, so a genuinely slow-but-alive reader is not killed.
//
// The core is template / Arduino-free so the backpressure logic is host-tested
// (tests/txguard.cpp). The Arduino Print wrapper is compiled only on target.
namespace nh {

// Sink  : bool connected(); int availableForWrite(); size_t write(const uint8_t*, size_t);
// Clock : uint32_t now(); void idle();   // idle() yields ~1ms on target / advances the fake clock in tests
template<class Sink, class Clock>
struct TxCore {
 Sink& sink; Clock& clk; uint32_t budgetMs; bool dead=false;
 TxCore(Sink& s, Clock& c, uint32_t budget): sink(s), clk(c), budgetMs(budget) {}
 size_t send(const uint8_t* buf, size_t len){
  size_t sent=0; bool waiting=false; uint32_t waitStart=0;
  while(sent<len){
   if(!sink.connected()){dead=true;break;}
   int room=sink.availableForWrite();
   if(room<=0){
    if(!waiting){waiting=true;waitStart=clk.now();}
    else if(uint32_t(clk.now()-waitStart)>=budgetMs){dead=true;break;}
    clk.idle();continue;
   }
   size_t chunk=(size_t(room)<(len-sent))?size_t(room):(len-sent);
   size_t w=sink.write(buf+sent,chunk);
   if(w==0){ // room reported but no progress: bound this too
    if(!waiting){waiting=true;waitStart=clk.now();}
    else if(uint32_t(clk.now()-waitStart)>=budgetMs){dead=true;break;}
    clk.idle();continue;
   }
   waiting=false; sent+=w;
  }
  return sent;
 }
};

} // namespace nh

#if defined(ARDUINO)
#include <Arduino.h>
#include <WiFi.h>
#include <lwip/sockets.h>
namespace nh {

struct WiFiSink {
 WiFiClient& c;
 bool connected(){return c.connected();}
 int availableForWrite(){return c.availableForWrite();}
 size_t write(const uint8_t* b,size_t n){return c.write(b,n);}
};
struct ArduinoClock { uint32_t now(){return millis();} void idle(){delay(1);} };

class TxGuard : public Print {
 WiFiSink sink_;
 ArduinoClock clk_;
 TxCore<WiFiSink,ArduinoClock> core_;
 public:
 using Print::write;
 explicit TxGuard(WiFiClient& c, uint32_t budgetMs=400): sink_{c}, core_(sink_,clk_,budgetMs) {}
 bool dead() const { return core_.dead; }
 size_t write(uint8_t b) override { return core_.send(&b,1); }
 size_t write(const uint8_t* b,size_t n) override { return core_.send(b,n); }
};

// Enable TCP keepalive on an accepted peer so lwIP tears down a half-open
// connection (Cardputer brownout / Wi-Fi loss) within a few seconds even if the
// loop is busy elsewhere, freeing the single WiFiServer(2323,1) slot. Harmless
// no-op if the option set is unsupported.
inline void keepalive(WiFiClient& c){
 int fd=c.fd(); if(fd<0) return;
 int on=1;    setsockopt(fd,SOL_SOCKET,SO_KEEPALIVE,&on,sizeof on);
 int idle=5;  setsockopt(fd,IPPROTO_TCP,TCP_KEEPIDLE,&idle,sizeof idle);
 int intvl=2; setsockopt(fd,IPPROTO_TCP,TCP_KEEPINTVL,&intvl,sizeof intvl);
 int cnt=2;   setsockopt(fd,IPPROTO_TCP,TCP_KEEPCNT,&cnt,sizeof cnt);
}

} // namespace nh
#endif
