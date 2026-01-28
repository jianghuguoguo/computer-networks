#include "protocol.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/timeb.h>

// 获取当前时间戳（毫秒）
uint64_t get_timestamp_ms() {
    struct _timeb timebuffer;
    _ftime64_s(&timebuffer);
    return (uint64_t)timebuffer.time * 1000 + timebuffer.millitm;
}

// 格式化时间戳为可读字符串
void format_timestamp(uint64_t timestamp, char* buffer, size_t size) {
    time_t seconds = (time_t)(timestamp / 1000);
    int milliseconds = (int)(timestamp % 1000);
    struct tm timeinfo;
    
    localtime_s(&timeinfo, &seconds);
    snprintf(buffer, size, "%04d-%02d-%02d %02d:%02d:%02d.%03d",
             timeinfo.tm_year + 1900, timeinfo.tm_mon + 1, timeinfo.tm_mday,
             timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec, milliseconds);
}

// 64位主机字节序转网络字节序
uint64_t htonll(uint64_t value) {
    int num = 1;
    if (*(char*)&num == 1) {  // 小端序
        return ((uint64_t)htonl((uint32_t)(value & 0xFFFFFFFF)) << 32) | htonl((uint32_t)(value >> 32));
    }
    return value;  // 大端序
}

// 64位网络字节序转主机字节序
uint64_t ntohll(uint64_t value) {
    int num = 1;
    if (*(char*)&num == 1) {  // 小端序
        return ((uint64_t)ntohl((uint32_t)(value & 0xFFFFFFFF)) << 32) | ntohl((uint32_t)(value >> 32));
    }
    return value;  // 大端序
}

// 创建 LOGIN 消息
void create_login_message(Message* msg, const char* username, uint32_t seq) {
    memset(msg, 0, sizeof(Message));
    msg->header.type = MSG_LOGIN;
    msg->header.reserved = 0;
    msg->header.length = htons(sizeof(LoginMessage));
    msg->header.sequence = htonl(seq);
    msg->header.timestamp = htonll(get_timestamp_ms());
    strncpy_s(msg->body.login.username, MAX_USERNAME_LEN, username, _TRUNCATE);
}

// 创建 LOGOUT 消息
void create_logout_message(Message* msg, uint32_t seq) {
    memset(msg, 0, sizeof(Message));
    msg->header.type = MSG_LOGOUT;
    msg->header.reserved = 0;
    msg->header.length = htons(0);
    msg->header.sequence = htonl(seq);
    msg->header.timestamp = htonll(get_timestamp_ms());
}

// 创建 TEXT 消息
void create_text_message(Message* msg, const char* sender, const char* content, uint32_t seq) {
    memset(msg, 0, sizeof(Message));
    msg->header.type = MSG_TEXT;
    msg->header.reserved = 0;
    msg->header.length = htons(sizeof(TextMessage));
    msg->header.sequence = htonl(seq);
    msg->header.timestamp = htonll(get_timestamp_ms());
    strncpy_s(msg->body.text.sender, MAX_USERNAME_LEN, sender, _TRUNCATE);
    strncpy_s(msg->body.text.content, MAX_CONTENT_LEN, content, _TRUNCATE);
}

// 创建 PRIVATE_TEXT 消息（私聊消息）
void create_private_text_message(Message* msg, const char* sender, const char* receiver, const char* content, uint32_t seq) {
    memset(msg, 0, sizeof(Message));
    msg->header.type = MSG_PRIVATE_TEXT;
    msg->header.reserved = 0;
    msg->header.length = htons(sizeof(PrivateTextMessage));
    msg->header.sequence = htonl(seq);
    msg->header.timestamp = htonll(get_timestamp_ms());
    strncpy_s(msg->body.private_text.sender, MAX_USERNAME_LEN, sender, _TRUNCATE);
    strncpy_s(msg->body.private_text.receiver, MAX_USERNAME_LEN, receiver, _TRUNCATE);
    strncpy_s(msg->body.private_text.content, MAX_CONTENT_LEN, content, _TRUNCATE);
}

