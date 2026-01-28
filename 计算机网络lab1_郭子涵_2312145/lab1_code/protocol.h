#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>
#include <winsock2.h>

// 消息类型定义
#define MSG_LOGIN       0x01    // 登录消息
#define MSG_LOGOUT      0x02    // 登出消息
#define MSG_TEXT        0x03    // 文本消息
#define MSG_USER_LIST   0x04    // 用户列表
#define MSG_ACK         0x05    // 确认消息
#define MSG_ERROR       0x06    // 错误消息
#define MSG_KEEPALIVE   0x07    // Keepalive 消息
#define MSG_PRIVATE_TEXT 0x08   // 私聊消息

// 常量定义
#define MAX_USERNAME_LEN    32
#define MAX_CONTENT_LEN     480
#define MAX_USERS           5
#define MAX_MESSAGE_LEN     64
#define MAX_ERROR_DESC      128

// 计算最大消息体长度（UserListMessage 最大：2 + 20*32 = 642 字节）
#define MAX_BODY_LEN        1024

// 错误代码
#define ERR_USERNAME_EXISTS     100
#define ERR_USERNAME_INVALID    101
#define ERR_SERVER_FULL         102
#define ERR_MESSAGE_FORMAT      103
#define ERR_USER_NOT_FOUND      104

// 消息头结构（16字节）
#pragma pack(push, 1)
typedef struct {
    uint8_t  type;          // 消息类型
    uint8_t  reserved;      // 保留字段
    uint16_t length;        // 消息体长度（网络字节序）
    uint32_t sequence;      // 序列号（网络字节序）
    uint64_t timestamp;     // 时间戳（网络字节序，毫秒）
} MessageHeader;

// LOGIN 消息体
typedef struct {
    char username[MAX_USERNAME_LEN];
} LoginMessage;

// TEXT 消息体
typedef struct {
    char sender[MAX_USERNAME_LEN];
    char content[MAX_CONTENT_LEN];
} TextMessage;

// PRIVATE_TEXT 消息体（私聊消息）
typedef struct {
    char sender[MAX_USERNAME_LEN];
    char receiver[MAX_USERNAME_LEN];
    char content[MAX_CONTENT_LEN];
} PrivateTextMessage;

// USER_LIST 消息体
typedef struct {
    uint16_t count;
    char users[MAX_USERS][MAX_USERNAME_LEN];
} UserListMessage;

// ACK 消息体
typedef struct {
    uint32_t ack_seq;
    uint8_t  status;
    char     message[MAX_MESSAGE_LEN];
} AckMessage;

// ERROR 消息体
typedef struct {
    uint16_t error_code;
    char     description[MAX_ERROR_DESC];
} ErrorMessage;

#pragma pack(pop)

// 完整消息结构（用于发送和接收）
// recv_message() 返回的 Message 中，所有多字节字段已转换为主机字节序
typedef struct {
    MessageHeader header;
    union {
        LoginMessage    login;
        TextMessage     text;
        PrivateTextMessage private_text;
        UserListMessage user_list;
        AckMessage      ack;
        ErrorMessage    error;
        uint8_t         raw[1024];  // 原始数据缓冲区（增大以容纳最大消息体，如用户列表）
    } body;
} Message;

// 工具函数声明
uint64_t get_timestamp_ms();                           // 获取当前时间戳（毫秒）
void format_timestamp(uint64_t timestamp, char* buffer, size_t size);  // 格式化时间戳
uint64_t htonll(uint64_t value);                       // 主机字节序转网络字节序（64位）
uint64_t ntohll(uint64_t value);                       // 网络字节序转主机字节序（64位）

// 消息构造函数
void create_login_message(Message* msg, const char* username, uint32_t seq);
void create_logout_message(Message* msg, uint32_t seq);
void create_text_message(Message* msg, const char* sender, const char* content, uint32_t seq);
void create_private_text_message(Message* msg, const char* sender, const char* receiver, const char* content, uint32_t seq);
void create_user_list_message(Message* msg, char users[][MAX_USERNAME_LEN], int count, uint32_t seq);
void create_ack_message(Message* msg, uint32_t ack_seq, uint8_t status, const char* message, uint32_t seq);
void create_error_message(Message* msg, uint16_t error_code, const char* description, uint32_t seq);
void create_keepalive_message(Message* msg, uint32_t seq);

// 消息发送和接收函数
int send_message(SOCKET sock, Message* msg);
int recv_message(SOCKET sock, Message* msg);

#endif // PROTOCOL_H
