#pragma once
#include <string>
#include <netinet/in.h>

class LocalName {
    int fd = -1;
    in_addr address{};
public:
    bool start(const std::string& ip);
    void poll();
    ~LocalName();
};
