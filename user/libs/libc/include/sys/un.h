// un.h
// last updated: 17/11/2026
#pragma once
#include <sys/socket.h>
struct sockaddr_un {
    sa_family_t sun_family;
    char sun_path[108];
};

// end