#!/usr/bin/env python3
"""Create private local build configuration and pairing key. No upload."""
import getpass, ipaddress, json, os, pathlib, secrets
root=pathlib.Path(__file__).resolve().parents[1]
dest=root/"firmware/CentinelV8/LocalConfig.h"
keyfile=pathlib.Path.home()/".config/night-heron/centinel.key"
if dest.exists(): raise SystemExit("LocalConfig.h already exists; preserve or move it first.")
ssid=input("Wi-Fi SSID: ").strip()
password=getpass.getpass("Wi-Fi password: ")
if not 1<=len(ssid.encode())<=32 or not 8<=len(password.encode())<=63: raise SystemExit("Invalid WPA passphrase or SSID length")
if any(not 32<=ord(c)<=126 for c in ssid+password): raise SystemExit("Use ASCII Wi-Fi configuration for this candidate")
nexus=str(ipaddress.IPv4Address(input("NEXUS IPv4 [10.0.0.67]: ").strip() or "10.0.0.67"))
phosphor=str(ipaddress.IPv4Address(input("PHOSPHOR IPv4 [optional; blank disables direct TCP]: ").strip() or "0.0.0.0"))
keyfile.parent.mkdir(parents=True,exist_ok=True,mode=0o700)
if keyfile.exists():
    key=keyfile.read_text().strip()
    if len(key)!=64 or any(c not in "0123456789abcdef" for c in key): raise SystemExit("Invalid existing key")
    keyfile.chmod(0o600)
else:
    key=secrets.token_hex(32)
    with os.fdopen(os.open(keyfile,os.O_WRONLY|os.O_CREAT|os.O_EXCL,0o600),"w") as f: f.write(key+"\n")
values={"NH_WIFI_SSID":ssid,"NH_WIFI_PASSWORD":password,"NH_NEXUS_IP":nexus,"NH_PHOSPHOR_IP":phosphor,"NH_TELEMETRY_KEY":key}
with os.fdopen(os.open(dest,os.O_WRONLY|os.O_CREAT|os.O_EXCL,0o600),"w") as f:
    f.write("#pragma once\n"+''.join("#define "+k+" "+json.dumps(v)+"\n" for k,v in values.items()))
print("Local configuration created. Pairing key:",keyfile)
print("Compile with the previously verified board/flash/partition settings. Do not publish configured binaries.")
