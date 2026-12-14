#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <SHA2Builder.h>
#include <HMACBuilder.h>
#include <esp_random.h>
#include <esp_system.h>
#include "Protocol.h"
namespace nh {
class NexusLink{
 WiFiUDP udp;IPAddress host;bool bound=false,configured=false,seen=false,started=false;
 uint32_t seq=0,ackedSeq=0,lastSend=0,lastAck=0,lastBind=0;
 char boot[33]{},challenge[33]="00000000000000000000000000000000";
 const char* key="";
 static void hex(const uint8_t* b,size_t n,char* out){const char* h="0123456789abcdef";for(size_t i=0;i<n;i++){out[i*2]=h[b[i]>>4];out[i*2+1]=h[b[i]&15];}out[n*2]=0;}
 void sign(const char* msg,char* out){SHA256Builder sha;HMACBuilder mac(&sha);mac.setKey(reinterpret_cast<const uint8_t*>(key),strlen(key));mac.begin();mac.add(reinterpret_cast<const uint8_t*>(msg),strlen(msg));mac.calculate();uint8_t digest[32];mac.getBytes(digest);hex(digest,32,out);}
 void receive(uint32_t now){int len=udp.parsePacket();if(len<=0)return;
 if(len>255||udp.remoteIP()!=host||udp.remotePort()!=5515){udp.clear();return;}
 char msg[256];int n=udp.read(msg,len);udp.clear();if(n!=len)return;msg[n]=0;if(strlen(msg)!=size_t(n))return;
 char* split=strrchr(msg,'|');if(!split)return;*split++=0;char expected[65];sign(msg,expected);if(!lowerHex(split,64)||!same(split,expected,64))return;
 char prefix[90];snprintf(prefix,sizeof prefix,"NH8A|%s|%lu|",boot,(unsigned long)seq);size_t p=strlen(prefix);if(strncmp(msg,prefix,p)||!lowerHex(msg+p,32)||ackedSeq==seq)return;
 memcpy(challenge,msg+p,33);lastAck=now;seen=true;ackedSeq=seq;
 }
 public:
 bool configure(const char* ip,const char* secret){key=secret;configured=host.fromString(ip)&&lowerHex(secret,64)&&strcmp(secret,"0000000000000000000000000000000000000000000000000000000000000000");return configured;}
 bool online(uint32_t now)const{return seen&&!elapsed(now,lastAck,45000);}
 const char* state(uint32_t now)const{return !configured?"UNCONFIGURED":online(now)?"AUTHENTICATED":seen?"STALE":"WAITING";}
 void tick(uint32_t now,bool wifi){
  if(!configured)return;
  if(!wifi){if(bound){udp.stop();bound=false;}seen=false;return;}
  if(!bound){if(lastBind&&!elapsed(now,lastBind,5000))return;lastBind=now;bound=udp.begin(5516);if(!bound)return;}
  if(!started||seq==0xffffffffu){uint8_t b[16];esp_fill_random(b,sizeof b);hex(b,sizeof b,boot);started=true;lastSend=now-15000;seq=ackedSeq=0;seen=false;strcpy(challenge,"00000000000000000000000000000000");}
  receive(now);
  if(!elapsed(now,lastSend,15000))return;lastSend=now;
  ++seq;char body[220],tag[65],wire[300];
  snprintf(body,sizeof body,"NH8T|%s|%lu|%s|%lu|%lu|%lu|%d|%d",boot,(unsigned long)seq,challenge,(unsigned long)(now/1000),(unsigned long)ESP.getFreeHeap(),(unsigned long)ESP.getMinFreeHeap(),int(WiFi.RSSI()),int(esp_reset_reason()));
  sign(body,tag);snprintf(wire,sizeof wire,"%s|%s",body,tag);
  if(udp.beginPacket(host,5515)){udp.write(reinterpret_cast<const uint8_t*>(wire),strlen(wire));udp.endPacket();}
 }
};
}
