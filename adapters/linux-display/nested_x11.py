"""Private authenticated rootful XWayland on the independent nested display."""
import os,re,select,stat,struct,subprocess,time
from pathlib import Path
from play_session import stop

def auth_record(cookie):
    if len(cookie)!=16:raise ValueError("Invalid X11 cookie")
    # FamilyWild, empty address/display, one random MIT cookie. This file
    # belongs exclusively to the private nested server, not the desktop.
    return struct.pack(">H",65535)+b"".join(struct.pack(">H",len(b))+b for b in (b"",b"",b"MIT-MAGIC-COOKIE-1",cookie))

def xwayland_command(fd,auth):
    return ["Xwayland","-displayfd",str(fd),"-auth",str(auth),"-nolisten","tcp",
            "-geometry","1280x720","-fullscreen","-noreset"]

def validate_x11(e,d):
    name=e.get("x11_display","")
    auth=Path(e.get("x11_authority",""))
    if not re.fullmatch(r":[0-9]{1,5}",name) or auth!=d/"Xauthority":
        raise ValueError("Invalid nested X11 identity")
    st=auth.lstat()
    if not stat.S_ISREG(st.st_mode) or st.st_uid!=os.geteuid() or st.st_mode&0o077:
        raise ValueError("Unsafe nested X11 authority")

def start_xwayland(wl,d):
    auth=wl.parent/"Xauthority"
    with os.fdopen(os.open(auth,os.O_WRONLY|os.O_CREAT|os.O_EXCL|os.O_NOFOLLOW,0o600),"wb") as f:
        f.write(auth_record(os.urandom(16)))
    env=dict(os.environ,WAYLAND_DISPLAY=str(wl),__EGL_VENDOR_LIBRARY_FILENAMES="/usr/share/glvnd/egl_vendor.d/50_mesa.json")
    for key in ("DISPLAY","WAYLAND_SOCKET","LD_PRELOAD","VK_INSTANCE_LAYERS","VK_ADD_LAYER_PATH","VK_LAYER_PATH"):
        env.pop(key,None)
    r,w=os.pipe()
    p=None
    try:
        with (d/"xwayland.log").open("wb") as out:
            try:
                p=subprocess.Popen(xwayland_command(w,auth),env=env,pass_fds=(w,),stdout=out,stderr=subprocess.STDOUT,start_new_session=True)
            finally:os.close(w)
        if not select.select([r],[],[],8)[0]:raise RuntimeError("Nested XWayland startup timed out")
        n=os.read(r,32).decode().strip()
        name=":"+n
        if not re.fullmatch(r":[0-9]{1,5}",name) or name==os.environ.get("DISPLAY","").split(".")[0]:
            raise RuntimeError("Unsafe nested display identity")
        e=dict(x11_display=name,x11_authority=str(auth))
        validate_x11(e,wl.parent)
        client=dict(os.environ,DISPLAY=name,XAUTHORITY=str(auth))
        info=subprocess.run(["xdpyinfo"],env=client,capture_output=True,text=True,timeout=5)
        if info.returncode or not re.search(r"dimensions:\s+1280x720 pixels",info.stdout):
            raise RuntimeError("Nested X11 display mode did not verify")
        unauthorized=subprocess.run(["xdpyinfo"],env=dict(client,XAUTHORITY="/dev/null"),capture_output=True,timeout=5)
        if unauthorized.returncode==0:raise RuntimeError("Nested X11 authentication did not verify")
        (d/"x11-info.txt").write_text(info.stdout)
        return p,e
    except BaseException:
        stop(p)
        auth.unlink(missing_ok=True)
        raise
    finally:os.close(r)
