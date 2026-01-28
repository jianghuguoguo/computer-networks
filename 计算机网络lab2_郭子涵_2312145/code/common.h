// common.h - 跨平台套接字助手和工具
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <chrono>
#include <thread>

// Windows 平台特定头文件和宏定义
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
using socklen_t = int;

// 计算16位校验和的函数
static inline uint16_t checksum16(const void* data, size_t len) {
    const uint8_t* p = (const uint8_t*)data;
    uint32_t sum = 0;
    while (len > 1) {
        sum += (p[0] << 8) | p[1];
        p += 2;
        len -= 2;
    }
    if (len) {
        sum += (p[0] << 8);
    }
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return ~((uint16_t)sum);
}

// 初始化Windows Socket库
static inline void init_sockets() {
    WSADATA wsa;
    WSAStartup(MAKEWORD(2,2), &wsa);
}

// 清理Windows Socket库
static inline void cleanup_sockets() {
    WSACleanup();
}
