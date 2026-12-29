#include "discovery.hpp"
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
int main(){
    using namespace appbridge::play;
    constexpr auto valid="123\nappbridge_play_view_0123456789abcdef\n";
    assert(parse_endpoint(valid) && !parse_endpoint(valid)->native_fence);
    const std::string native=std::string(valid)+"native-fence\n";
    assert(parse_endpoint(native) && parse_endpoint(native)->native_fence);
    assert(!parse_endpoint(std::string(valid)+"unknown\n"));
    assert(!parse_endpoint(native+"native-fence\n"));
    assert(!parse_endpoint("0\nappbridge_play_view_0123456789abcdef\n"));
    assert(!parse_endpoint("123\nother_sink\n"));
    assert(!parse_endpoint("123\nappbridge_play_view_0123456789abcdef\nextra"));
    assert(!parse_endpoint("18446744073709551616\nappbridge_play_view_0123456789abcdef\n"));
    char path[]="/tmp/appbridge-discovery-test.XXXXXX";
    auto *root=mkdtemp(path);assert(root);
    assert(setenv("XDG_RUNTIME_DIR",root,1)==0);
    const std::string dir=std::string(root)+"/appbridge-play-view";
    assert(mkdir(dir.c_str(),0700)==0);
    const auto lease=dir+"/lease",endpoint=dir+"/endpoint";
    Fd fd(open(lease.c_str(),O_CREAT|O_RDWR|O_CLOEXEC,0600));
    assert(fd.fd>=0);
    auto write=[&](const char *contents){
        Fd out(open(endpoint.c_str(),O_CREAT|O_TRUNC|O_WRONLY|O_CLOEXEC,0600));
        assert(out.fd>=0);assert(::write(out.fd,contents,strlen(contents))==ssize_t(strlen(contents)));
    };
    assert(!discover());write(valid);assert(!discover());
    assert(flock(fd.fd,LOCK_EX|LOCK_NB)==0);
    assert(discover() && discover()->serial=="123");
    write(native.c_str());assert(discover() && discover()->native_fence);
    write("malformed");assert(!discover());
    write(valid);assert(chmod(endpoint.c_str(),0644)==0);assert(!discover());
    assert(chmod(endpoint.c_str(),0600)==0);
    assert(unlink(endpoint.c_str())==0);assert(symlink(lease.c_str(),endpoint.c_str())==0);assert(!discover());
    assert(unlink(endpoint.c_str())==0);write(valid);
    assert(flock(fd.fd,LOCK_UN)==0);assert(!discover());
    std::filesystem::remove_all(root);
}
