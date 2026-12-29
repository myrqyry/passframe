import gi,os,time,subprocess,json,hashlib,re,stat
from pathlib import Path
gi.require_version("Gst","1.0")
gi.require_version("GstAllocators","1.0")
from gi.repository import Gio,GLib,Gst,GstAllocators
Gst.init(None)
d=Path(os.environ["PROBE_DIR"]).resolve()
assert d.name.startswith("mutter-qualification.") and Path(os.environ["XDG_RUNTIME_DIR"])==d/"runtime"
assert os.environ["HOME"]==str(d/"home") and not os.environ.get("DISPLAY")
assert os.environ["WAYLAND_DISPLAY"]=="appbridge-mutter"
assert (d/"runtime").stat().st_mode&0o077==0
mode=os.environ.get("APPBRIDGE_MUTTER_MODE")
native=mode in ("dmabuf","obs","obs-static")
obs_mode=mode in ("obs","obs-static")
receiver_rc=None
receiver=None
bus=Gio.bus_get_sync(Gio.BusType.SESSION,None)
dest="org.gnome.Mutter.ScreenCast";base="/org/gnome/Mutter/ScreenCast"
def call(path,iface,method,value=None,service=dest):
 return bus.call_sync(service,path,iface,method,value,None,Gio.DBusCallFlags.NONE,5000,None).unpack()
def monitors():
 x=call("/org/gnome/Mutter/DisplayConfig","org.gnome.Mutter.DisplayConfig","GetCurrentState",service="org.gnome.Mutter.DisplayConfig")
 return {m[0][0]:{"id":m[0],"modes":m[1]} for m in x[1]}
def spin():
 while GLib.MainContext.default().pending():GLib.MainContext.default().iteration(False)
