#pragma once
#include "appbridge/pcm.h"
#include <sys/un.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdlib>
#include <string>
namespace appbridge {
inline bool socket_address(const char *bus,sockaddr_un &addr) {
    if(!bus || !valid_bus(bus)) return false;
    auto *dir=std::getenv("XDG_RUNTIME_DIR");
    if(!dir || dir[0]!='/') return false;
    struct stat st{};
    if(lstat(dir,&st)!=0 || !S_ISDIR(st.st_mode) || st.st_uid!=geteuid() || (st.st_mode&077)!=0) return false;
    std::string path=std::string(dir)+"/appbridge-"+bus+".sock";
    if(path.size()>=sizeof(addr.sun_path)) return false;
    addr={}; addr.sun_family=AF_UNIX;
    std::memcpy(addr.sun_path,path.c_str(),path.size()+1);
    return true;
}
}