// 创建 USER_LIST 消息
void create_user_list_message(Message* msg, char users[][MAX_USERNAME_LEN], int count, uint32_t seq) {
    memset(msg, 0, sizeof(Message));
    msg->header.type = MSG_USER_LIST;
    msg->header.reserved = 0;
    msg->header.length = htons(sizeof(UserListMessage));
    msg->header.sequence = htonl(seq);
    msg->header.timestamp = htonll(get_timestamp_ms());
    msg->body.user_list.count = htons((uint16_t)count);
    for (int i = 0; i < count && i < MAX_USERS; i++) {
        strncpy_s(msg->body.user_list.users[i], MAX_USERNAME_LEN, users[i], _TRUNCATE);
    }
}

// 创建 ACK 消息
void create_ack_message(Message* msg, uint32_t ack_seq, uint8_t status, const char* message, uint32_t seq) {
    memset(msg, 0, sizeof(Message));
    msg->header.type = MSG_ACK;
    msg->header.reserved = 0;
    msg->header.length = htons(sizeof(AckMessage));
    msg->header.sequence = htonl(seq);
    msg->header.timestamp = htonll(get_timestamp_ms());
    msg->body.ack.ack_seq = htonl(ack_seq);
    msg->body.ack.status = status;
    strncpy_s(msg->body.ack.message, MAX_MESSAGE_LEN, message, _TRUNCATE);
}

// 创建 ERROR 消息
void create_error_message(Message* msg, uint16_t error_code, const char* description, uint32_t seq) {
    memset(msg, 0, sizeof(Message));
    msg->header.type = MSG_ERROR;
    msg->header.reserved = 0;
    msg->header.length = htons(sizeof(ErrorMessage));
    msg->header.sequence = htonl(seq);
    msg->header.timestamp = htonll(get_timestamp_ms());
    msg->body.error.error_code = htons(error_code);
    strncpy_s(msg->body.error.description, MAX_ERROR_DESC, description, _TRUNCATE);
}

// 创建 KEEPALIVE 消息
void create_keepalive_message(Message* msg, uint32_t seq) {
    memset(msg, 0, sizeof(Message));
    msg->header.type = MSG_KEEPALIVE;
    msg->header.reserved = 0;
    msg->header.length = htons(0);
    msg->header.sequence = htonl(seq);
    msg->header.timestamp = htonll(get_timestamp_ms());
}

// 辅助函数：循环发送直到所有数据发送完毕（处理短写问题）
static int send_all(SOCKET sock, const char* buf, int len) {
    int total_sent = 0;
    while (total_sent < len) {
        int n = send(sock, buf + total_sent, len - total_sent, 0);
        if (n == SOCKET_ERROR) {
            return -1;  // 发送错误
        }
        if (n == 0) {
            break;  // 连接关闭
        }
        total_sent += n;
    }
    return total_sent;
}

// 发送消息（修复：使用 send_all 处理短写问题）
int send_message(SOCKET sock, Message* msg) {
    // 先发送消息头
    int sent = send_all(sock, (char*)&msg->header, sizeof(MessageHeader));
    if (sent != sizeof(MessageHeader)) {
        return -1;
    }
    
    // 如果有消息体，发送消息体
    uint16_t body_len = ntohs(msg->header.length);
    if (body_len > 0) {
        sent = send_all(sock, (char*)&msg->body, body_len);
        if (sent != body_len) {
            return -1;
        }
        return sizeof(MessageHeader) + body_len;
    }
    
    return sizeof(MessageHeader);
}

// 接收消息
int recv_message(SOCKET sock, Message* msg) {
    memset(msg, 0, sizeof(Message));
    
    // 先接收消息头
    int total_received = 0;
    int remaining = sizeof(MessageHeader);
    char* ptr = (char*)&msg->header;
    
    while (remaining > 0) {
        int received = recv(sock, ptr, remaining, 0);
        if (received <= 0) {
            return received;  // 连接关闭或出错
        }
        total_received += received;
        remaining -= received;
        ptr += received;
    }
    
    // 接收消息体
    uint16_t body_len = ntohs(msg->header.length);
    if (body_len > 0) {
        // 安全检查：防止缓冲区溢出
        if (body_len > MAX_BODY_LEN) {
            return -1;  // 消息体长度超出限制
        }
        
        remaining = body_len;
        ptr = (char*)&msg->body;
        
        while (remaining > 0) {
            int received = recv(sock, ptr, remaining, 0);
            if (received <= 0) {
                return received;
            }
            total_received += received;
            remaining -= received;
            ptr += received;
        }
    }
    
    return total_received;
}
