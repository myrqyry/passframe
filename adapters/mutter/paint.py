import gi,os
gi.require_version("Gtk","3.0")
from gi.repository import Gtk,Gdk,GLib
screen=Gdk.Screen.get_default()
print("MONITORS",screen.get_n_monitors(),flush=True)
target=-1
for i in range(screen.get_n_monitors()):
 g=screen.get_monitor_geometry(i)
 print("MONITOR",i,g.x,g.y,g.width,g.height,flush=True)
 if (g.width,g.height)==(1280,720):target=i
assert target>=0
w=Gtk.Window()
a=Gtk.DrawingArea();w.add(a)
counter=0
def draw(widget,cr):
 r,g,b=[(.8,.1,.2),(.1,.8,.2),(.2,.1,.8),(.9,.8,.1)][counter%4]
 cr.set_source_rgb(r,g,b);cr.paint()
 return False
def update():
 global counter
 if os.environ.get('APPBRIDGE_MUTTER_MODE')!='obs-static':counter+=1
 a.queue_draw();return True
a.connect("draw",draw)
w.show_all();w.fullscreen_on_monitor(screen,target)
GLib.timeout_add(50,update)
w.connect("destroy",Gtk.main_quit)
Gtk.main()
