#include "../src/pcm_endpoint.hpp"
#include "appbridge/sender.h"
#include <sys/wait.h>
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do { if(!(x)){fprintf(stderr,"FAIL: %s\n",#x);abort();} } while(0)
int main(){
 char dir[]="/tmp/apb-endpoint.XXXXXX";CHECK(mkdtemp(dir));CHECK(setenv("XDG_RUNTIME_DIR",dir,1)==0);
 sockaddr_un a{};CHECK(appbridge::socket_address("main",a));
 auto child=fork();CHECK(child>=0);
 if(!child){appbridge::PcmEndpoint ep;_exit(ep.open("main")?0:1);}
 int status;CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==0);
 CHECK(access(a.sun_path,F_OK)==0);
 appbridge::PcmEndpoint first,second;
 CHECK(!first.open("frame-v1"));
 CHECK(first.open("main")); // recover after unclean process exit
 CHECK(!second.open("main"));
 int sender=appbridge_pcm_open("main");CHECK(sender>=0);
 float pcm[2]={.1f,-.1f};CHECK(appbridge_pcm_send(sender,pcm,1,1));
 appbridge::Packet packet{};CHECK(recv(first.fd(),&packet,sizeof(packet),MSG_DONTWAIT)>0);
 first.close();CHECK(access(a.sun_path,F_OK)!=0);
 CHECK(second.open("main"));second.close();
 // Never unlink another live, non-cooperating receiver or a non-socket file.
 int raw=socket(AF_UNIX,SOCK_DGRAM|SOCK_CLOEXEC,0);CHECK(raw>=0);
 CHECK(bind(raw,reinterpret_cast<sockaddr*>(&a),sizeof(a))==0);
 CHECK(!first.open("main"));CHECK(access(a.sun_path,F_OK)==0);
 close(raw);unlink(a.sun_path);
 FILE *f=fopen(a.sun_path,"w");CHECK(f);fputs("keep",f);fclose(f);
 CHECK(!first.open("main"));CHECK(access(a.sun_path,F_OK)==0);unlink(a.sun_path);
 // Closing an endpoint must not unlink a replacement inode.
 CHECK(first.open("main"));
 CHECK(unlink(a.sun_path)==0);
 raw=socket(AF_UNIX,SOCK_DGRAM|SOCK_CLOEXEC,0);CHECK(raw>=0);
 CHECK(bind(raw,reinterpret_cast<sockaddr*>(&a),sizeof(a))==0);
 first.close();CHECK(access(a.sun_path,F_OK)==0);
 close(raw);unlink(a.sun_path);
 appbridge_pcm_close(sender);
 std::string link=std::string(dir)+"-link";CHECK(symlink(dir,link.c_str())==0);
 CHECK(setenv("XDG_RUNTIME_DIR",link.c_str(),1)==0);CHECK(!appbridge::socket_address("main",a));
 CHECK(setenv("XDG_RUNTIME_DIR",dir,1)==0);CHECK(unlink(link.c_str())==0);
 std::string lock=std::string(a.sun_path)+".lock";unlink(lock.c_str());CHECK(rmdir(dir)==0);
 puts("PCM endpoint crash recovery, exclusivity and foreign-file protection passed");
}
