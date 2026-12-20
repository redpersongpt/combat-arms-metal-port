/*
 * sys/mac/socket.h - macOS version of kernel/net/src/sys/win/socket.h (selected by the patched
 * syssocket.h; also shadows "socket.h" includes). BSD sockets through the compat winsock2.h
 * (SOCKET, closesocket, ioctlsocket, WSAGetLastError -> WSAE* codes).
 */
#ifndef __SOCKET_H__
#define __SOCKET_H__

#include <winsock2.h>   // compat/include/winsock2.h

#endif // __SOCKET_H__
