"""Offline NVIDIA Xorg virtual monitor preparation; never changes system files."""
import argparse
import difflib
import hashlib
import re
from pathlib import Path

EDID_DEST = "/etc/X11/appbridge-virtual.edid"

def descriptor(tag, text):
    return bytes([0,0,0,tag,0])+text.encode("ascii").ljust(13,b" ")

def make_edid():
    # EDID 1.4, RGB digital DisplayPort, 8 bits/component, 720p60 CTA timing.
    e=bytearray(128)
    e[:8]=bytes.fromhex("00 ff ff ff ff ff ff 00")
    manufacturer=(1<<10)|(16<<5)|2 # APB
    e[8:10]=manufacturer.to_bytes(2,"big")
    e[10:12]=(1).to_bytes(2,"little")
    e[12:16]=(1).to_bytes(4,"little")
    e[16:25]=bytes([0,36,1,4,0xa5,32,18,120,0x06])
    e[25:35]=bytes.fromhex("ee 91 a3 54 4c 99 26 0f 50 54")
    e[38:54]=bytes([1,1])*8
    # 74.25 MHz, 1280+370 by 720+30, sync 110/40 and 5/5.
    e[54:72]=bytes.fromhex("01 1d 00 72 51 d0 1e 20 6e 28 55 00 40 b4 10 00 00 1e")
    e[72:90]=descriptor(0xfc,"AppBridge\n")
    e[90:108]=descriptor(0xff,"APB-000001\n")
    e[108:126]=bytes([0,0,0,0xfd,0,50,61,30,50,8,1,10,32,32,32,32,32,32])
    e[127]=(-sum(e[:127]))%256
    return bytes(e)

def plan_config(original,screen,physical,target):
    names=[*physical,target]
    if not physical or len(set(names))!=len(names) or any(not re.fullmatch(r"DFP-[0-9]{1,2}",x) for x in names):
        raise ValueError("Require distinct explicit physical and virtual DFP identifiers")
    if re.search(r'^\s*Option\s+"(?:ConnectedMonitor|CustomEDID|UseDisplayDevice)"',original,re.M|re.I):
        raise ValueError("Existing display overrides require manual review")
    sections=list(re.finditer(r'^\s*Section\s+"([^"]+)"[^\n]*\n.*?^\s*EndSection[^\n]*$',original,re.M|re.S|re.I))
    def attr(section,key):
        m=re.findall(r'^\s*'+key+r'\s+"([^"]+)"',section,re.M|re.I)
        return m[0] if len(m)==1 else None
    screens=[m for m in sections if m[1].lower()=="screen" and attr(m[0],"Identifier")==screen]
    if len(screens)!=1:
        raise ValueError("Expected one target Screen section")
    match=screens[0]
    device=attr(match[0],"Device")
    devices=[m for m in sections if m[1].lower()=="device" and attr(m[0],"Identifier")==device]
    if not device or len(devices)!=1 or attr(devices[0][0],"Driver")!="nvidia":
        raise ValueError("Expected a uniquely identified NVIDIA device")
    # Keep startup MetaModes untouched: do not enable the third output at login.
    end=re.search(r'^([ \t]*)EndSection',match[0],re.M|re.I)
    if not end:
        raise ValueError("Missing section terminator")
    at=match.start()+end.start()
    options='    Option "ConnectedMonitor" "'+", ".join(names)+'"\n'
    options+='    Option "CustomEDID" "'+target+':'+EDID_DEST+'"\n'
    return original[:at]+options+original[at:]

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--config",type=Path,required=True)
    p.add_argument("--screen",required=True)
    p.add_argument("--physical",nargs="+",required=True)
    p.add_argument("--target",required=True)
    p.add_argument("--out",type=Path,required=True)
    a=p.parse_args()
    original=a.config.read_bytes()
    candidate=plan_config(original.decode("utf-8"),a.screen,a.physical,a.target).encode()
    # New directory only; never overwrite an existing plan or the input.
    a.out.mkdir(mode=0o700,parents=False,exist_ok=False)
    files={"original.xorg.conf":original,"candidate.xorg.conf":candidate,"appbridge-virtual.edid":make_edid()}
    for name,data in files.items():
        (a.out/name).write_bytes(data)
    (a.out/"SHA256SUMS").write_text("".join(hashlib.sha256(data).hexdigest()+"  "+name+"\n" for name,data in files.items()))
    (a.out/"candidate.diff").write_text("".join(difflib.unified_diff(original.decode().splitlines(True),candidate.decode().splitlines(True),fromfile="original",tofile="candidate")))
    print(a.out.resolve())

if __name__=="__main__":
    main()
