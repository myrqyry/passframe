#pragma once
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <cstdlib>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>

namespace appbridge::play {
struct Endpoint {std::string serial,sink;bool native_fence=false;};
inline std::optional<Endpoint> parse_endpoint(std::string_view s){
    constexpr std::string_view suffix="native-fence\n";
    bool native=s.size()>=suffix.size() && s.substr(s.size()-suffix.size())==suffix;
    if(native)s.remove_suffix(suffix.size());
    auto split=s.find('\n');
    if(split==s.npos || s.empty() || s.back()!='\n')return {};
    auto serial=s.substr(0,split),sink=s.substr(split+1,s.size()-split-2);
    constexpr std::string_view prefix="appbridge_play_view_";
    uint64_t n=0;
    auto r=std::from_chars(serial.data(),serial.data()+serial.size(),n);
    if(serial.empty() || serial.front()=='0' || r.ec!=std::errc{} || r.ptr!=serial.data()+serial.size() || !n)return {};
    if(sink.size()!=prefix.size()+16 || sink.substr(0,prefix.size())!=prefix || sink.find_first_not_of("0123456789abcdef",prefix.size())!=sink.npos)return {};
    return Endpoint{std::string(serial),std::string(sink),native};
}
struct Fd {
    int fd=-1;
    explicit Fd(int n):fd(n){}
    ~Fd(){if(fd>=0)close(fd);}
    Fd(const Fd&)=delete;Fd& operator=(const Fd&)=delete;
};
inline bool private_file(int fd,bool directory=false){
    struct stat st{};
    return fd>=0 && fstat(fd,&st)==0 && st.st_uid==geteuid() && !(st.st_mode&077) &&
        (directory?S_ISDIR(st.st_mode):S_ISREG(st.st_mode));
}
inline std::optional<Endpoint> discover(){
    const char *runtime=getenv("XDG_RUNTIME_DIR");
    if(!runtime || *runtime!='/')return {};
    Fd root(open(runtime,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
    if(!private_file(root.fd,true))return {};
    Fd dir(openat(root.fd,"appbridge-play-view",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
    if(!private_file(dir.fd,true))return {};
    Fd lease(openat(dir.fd,"lease",O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC));
    if(!private_file(lease.fd))return {};
    // A live launcher holds the exclusive lease; an unlocked or stale file
    // is never accepted. Do not wait on the launcher.
    if(flock(lease.fd,LOCK_SH|LOCK_NB)==0 || errno!=EWOULDBLOCK)return {};
    Fd endpoint(openat(dir.fd,"endpoint",O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC));
    if(!private_file(endpoint.fd))return {};
    char data[128];auto n=read(endpoint.fd,data,sizeof(data));
    if(n<=0 || n==sizeof(data))return {};
    // Confirm the lease is still held after reading.
    if(flock(lease.fd,LOCK_SH|LOCK_NB)==0 || errno!=EWOULDBLOCK)return {};
    return parse_endpoint(std::string_view(data,size_t(n)));
}
}
