// Ocupa un puerto UDP en exclusiva (WS-025): ver PortBlocker.h.

#include "PortBlocker.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace backlinedsp::testing
{
UdpPortBlocker::UdpPortBlocker()
{
#if defined(_WIN32)
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
        return;
    const SOCKET handle = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (handle == INVALID_SOCKET)
        return;
    const BOOL exclusive = TRUE;
    ::setsockopt(handle, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
#else
    const int handle = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (handle < 0)
        return;
#endif
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = 0;
    socklen_t length = sizeof(address);
    if (::bind(handle, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
        ::getsockname(handle, reinterpret_cast<sockaddr*>(&address), &length) != 0)
    {
#if defined(_WIN32)
        ::closesocket(handle);
#else
        ::close(handle);
#endif
        return;
    }
    socket_ = static_cast<std::intptr_t>(handle);
    port_ = ntohs(address.sin_port);
}

UdpPortBlocker::~UdpPortBlocker()
{
    if (socket_ == -1)
        return;
#if defined(_WIN32)
    ::closesocket(static_cast<SOCKET>(socket_));
    WSACleanup();
#else
    ::close(static_cast<int>(socket_));
#endif
}
} // namespace backlinedsp::testing
