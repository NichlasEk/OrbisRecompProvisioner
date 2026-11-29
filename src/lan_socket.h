#pragma once
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#ifdef __ORBIS__
#include <orbis/Net.h>
#endif

namespace lan {
#ifdef __ORBIS__
// The OpenOrbis libc socket structures differ from the SceNet sockaddr ABI.
inline OrbisNetSockaddr address(const sockaddr* input) {
    auto& ip=*reinterpret_cast<const sockaddr_in*>(input);
    OrbisNetSockaddr out{};out.len=sizeof(out);out.sa_family=ORBIS_NET_AF_INET;
    std::memcpy(out.sa_data,&ip.sin_port,2);std::memcpy(out.sa_data+2,&ip.sin_addr,4);
    return out;
}
inline void unpack(const OrbisNetSockaddr& a,sockaddr* output) {
    auto& ip=*reinterpret_cast<sockaddr_in*>(output);
    ip.sin_family=AF_INET;std::memcpy(&ip.sin_port,a.sa_data,2);std::memcpy(&ip.sin_addr,a.sa_data+2,4);
}
inline int socket(int,int type,int) {return sceNetSocket("EutherPort",2,type==SOCK_STREAM?1:2,0);}
inline int bind(int fd,const sockaddr* a,socklen_t){auto p=address(a);return sceNetBind(fd,&p,sizeof(p));}
inline int getsockname(int fd,sockaddr* a,socklen_t*) {
    OrbisNetSockaddr p{};uint32_t n=sizeof(p);int r=sceNetGetsockname(fd,&p,&n);if(!r)unpack(p,a);return r;
}
inline int setsockopt(int fd,int level,int opt,const void* data,socklen_t len) {
    if(level==SOL_SOCKET) {
        if(opt==SO_REUSEADDR)return sceNetSetsockopt(fd,0xffff,4,data,len);
        if(opt==SO_REUSEPORT)return sceNetSetsockopt(fd,0xffff,0x200,data,len);
    }
    if(level==IPPROTO_IP) {
        if(opt==IP_MULTICAST_IF)return sceNetSetsockopt(fd,0,9,data,len);
        if(opt==IP_MULTICAST_TTL)return sceNetSetsockopt(fd,0,10,data,len);
        if(opt==IP_ADD_MEMBERSHIP)return sceNetSetsockopt(fd,0,12,data,len);
    }
    return -1;
}
inline int accept(int fd,sockaddr*,socklen_t*) {return sceNetAccept(fd,nullptr,nullptr);}
inline int listen(int fd,int n){return sceNetListen(fd,n);}
inline int shutdown(int fd,int how){return sceNetShutdown(fd,how);}
inline int close(int fd){return sceNetSocketClose(fd);}
inline int recv(int fd,void* p,size_t n,int flags){return sceNetRecv(fd,p,n,flags);}
inline int send(int fd,const void* p,size_t n,int flags){return sceNetSend(fd,p,n,flags);}
inline int recvfrom(int fd,void* p,size_t n,int,sockaddr* a,socklen_t*) {
    OrbisNetSockaddr from{};uint32_t len=sizeof(from);int r=sceNetRecvfrom(fd,p,n,0x80,&from,&len);
    if(r>=0)unpack(from,a);
    return r;
}
inline int sendto(int fd,const void* p,size_t n,int flags,const sockaddr* a,socklen_t){
    auto dst=address(a);return sceNetSendto(fd,p,n,flags,&dst,sizeof(dst));
}
#else
using ::socket; using ::bind; using ::getsockname; using ::setsockopt; using ::listen; using ::accept;
using ::shutdown; using ::close; using ::recv; using ::send; using ::recvfrom; using ::sendto;
#endif
}
