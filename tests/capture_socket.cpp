#include "../adapters/vkcapture/capture_socket.h"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#define CHECK(x) do {if (!(x)) return 1;} while(0)
int main(){
 struct sockaddr_un a{};
 socklen_t n=appbridge_capture_address(&a,nullptr);
 CHECK(n==offsetof(struct sockaddr_un,sun_path)+1+strlen("/com/obsproject/vkcapture"));
 CHECK(a.sun_path[0]==0 && !strcmp(a.sun_path+1,"/com/obsproject/vkcapture"));
 CHECK(!appbridge_capture_address(&a,"relative.sock"));
 CHECK(!appbridge_capture_address(&a,"/tmp/not-private.sock"));
 char dir[]="/tmp/appbridge-sock-test.XXXXXX";
 CHECK(mkdtemp(dir));
 char path[108];snprintf(path,sizeof(path),"%s/capture.sock",dir);
 n=appbridge_capture_address(&a,path);
 CHECK(n==offsetof(struct sockaddr_un,sun_path)+strlen(path)+1);
 CHECK(!strcmp(a.sun_path,path));
 CHECK(!appbridge_capture_address(&a,"/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
 CHECK(rmdir(dir)==0);
 return 0;
}
