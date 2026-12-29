#pragma once
#include "socket_path.hpp"
#include <sys/file.h>
#include <fcntl.h>
#include <cerrno>
namespace appbridge {
// Control-thread ownership. Lock inode persists to avoid competing lock generations.
class PcmEndpoint {
    int fd_=-1, lock_=-1;
    sockaddr_un addr_{};
    struct stat identity_{};
    bool owns_=false;
public:
    PcmEndpoint()=default;
    PcmEndpoint(const PcmEndpoint&)=delete;
    PcmEndpoint& operator=(const PcmEndpoint&)=delete;
    ~PcmEndpoint(){close();}
    int fd() const noexcept{return fd_;}
    void close() noexcept {
        if(fd_>=0){::close(fd_);fd_=-1;}
        if(owns_){
            struct stat current{};
            if(lstat(addr_.sun_path,&current)==0 && S_ISSOCK(current.st_mode)
                && current.st_dev==identity_.st_dev && current.st_ino==identity_.st_ino)
                unlink(addr_.sun_path);
            owns_=false;
        }
        if(lock_>=0){::close(lock_);lock_=-1;}
    }
    bool open(const char *bus) {
        if(fd_>=0 || lock_>=0 || !bus || std::string_view(bus)=="frame-v1" || !socket_address(bus,addr_)) return false;
        const std::string lockpath=std::string(addr_.sun_path)+".lock";
        lock_=::open(lockpath.c_str(),O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK,0600);
        if(lock_<0)return false;
        auto fail=[this]{close();return false;};
        struct stat st{};
        if(fstat(lock_,&st)!=0 || !S_ISREG(st.st_mode) || st.st_uid!=geteuid()
            || st.st_nlink!=1 || (st.st_mode&077) || flock(lock_,LOCK_EX|LOCK_NB)!=0) return fail();
        // A legacy receiver may not use the lock. Only remove a stale same-user socket
        // after a nonblocking connect explicitly reports connection refused.
        if(lstat(addr_.sun_path,&st)==0){
            if(!S_ISSOCK(st.st_mode) || st.st_uid!=geteuid())return fail();
            int probe=socket(AF_UNIX,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
            if(probe<0)return fail();
            int result=connect(probe,reinterpret_cast<sockaddr*>(&addr_),sizeof(addr_));
            int error=errno;::close(probe);
            if(result==0 || error!=ECONNREFUSED)return fail();
            struct stat check{};
            if(lstat(addr_.sun_path,&check)!=0 || check.st_dev!=st.st_dev || check.st_ino!=st.st_ino
                || unlink(addr_.sun_path)!=0)return fail();
        }else if(errno!=ENOENT)return fail();
        fd_=socket(AF_UNIX,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
        if(fd_<0 || bind(fd_,reinterpret_cast<sockaddr*>(&addr_),sizeof(addr_))!=0)return fail();
        if(lstat(addr_.sun_path,&identity_)!=0 || !S_ISSOCK(identity_.st_mode))return fail();
        owns_=true;
        if(chmod(addr_.sun_path,0600)!=0)return fail();
        return true;
    }
};
}
