/* AppBridge optional private test endpoint. Default upstream abstract socket unchanged. */
#ifndef APPBRIDGE_CAPTURE_SOCKET_H
#define APPBRIDGE_CAPTURE_SOCKET_H
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>
static inline socklen_t appbridge_capture_address(struct sockaddr_un *addr, const char *path)
{
    memset(addr, 0, sizeof(*addr));
    addr->sun_family = AF_UNIX;
    if (!path || !*path) {
        const char name[] = "/com/obsproject/vkcapture";
        memcpy(addr->sun_path + 1, name, sizeof(name)-1);
        return (socklen_t)(offsetof(struct sockaddr_un,sun_path)+sizeof(name));
    }
    size_t n = strlen(path);
    if (path[0] != '/' || n >= sizeof(addr->sun_path)) return 0;
    const char *slash = strrchr(path, '/');
    if (slash == path || !slash[1] || !strcmp(slash+1,".") || !strcmp(slash+1,"..")) return 0;
    char parent[sizeof(addr->sun_path)];
    memcpy(parent,path,(size_t)(slash-path));
    parent[slash-path]=0;
    struct stat st;
    if (lstat(parent,&st) || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 077)) return 0;
    memcpy(addr->sun_path,path,n+1);
    return (socklen_t)(offsetof(struct sockaddr_un,sun_path)+n+1);
}
#endif
