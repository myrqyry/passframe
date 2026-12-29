#include "appbridge/frame.h"
#include "appbridge/sender.h"
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FAIL %s\n",#x);abort();}}while(0)
int main(){
 char dir[]="/tmp/apb-frame.XXXXXX";CHECK(mkdtemp(dir));CHECK(setenv("XDG_RUNTIME_DIR",dir,1)==0);
 CHECK(appbridge_frame_open()<0);
 sockaddr_un a{};a.sun_family=AF_UNIX;std::string path=std::string(dir)+"/appbridge-frame-v1.sock";
 memcpy(a.sun_path,path.c_str(),path.size()+1);
 int receiver=socket(AF_UNIX,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
 CHECK(receiver>=0 && bind(receiver,reinterpret_cast<sockaddr*>(&a),sizeof(a))==0);
 CHECK(appbridge_pcm_open("frame-v1")<0);
 int fd=appbridge_frame_open();CHECK(fd>=0);
 CHECK(!appbridge_frame_send(fd,0,100,200,300));
 CHECK(!appbridge_frame_send(fd,1,200,100,300));
 CHECK(!appbridge_frame_send(fd,1,100,300,200));
 CHECK(appbridge_frame_send(fd,1,100,200,300));
 appbridge::FramePacket p{};CHECK(recv(receiver,&p,sizeof(p),0)==sizeof(p));
 CHECK(appbridge::valid_frame(p,sizeof(p)) && p.sequence==1 && p.draw_ns==100 && p.swap_ns==200 && p.done_ns==300);
 unsigned drops=0;for(unsigned i=2;i<4096;++i)drops+=!appbridge_frame_send(fd,i,100,200,300);CHECK(drops>0);
 close(receiver);unlink(path.c_str());CHECK(!appbridge_frame_send(fd,4096,100,200,300));
 appbridge_pcm_close(fd);CHECK(rmdir(dir)==0);
 puts("Frame telemetry: order validation, bounded queue, disconnect passed");
}
