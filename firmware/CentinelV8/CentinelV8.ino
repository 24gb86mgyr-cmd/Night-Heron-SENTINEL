#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include <esp_system.h>
#include <esp_wifi.h>
#if __has_include("LocalConfig.h")
#include "LocalConfig.h"
#else
#include "Config.example.h"
#endif
#ifndef NH_WEXP_IP
#define NH_WEXP_IP "0.0.0.0"
#endif
#ifndef NH_NEXUS_ENABLED
#define NH_NEXUS_ENABLED 1
#endif
#include "src/Protocol.h"
#include "src/NexusLink.h"
#include "src/BleHealth.h"
#include "src/TxGuard.h"
static constexpr char VERSION[]="v8.0.2-r093-core-candidate";
static nh::NexusLink nexus;
static nh::BleHealth ble;
static WiFiServer server(2323,1);
static WiFiClient peer;
static nh::Line tcpLine,usbLine;
static IPAddress nexusIP,phosphorIP,wexpIP;
static bool listening=false,configured=false,phosphorAllowed=false,wexpAllowed=false,nexusAllowed=false,nexusConfigured=false,bleStarted=false;
static uint32_t lastPeer=0,acceptedAt=0,lastReconnect=0,served=0;
static const char* nexusState(){return nexusConfigured?nexus.state(millis()):NH_NEXUS_ENABLED?"UNCONFIGURED":"DISABLED";}
static const char* band(){int c=WiFi.channel();return c>=1&&c<=14?"2.4 GHz":c>14?"5 GHz":"UNKNOWN";}
static void info(Print& out){out.printf("Chip: ESP32-C5\nFirmware: %s\nIP: %s\nRSSI: %d\nFree heap: %lu\n",VERSION,WiFi.localIP().toString().c_str(),int(WiFi.RSSI()),(unsigned long)ESP.getFreeHeap());}
static void status(Print& out){bool up=WiFi.status()==WL_CONNECTED;out.printf("Wi-Fi: %s\n",up?"CONNECTED":"DISCONNECTED");if(up)out.printf("SSID: %s\nRSSI: %d\nChannel: %d\nBand: %s\n",WiFi.SSID().c_str(),int(WiFi.RSSI()),int(WiFi.channel()),band());out.printf("TCP: 2323\nNEXUS: %s\n",nexusState());}
static const char HELP[]="PING INFO STATUS SYSTEM VERSION CAPS UPTIME MEMORY TIME NETINFO CHANNEL MYAP NEXUS STATUS BLE STATUS BRIDGE STATUS BASELINE STATUS ENOW STATUS TARGET SHOW HELP ALL MENU README ABOUT ETHICS ALIASES DICT";
static bool dispatch(const char* cmd,Print& out){
 if(!strcmp(cmd,"PING"))out.println("PONG FROM ESP32-C5");
 else if(!strcmp(cmd,"VERSION"))out.printf("ESP32-C5 BRIDGE VERSION: %s\nTCP: 2323\n",VERSION);
 else if(!strcmp(cmd,"INFO"))info(out);
 else if(!strcmp(cmd,"SYSTEM")){info(out);status(out);out.printf("Reset reason: %d\n",int(esp_reset_reason()));}
 else if(!strcmp(cmd,"STATUS"))status(out);
 else if(!strcmp(cmd,"NEXUS STATUS"))out.printf("NEXUS: %s\nHost: %s\nTelemetry: HMAC-SHA256 UDP/5515\n",nexusState(),nexusIP.toString().c_str());
 else if(!strcmp(cmd,"UPTIME"))out.printf("Uptime (s): %lu\n",(unsigned long)(millis()/1000));
 else if(!strcmp(cmd,"MEMORY"))out.printf("Free heap: %lu\nMin free: %lu\nMax alloc: %lu\nPSRAM: %lu\n",(unsigned long)ESP.getFreeHeap(),(unsigned long)ESP.getMinFreeHeap(),(unsigned long)ESP.getMaxAllocHeap(),(unsigned long)ESP.getPsramSize());
 else if(!strcmp(cmd,"CHANNEL"))out.printf("Channel: %d\nBand: %s\n",int(WiFi.channel()),band());
 else if(!strcmp(cmd,"NETINFO"))out.printf("IP: %s\nGateway: %s\nSubnet: %s\nRSSI: %d\n",WiFi.localIP().toString().c_str(),WiFi.gatewayIP().toString().c_str(),WiFi.subnetMask().toString().c_str(),int(WiFi.RSSI()));
 else if(!strcmp(cmd,"MYAP")){out.printf("Associated AP only (no scan)\nSSID: %s\nChannel: %d\nRSSI: %d\n",WiFi.SSID().c_str(),int(WiFi.channel()),int(WiFi.RSSI()));}
 else if(!strcmp(cmd,"TIME")){time_t t=time(nullptr);if(t<1704067200)out.println("ERR CLOCK NOT SYNCHRONIZED");else out.printf("UTC epoch: %lld\n",(long long)t);}
 else if(!strcmp(cmd,"CAPS")){out.printf("TCP=FRAMED_READ_ONLY\nNEXUS=%s\nWIFI=ASSOCIATION_DIAGNOSTICS\n",nexusState());out.printf("BLE=%s\n",ble.running()?"HEALTH_ADV_NONCONN":"HEALTH_ADV_NONCONN_DOWN");out.println("ZIGBEE=NOT_IMPLEMENTED\nTHREAD=NOT_IMPLEMENTED\nLORA=EXTERNAL_PHOSPHOR\nCAPTURE=NOT_IMPLEMENTED\nSCAN=NOT_IMPLEMENTED");}
 else if(!strcmp(cmd,"BRIDGE STATUS"))out.printf("Bridge: READ_ONLY\nConnections: %lu\nNEXUS: %s\n",(unsigned long)served,nexusState());
 else if(!strcmp(cmd,"BLE STATUS"))ble.status(out);
 else if(!strcmp(cmd,"BASELINE STATUS")||!strcmp(cmd,"ENOW STATUS")||!strcmp(cmd,"TARGET SHOW"))out.println("ERR NOT IMPLEMENTED IN V8 CANDIDATE");
 else if(!strcmp(cmd,"HELP")||!strcmp(cmd,"HELP ALL")||!strcmp(cmd,"MENU")||!strcmp(cmd,"DICT")||!strcmp(cmd,"COMMANDS"))out.println(HELP);
 else if(!strcmp(cmd,"README")||!strcmp(cmd,"ABOUT"))out.println("CENTINEL V8 / NEXUS-aware engineering candidate; reduced command subset. No LoRa hardware on C5.");
 else if(!strcmp(cmd,"ETHICS"))out.println("Authorized equipment only; read-only diagnostics; no remote shell or capture.");
 else if(!strcmp(cmd,"ALIASES"))out.println("No custom aliases in this candidate");
 else if(!strcmp(cmd,"EXIT")||!strcmp(cmd,"QUIT")){out.println("Goodbye");return false;}
 else out.println("ERR UNKNOWN OR UNAVAILABLE COMMAND");
 return true;
}
static bool execute(nh::Line& line,Print& out){nh::Request r;if(!nh::parse(line.buf,r)){out.println("ERR INVALID REQUEST");return true;}if(r.framed)out.printf("@C5 BEGIN %s\n",r.id);bool keep=dispatch(r.command,out);if(r.framed)out.printf("@C5 END %s\n",r.id);return keep&&!r.framed;}
static void closePeer(){peer.stop();tcpLine.reset();}
static void serve(uint32_t now){
 if(!peer.connected()){closePeer();WiFiClient incoming=server.accept();if(!incoming)return;
  if((!nexusAllowed||incoming.remoteIP()!=nexusIP)&&(!phosphorAllowed||incoming.remoteIP()!=phosphorIP)&&(!wexpAllowed||incoming.remoteIP()!=wexpIP)){incoming.stop();return;}
  peer=incoming;peer.setNoDelay(true);nh::keepalive(peer);lastPeer=acceptedAt=now;++served;
  nh::TxGuard banner(peer);banner.printf("ESP32-C5 READY [%s]\n",VERSION);if(banner.dead()){closePeer();return;}}
 if(nh::elapsed(now,lastPeer,5000)||nh::elapsed(now,acceptedAt,30000)){closePeer();return;}
 nh::TxGuard out(peer);
 for(unsigned i=0;i<128&&peer.available();++i){int ch=peer.read();if(ch<0)break;lastPeer=now;int result=tcpLine.feed(uint8_t(ch));if(result){bool keep=result>0?execute(tcpLine,out):false;tcpLine.reset();if(!keep||out.dead()){closePeer();break;}}}
}
void setup(){
 Serial.begin(115200);
 configured=NH_WIFI_SSID[0]&&NH_WIFI_PASSWORD[0];
 nexusAllowed=nexusIP.fromString(NH_NEXUS_IP)&&nexusIP!=IPAddress(0,0,0,0);
 nexusConfigured=NH_NEXUS_ENABLED&&nexusAllowed&&nexus.configure(NH_NEXUS_IP,NH_TELEMETRY_KEY);
 wexpAllowed=wexpIP.fromString(NH_WEXP_IP)&&wexpIP!=IPAddress(0,0,0,0);
 phosphorAllowed=phosphorIP.fromString(NH_PHOSPHOR_IP)&&phosphorIP!=IPAddress(0,0,0,0);
 Serial.printf("CENTINEL %s\nConfiguration: %s\n",VERSION,configured?"READY":"LOCAL CONFIG REQUIRED");
 Serial.printf("Boot free heap: %lu  PSRAM: %lu\n",(unsigned long)ESP.getFreeHeap(),(unsigned long)ESP.getPsramSize());
 if(configured){WiFi.mode(WIFI_STA);WiFi.persistent(false);WiFi.setAutoReconnect(true);WiFi.setHostname("centinel");WiFi.begin(NH_WIFI_SSID,NH_WIFI_PASSWORD);esp_err_t ps=esp_wifi_set_ps(WIFI_PS_NONE);Serial.printf("WIFI_PS_NONE: %s\n",ps==ESP_OK?"OK":esp_err_to_name(ps));lastReconnect=millis();}
}
void loop(){
 uint32_t now=millis();for(unsigned i=0;i<128&&Serial.available();++i){int c=Serial.read();if(c<0)break;int result=usbLine.feed(uint8_t(c));if(result){if(result>0)execute(usbLine,Serial);else Serial.println("ERR LINE LIMIT");usbLine.reset();}}
 bool up=configured&&WiFi.status()==WL_CONNECTED;
 if(up&&!listening){server.begin();listening=bool(server);if(listening){server.setNoDelay(true);configTime(0,0,"pool.ntp.org");Serial.printf("TCP READY %s:2323\n",WiFi.localIP().toString().c_str());}}
 if(!up&&listening){closePeer();server.end();listening=false;}
 if(configured&&!up&&nh::elapsed(now,lastReconnect,30000)){lastReconnect=now;WiFi.reconnect();}
 if(!bleStarted){ble.begin(up,now);bleStarted=true;}
 ble.tick(up,now);
 if(up&&listening)serve(now);if(nexusConfigured)nexus.tick(now,up);delay(2);
}
