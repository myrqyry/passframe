#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
int main(){
 const char *display=getenv("DISPLAY");
 if(!display||strcmp(display,":481")||!getenv("APPBRIDGE_STABLE_EVIDENCE"))return 2;
 auto *d=XOpenDisplay(":481");if(!d)return 3;
 auto ctrl=XKeysymToKeycode(d,XK_Control_L),enter=XKeysymToKeycode(d,XK_Return);
 if(!ctrl||!enter)return 4;
 XTestFakeKeyEvent(d,ctrl,True,0);XTestFakeKeyEvent(d,enter,True,0);XFlush(d);usleep(80000);
 XTestFakeKeyEvent(d,enter,False,0);XTestFakeKeyEvent(d,ctrl,False,0);XSync(d,False);XCloseDisplay(d);
}
