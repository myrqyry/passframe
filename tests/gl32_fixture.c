#include <X11/Xlib.h>
#include <GL/gl.h>
#include <GL/glx.h>
#include <unistd.h>
#include <stdio.h>
int main(void) {
    Display *d=XOpenDisplay(NULL); if(!d) return 1;
    int attributes[]={GLX_RGBA,GLX_DOUBLEBUFFER,GLX_RED_SIZE,8,GLX_GREEN_SIZE,8,GLX_BLUE_SIZE,8,None};
    XVisualInfo *v=glXChooseVisual(d,DefaultScreen(d),attributes);if(!v)return 2;
    Colormap c=XCreateColormap(d,RootWindow(d,v->screen),v->visual,AllocNone);
    XSetWindowAttributes a={.colormap=c,.event_mask=StructureNotifyMask};
    Window w=XCreateWindow(d,RootWindow(d,v->screen),20,20,320,240,0,v->depth,InputOutput,v->visual,CWColormap|CWEventMask,&a);
    XStoreName(d,w,"AppBridge 32-bit test"); XMapWindow(d,w);
    GLXContext ctx=glXCreateContext(d,v,NULL,True);if(!ctx||!glXMakeCurrent(d,w,ctx))return 3;
    printf("GL renderer: %s\n",glGetString(GL_RENDERER));fflush(stdout);
    for(int i=0;i<600;i++) {
        int red=(i/20)%2;
        glClearColor(red?1:0,red?0:1,0,1);glClear(GL_COLOR_BUFFER_BIT);
        glXSwapBuffers(d,w);usleep(10000);
    }
    glXMakeCurrent(d,None,NULL);glXDestroyContext(d,ctx);XDestroyWindow(d,w);XFreeColormap(d,c);XFree(v);XCloseDisplay(d);
    return 0;
}
