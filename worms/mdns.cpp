#include "lan_socket.h"
#include "mdns.h"
#include <arpa/inet.h>
#include <cctype>
#include <cstring>
#include <sys/socket.h>
#include <unistd.h>

namespace {
constexpr unsigned char name[]={10,'e','u','t','h','e','r','p','o','r','t',5,'l','o','c','a','l',0};
}
bool LocalName::start(const std::string& ip) {
    if(inet_pton(AF_INET,ip.c_str(),&address)!=1) return false;
    fd=lan::socket(AF_INET,SOCK_DGRAM,0);
    if(fd<0) return false;
    int yes=1;
    lan::setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));
#ifdef SO_REUSEPORT
    lan::setsockopt(fd,SOL_SOCKET,SO_REUSEPORT,&yes,sizeof(yes));
#endif
    sockaddr_in local{};local.sin_family=AF_INET;local.sin_port=htons(5353);
    struct { in_addr imr_multiaddr, imr_interface; } group{};group.imr_interface=address;inet_pton(AF_INET,"224.0.0.251",&group.imr_multiaddr);
    unsigned char ttl=255;
    if(lan::bind(fd,reinterpret_cast<sockaddr*>(&local),sizeof(local)) ||
       lan::setsockopt(fd,IPPROTO_IP,IP_ADD_MEMBERSHIP,&group,sizeof(group)) ||
       lan::setsockopt(fd,IPPROTO_IP,IP_MULTICAST_IF,&address,sizeof(address)) ||
       lan::setsockopt(fd,IPPROTO_IP,IP_MULTICAST_TTL,&ttl,sizeof(ttl))) {
        lan::close(fd);fd=-1;return false;
    }
    return true;
}
void LocalName::poll() {
    if(fd<0)return;
    unsigned char packet[1500];
    sockaddr_in from{};socklen_t len=sizeof(from);
    int n=lan::recvfrom(fd,packet,sizeof(packet),MSG_DONTWAIT,reinterpret_cast<sockaddr*>(&from),&len);
    if(n<12 || packet[2]&128)return;
    size_t pos=12;
    const int questions=packet[4]*256+packet[5];
    for(int i=0;i<questions && pos<size_t(n);++i) {
        size_t start=pos;
        while(pos<size_t(n) && packet[pos] && packet[pos]<=63) pos+=1+packet[pos];
        if(pos+5>size_t(n) || packet[pos])return;
        size_t bytes=++pos-start;
        bool match=bytes==sizeof(name);
        for(size_t j=0;match && j<bytes;++j)match=std::tolower(packet[start+j])==name[j];
        int type=packet[pos]*256+packet[pos+1],cls=(packet[pos+2]&127)*256+packet[pos+3];
        bool unicast=(packet[pos+2]&128)||ntohs(from.sin_port)!=5353;
        pos+=4;
        if(!match || (type!=1 && type!=255) || cls!=1)continue;
        bool legacy=ntohs(from.sin_port)!=5353;
        unsigned char ans[128]={0,0,0x84,0,0,0,0,1};
        size_t offset=12;
        if(legacy) {
            ans[0]=packet[0]; ans[1]=packet[1]; ans[5]=1;
            memcpy(ans+offset,packet+start,bytes+4);offset+=bytes+4;
        }
        memcpy(ans+offset,name,sizeof(name));offset+=sizeof(name);
        unsigned char rr[]={0,1,0x80,1,0,0,0,60,0,4};
        if(legacy){rr[2]=0;rr[7]=10;}
        memcpy(ans+offset,rr,sizeof(rr));offset+=sizeof(rr);
        memcpy(ans+offset,&address,4);offset+=4;
        if(!unicast){inet_pton(AF_INET,"224.0.0.251",&from.sin_addr);from.sin_port=htons(5353);}
        lan::sendto(fd,ans,offset,0,reinterpret_cast<sockaddr*>(&from),sizeof(from));return;
    }
}
LocalName::~LocalName(){if(fd>=0)lan::close(fd);}
