#!/usr/bin/env python3
"""Signed, bounded telemetry receiver. No command execution or remote control."""
import argparse, hashlib, hmac, ipaddress, json, re, secrets, socket, sqlite3, time
HEX32=re.compile(r"[0-9a-f]{32}\Z")
HEX64=re.compile(r"[0-9a-f]{64}\Z")
def sign(key,body):
    return hmac.new(key,body.encode("ascii"),hashlib.sha256).hexdigest()
class Receiver:
    def __init__(self,key,challenge=None):
        self.key=key
        self.challenge=challenge or secrets.token_hex(16)
        self.last={}
        self.current=None
    def accept(self,wire):
        if len(wire)>300: return None,None
        try:
            body,tag=wire.decode("ascii").rsplit("|",1)
            if not HEX64.fullmatch(tag) or not hmac.compare_digest(tag,sign(self.key,body)): return None,None
            kind,boot,seq,challenge,uptime,heap,minimum,rssi,reset=body.split("|")
            if kind!="NH8T" or not HEX32.fullmatch(boot) or not HEX32.fullmatch(challenge): return None,None
            values=(seq,uptime,heap,minimum,rssi,reset)
            if any(not re.fullmatch(r"-?[0-9]{1,10}",v) for v in values): return None,None
            seq,uptime,heap,minimum,rssi,reset=map(int,values)
            if not (0<seq<=2**32-1 and 0<=uptime<=2**32-1 and 0<=minimum<=heap<=2**32-1 and -127<=rssi<=0 and 0<=reset<=255): return None,None
        except (ValueError,UnicodeError): return None,None
        ack=f"NH8A|{boot}|{seq}|{self.challenge}"
        reply=(ack+"|"+sign(self.key,ack)).encode("ascii")
        if challenge!=self.challenge or seq<=self.last.get(boot,0): return reply,None
        if boot!=self.current:
            if boot in self.last or len(self.last)>=256: return None,None
            self.current=boot
        self.last[boot]=seq
        return reply,dict(node="CENTINEL",protocol=1,boot=boot,sequence=seq,uptime_s=uptime,heap_free=heap,heap_min=minimum,rssi_dbm=rssi,reset_reason=reset,received_at=time.time())
def main():
    p=argparse.ArgumentParser()
    p.add_argument("--bind",required=True);p.add_argument("--peer",required=True)
    p.add_argument("--key",required=True);p.add_argument("--db",required=True)
    a=p.parse_args()
    addr=str(ipaddress.IPv4Address(a.bind));peer=str(ipaddress.IPv4Address(a.peer))
    if addr=="0.0.0.0" or peer=="0.0.0.0": p.error("Explicit LAN IPv4 addresses required")
    with open(a.key,"rb") as f: key=f.read().strip()
    if not HEX64.fullmatch(key.decode("ascii")) or key==b"0"*64: p.error("Invalid key")
    receiver=Receiver(key)
    with sqlite3.connect(a.db) as db, socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as sock:
        db.execute("PRAGMA journal_mode=WAL")
        db.execute("CREATE TABLE IF NOT EXISTS telemetry (boot TEXT, seq INTEGER, received REAL, sample TEXT, PRIMARY KEY(boot,seq))")
        db.commit();sock.bind((addr,5515));print("NEXUS receiver ready",flush=True)
        while True:
            wire,source=sock.recvfrom(301)
            if source!=(peer,5516): continue
            ack,sample=receiver.accept(wire)
            if ack: sock.sendto(ack,source)
            if sample:
                db.execute("INSERT OR IGNORE INTO telemetry VALUES(?,?,?,?)",(sample["boot"],sample["sequence"],sample["received_at"],json.dumps(sample)))
                db.execute("DELETE FROM telemetry WHERE received < ?",(time.time()-30*86400,))
                db.commit()
                print(json.dumps(sample),flush=True)
if __name__=="__main__": main()
