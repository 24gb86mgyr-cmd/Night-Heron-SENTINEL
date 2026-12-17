// Host test for the bounded backpressure writer (nh::TxCore).
// Builds without Arduino, like the other native tests.
#include "../firmware/CentinelV8/src/TxGuard.h"
#include <cassert>
#include <cstdio>
#include <vector>
#include <functional>

namespace {

struct FakeClock {
 uint32_t t=0;
 uint32_t now(){return t;}
 void idle(){t+=1;} // 1ms per idle step
};

// Configurable sink: connected flag + a room() policy + capture of bytes written.
struct MockSink {
 bool conn=true;
 std::function<int()> room;            // free send-buffer space this call
 std::vector<unsigned char> out;
 bool connected(){return conn;}
 int availableForWrite(){return room();}
 size_t write(const unsigned char* b,size_t n){for(size_t i=0;i<n;i++)out.push_back(b[i]);return n;}
};

const unsigned char MSG[]="@C5 END deadbeef\n"; // representative framed response tail
const size_t MSGLEN=sizeof(MSG)-1;

} // namespace

int main(){
 // 1. Alive reader, generous window: everything is written, peer stays alive.
 {
  FakeClock clk; MockSink s; s.room=[]{return 4096;};
  nh::TxCore<MockSink,FakeClock> core(s,clk,400);
  size_t sent=core.send(MSG,MSGLEN);
  assert(sent==MSGLEN); assert(!core.dead); assert(s.out.size()==MSGLEN);
 }

 // 2. Dead/half-open reader, window stuck closed: bounded give-up, peer marked dead.
 {
  FakeClock clk; MockSink s; s.room=[]{return 0;};
  nh::TxCore<MockSink,FakeClock> core(s,clk,50);
  size_t sent=core.send(MSG,MSGLEN);
  assert(sent==0); assert(core.dead);
  assert(clk.t>=50 && clk.t<=52);        // waited ~budget, not forever
 }

 // 3. Window opens after a brief closed period: write completes, not killed.
 {
  FakeClock clk; MockSink s;
  s.room=[&]{return clk.t>=20?4096:0;};   // closed for 20ms, then open
  nh::TxCore<MockSink,FakeClock> core(s,clk,100);
  size_t sent=core.send(MSG,MSGLEN);
  assert(sent==MSGLEN); assert(!core.dead); assert(s.out.size()==MSGLEN);
 }

 // 4. Slow-but-alive drip (1 byte of room at a time): all delivered, budget resets on progress.
 {
  FakeClock clk; MockSink s; s.room=[]{return 1;};
  nh::TxCore<MockSink,FakeClock> core(s,clk,5); // tiny budget, yet progress keeps it alive
  size_t sent=core.send(MSG,MSGLEN);
  assert(sent==MSGLEN); assert(!core.dead); assert(s.out.size()==MSGLEN);
 }

 // 5. Reader disconnects mid-stream: stop writing, mark dead, report bytes actually sent.
 {
  FakeClock clk; MockSink s; int calls=0;
  s.room=[&]{ if(++calls>3){s.conn=false;} return 4; };
  nh::TxCore<MockSink,FakeClock> core(s,clk,400);
  size_t sent=core.send(MSG,MSGLEN);
  assert(core.dead); assert(sent<MSGLEN); assert(sent==s.out.size());
 }

 puts("PASS txguard: generous, stuck-dead, delayed-open, slow-drip, mid-stream-drop");
 return 0;
}