before=monitors();print("BEFORE",list(before),flush=True)
assert len(before)==1 and "Meta-0" in before
before_serials={str(n.get("info",{}).get("props",{}).get("object.serial")) for n in json.loads(subprocess.check_output(["pw-dump"],timeout=5))}
session,=call(base,dest,"CreateSession",GLib.Variant("(a{sv})",({},)))
pipeline=None;p=None
try:
 stream,=call(session,dest+".Session","RecordVirtual",GLib.Variant("(a{sv})",({"cursor-mode":GLib.Variant("u",0)},)))
 node=[]
 def signal(*args):node.append(args[5].unpack()[0])
 bus.signal_subscribe(dest,dest+".Stream","PipeWireStreamAdded",stream,None,Gio.DBusSignalFlags.NONE,signal)
 call(session,dest+".Session","Start")
 deadline=time.monotonic()+8
 while not node and time.monotonic()<deadline:spin();time.sleep(.02)
 assert len(node)==1,node
 print("NODE",node,flush=True)
 info=subprocess.check_output(["pw-cli","info",str(node[0])],text=True,timeout=5)
 (d/"node.txt").write_text(info);print(info,flush=True)
 props=dict(re.findall(r'^\s*(?:\*\s*)?([\w.-]+) = "([^"]*)"$',info,re.M))
 serial=props["object.serial"]
 assert re.fullmatch(r"[1-9][0-9]*",serial) and serial not in before_serials
 assert props["node.name"]=="gnome-shell" and props["media.name"]=="meta-screen-cast-src" and props["media.class"]=="Stream/Output/Video"
 if native:
  formats=subprocess.check_output(["pw-cli","enum-params",str(node[0]),"EnumFormat"],text=True,timeout=5)
  (d/"formats.txt").write_text(formats)
  mods=[]
  for obj in formats.split("Object: size "):
   if "VideoFormat:BGRx" not in obj or "Video:modifier" not in obj:continue
   for m in re.findall(r"^\s*Long (\d+)\s*$",obj,re.M):
    if m not in mods:mods.append(m)
  assert mods and len(mods)<=32
  with (d/"dmabuf.log").open("wb") as out:
   env=dict(os.environ)
   if obs_mode:
    assert env["HOST_DISPLAY"] and Path(env["HOST_XAUTHORITY"]).is_file()
    env.update(DISPLAY=env["HOST_DISPLAY"],XAUTHORITY=env["HOST_XAUTHORITY"],QT_QPA_PLATFORM="xcb")
   receiver=subprocess.Popen([str(d/"dmabuf-probe"),serial,*mods],stdout=out,stderr=subprocess.STDOUT,env=env)
 else:
  pipeline=Gst.parse_launch(f"pipewiresrc target-object={serial} ! video/x-raw,format=BGRx,width=1280,height=720,framerate=0/1 ! appsink name=sink sync=false max-buffers=2 drop=true")
  sink=pipeline.get_by_name("sink")
  pipeline.set_state(Gst.State.PLAYING)
 deadline=time.monotonic()+8
 while time.monotonic()<deadline:
  spin();after=monitors();new=set(after)-set(before)
  if len(new)==1:break
  time.sleep(.1)
 assert len(new)==1 and set(before)<=set(after),(before,after)
 assert all(after[k]==v for k,v in before.items())
 assert any(m[1:4]==(1280,720,60.0) and m[-1].get("is-current") for m in after[next(iter(new))]["modes"])
 name=new.pop()
 print("AFTER",list(after),name,after[name],flush=True)
 (d/"added.json").write_text(json.dumps(after,default=str))
 p=subprocess.Popen(["/usr/bin/python3",str(Path(__file__).with_name("paint.py"))],stdout=(d/"client.log").open("wb"),stderr=subprocess.STDOUT,env=dict(os.environ,GDK_BACKEND="wayland"))
 if native:
  receiver_rc=receiver.wait(timeout=25)
  print("RECEIVER_EXIT",receiver_rc,flush=True)
  print((d/"dmabuf.log").read_text(),flush=True)
 else:
  count=changes=dma=0;previous=None;colors=set()
  deadline=time.monotonic()+12
  while count<100 and time.monotonic()<deadline:
   spin()
   sample=sink.emit("try-pull-sample",500*Gst.MSECOND)
   if sample is None:
    msg=pipeline.get_bus().pop_filtered(Gst.MessageType.ERROR)
    if msg:raise RuntimeError(str(msg.parse_error()))
    if p.poll() is not None:raise RuntimeError("fixture exited")
    continue
   b=sample.get_buffer()
   if count==0:print("CAPS",sample.get_caps().to_string(),flush=True)
   if b.n_memory() and all(GstAllocators.is_dmabuf_memory(b.peek_memory(i)) for i in range(b.n_memory())):dma+=1
   ok,m=b.map(Gst.MapFlags.READ)
   if not ok:raise RuntimeError("Cannot map")
   data=m.data;h=hashlib.sha256(data).digest()
   # BGRx: sample center, allowing display conversion and limited rounding.
   i=(360*1280+640)*4
   if len(data)==1280*720*4:
    pixel=tuple(data[i:i+3])
    for k,rgb in enumerate([(204,26,51),(26,204,51),(51,26,204),(230,204,26)]):
     if max(abs(v-w) for v,w in zip(pixel,rgb[::-1]))<20:colors.add(k)
   b.unmap(m)
   if previous and previous!=h:changes+=1
   previous=h;count+=1
  print("CAPTURE",dict(count=count,changes=changes,dmabuf=dma,fixture_colors=sorted(colors)),flush=True)
  assert count>=60 and changes>=30 and len(colors)==4
finally:
 if receiver is not None and receiver.poll() is None:
  receiver.terminate();receiver.wait(timeout=5)
 if p is not None:
  if p.poll() is None:p.terminate()
  p.wait(timeout=5)
 if pipeline is not None:pipeline.set_state(Gst.State.NULL)
 try:call(session,dest+".Session","Stop")
 except GLib.Error as e:print("STOP",e,flush=True)
deadline=time.monotonic()+6
while time.monotonic()<deadline:
 spin();retired=monitors()
 if set(retired)==set(before):break
 time.sleep(.1)
assert retired==before,retired
print("RETIRED",list(retired),flush=True)
if mode=="obs-static":
 log=(d/"dmabuf.log").read_text()
 result=re.search(r"^OBS_IMPORT_RESULT published=(\d+) dropped=(\d+) colors=(\d+) changes=(\d+) raw=(\d+)$",log,re.M)
 assert receiver_rc==1 and result and int(result[1])>0 and int(result[3])==1 and int(result[4])==0,(receiver_rc,result)
 assert "invalid=0 negotiated=1 failed=1" in log
 assert "DMABUF_RETIRED negotiated=0" in log
 print("MUTTER_STATIC_REJECTED",flush=True)
else:
 assert not native or receiver_rc==0,receiver_rc
 print("MUTTER_VIRTUAL_PASS",flush=True)
