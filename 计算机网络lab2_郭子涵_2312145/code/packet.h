// packet.h - 协议包定义
#pragma once

#include <cstdint>
#include <cstring>
#include "common.h"

// 标志位定义，用于TCP风格的控制包
// SYN: 同步序列号，用于建立连接
// ACK: 确认包
// FIN: 结束连接
constexpr uint8_t FLAG_SYN = 0x01;
constexpr uint8_t FLAG_ACK = 0x02;
constexpr uint8_t FLAG_FIN = 0x04;

// 头部格式（多字节字段使用网络字节序）
// 使用#pragma pack确保结构体紧凑，无填充字节
#pragma pack(push, 1)
struct PacketHeader {
    uint32_t seq;      // 序列号
    uint32_t ack;      // 累积确认
    uint16_t win;      // 接收窗口
    uint16_t len;      // 负载长度
    uint16_t csum;     // 校验和（计算时设为0）
    uint8_t flags;     // 标志
    uint8_t sack_mask; // 下一个8个包的选择性确认掩码
};
#pragma pack(pop)
/*-----------------------------------------------------------------------
0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+---------------------------------------------------------------+
|                        Sequence Number                        |
|                            (seq)                              |
+---------------------------------------------------------------+
|                     Acknowledgment Number                     |
|                            (ack)                              |
+---------------------------------------------------------------+
|         Receive Window        |        Payload Length         |
|             (win)             |             (len)             |
+---------------------------------------------------------------+
|           Checksum            |     Flags     |   SACK Mask   |
|            (csum)             |    (flags)    |  (sack_mask)  |
+---------------------------------------------------------------+
|                                                               |
|                      Data / Payload ...                       |
|                                                               |
+---------------------------------------------------------------+
*/

static_assert(sizeof(PacketHeader) == 16, "PacketHeader must be 16 bytes");

// Packet结构体，包含头部和负载
struct Packet {
    PacketHeader hdr = {};
    std::vector<uint8_t> payload;

    // 序列化包为字节流，包括计算校验和
    std::vector<uint8_t> serialize() const {
        std::vector<uint8_t> buf(sizeof(PacketHeader) + payload.size());
        PacketHeader tmp = hdr;
        tmp.csum = 0;
        uint8_t* p = buf.data();
        memcpy(p, &tmp, sizeof(PacketHeader));
        if (!payload.empty()) memcpy(p + sizeof(PacketHeader), payload.data(), payload.size());
        uint16_t cs = checksum16(buf.data(), buf.size());
        cs = htons(cs); // Convert to network byte order so checksum16 reads it correctly
        memcpy(p + offsetof(PacketHeader, csum), &cs, sizeof(cs));
        return buf;
    }

    // 解析字节流为Packet，验证校验和
    static bool parse(const uint8_t* data, size_t size, Packet &out) {
        // 1. 长度检查：包太小，连头都装不下，直接丢弃
        if (size < sizeof(PacketHeader)) return false;
        // 2. 校验和验证 原理：数据部分 + 校验和部分 = 0xFFFF
        if (checksum16(data, size) != 0) {
            return false; 
        }
        // 3. 提取头部
        PacketHeader hdr;
        memcpy(&hdr, data, sizeof(PacketHeader));
        out.hdr = hdr;
        // 4. 提取载荷
        if (size > sizeof(PacketHeader)) {
            // 只有当校验通过后，才分配内存存储 payload，进一步节省资源
            out.payload.assign(data + sizeof(PacketHeader), data + size);
        } else {
            out.payload.clear();
        }       
        return true;
    }
};
