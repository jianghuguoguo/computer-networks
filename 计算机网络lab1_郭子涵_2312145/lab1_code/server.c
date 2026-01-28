#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <process.h>
#include "protocol.h"
#include <windows.h>

// UTF-8 / 宽字符转换辅助（前向声明，需位于使用之前）
static void wide_to_utf8(const wchar_t* wstr, char* out, int out_len);
static int utf8_to_wide(const char* u8, wchar_t* out, int out_len);
static void format_join_text_utf8(char* out, int out_len, const char* username_utf8);
static void format_leave_text_utf8(char* out, int out_len, const char* username_utf8);

#pragma comment(lib, "ws2_32.lib")

#define DEFAULT_PORT 8888
#define MAX_CLIENTS MAX_USERS  // 使用 protocol.h 中定义的 MAX_USERS
#define BUFFER_SIZE 1024

// 客户端信息结构
typedef struct {
    SOCKET socket;
    char username[MAX_USERNAME_LEN];
    uint32_t sequence;
    int active;
    HANDLE thread;
} ClientInfo;

// 全局变量
ClientInfo clients[MAX_CLIENTS];
CRITICAL_SECTION clients_lock;
uint32_t server_sequence = 0;

// 函数声明
void initialize_server();
void cleanup_server();
int find_client_by_socket(SOCKET sock);
int find_client_by_username(const char* username);
int add_client(SOCKET sock);
void remove_client(int index);
void broadcast_message(Message* msg, int exclude_index);
void send_user_list(int client_index);
void handle_login(int client_index, Message* msg);
void handle_logout(int client_index);
void handle_user_quit(int client_index);
void handle_text(int client_index, Message* msg);
void handle_private_text(int client_index, Message* msg);
unsigned int __stdcall client_thread(void* param);

// 初始化服务器
void initialize_server() {
    InitializeCriticalSection(&clients_lock);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        clients[i].active = 0;
        clients[i].socket = INVALID_SOCKET;
        clients[i].username[0] = '\0';
        clients[i].sequence = 0; // 初始化每客户端的服务器序列
    }
}

// 清理服务器资源
void cleanup_server() {
    EnterCriticalSection(&clients_lock);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].active) {
            closesocket(clients[i].socket);
            clients[i].active = 0;
        }
    }
    LeaveCriticalSection(&clients_lock);
    DeleteCriticalSection(&clients_lock);
}

// 通过socket查找客户端索引
int find_client_by_socket(SOCKET sock) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].active && clients[i].socket == sock) {
            return i;
        }
    }
    return -1;
}

// 通过用户名查找客户端索引
int find_client_by_username(const char* username) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].active && strcmp(clients[i].username, username) == 0) {
            return i;
        }
    }
    return -1;
}

// 添加新客户端
int add_client(SOCKET sock) {
    EnterCriticalSection(&clients_lock);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (!clients[i].active) {
            clients[i].socket = sock;
            clients[i].active = 1;
            clients[i].sequence = 0;
            clients[i].username[0] = '\0';
            LeaveCriticalSection(&clients_lock);
            return i;
        }
    }
    LeaveCriticalSection(&clients_lock);
    return -1;
}

// 移除客户端
void remove_client(int index) {
    if (index < 0 || index >= MAX_CLIENTS) return;
    
    EnterCriticalSection(&clients_lock);
    if (clients[index].active) {
        closesocket(clients[index].socket);
        clients[index].active = 0;
        clients[index].socket = INVALID_SOCKET;
        clients[index].username[0] = '\0';
    }
    LeaveCriticalSection(&clients_lock);
}

// 广播消息给所有客户端（可排除某个客户端）
void broadcast_message(Message* msg, int exclude_index) {
    EnterCriticalSection(&clients_lock);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].active && i != exclude_index && clients[i].username[0] != '\0') {
            send_message(clients[i].socket, msg);
        }
    }
    LeaveCriticalSection(&clients_lock);
}

// 发送用户列表
void send_user_list(int client_index) {
    Message msg;
    char usernames[MAX_USERS][MAX_USERNAME_LEN];
    int count = 0;
    
    EnterCriticalSection(&clients_lock);
    for (int i = 0; i < MAX_CLIENTS && count < MAX_USERS; i++) {
        if (clients[i].active && clients[i].username[0] != '\0') {
            strcpy_s(usernames[count], MAX_USERNAME_LEN, clients[i].username);
            count++;
        }
    }
    LeaveCriticalSection(&clients_lock);
    
    create_user_list_message(&msg, usernames, count, clients[client_index].sequence++);
    // 确保发送的count不超过协议允许范围
    msg.body.user_list.count = htons((uint16_t)count);
    send_message(clients[client_index].socket, &msg);
}

// 处理登录消息
void handle_login(int client_index, Message* msg) {
    Message response;
    char* username = msg->body.login.username;
    
    // 验证用户名
    if (strlen(username) == 0) {
        create_error_message(&response, ERR_USERNAME_INVALID, "用户名不能为空", clients[client_index].sequence++);
        send_message(clients[client_index].socket, &response);
        return;
    }
    
    // 检查服务器是否已满（统计已登录的用户数）
    int logged_in_count = 0;
    EnterCriticalSection(&clients_lock);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].active && strlen(clients[i].username) > 0) {
            logged_in_count++;
        }
    }
    LeaveCriticalSection(&clients_lock);
    
    if (logged_in_count >= MAX_CLIENTS) {
        create_error_message(&response, ERR_SERVER_FULL, "服务器已满", clients[client_index].sequence++);
        send_message(clients[client_index].socket, &response);
        return;
    }
    
    // 检查用户名是否已存在
    if (find_client_by_username(username) != -1) {
        create_error_message(&response, ERR_USERNAME_EXISTS, "用户名已存在", clients[client_index].sequence++);
        send_message(clients[client_index].socket, &response);
        return;
    }
    
    // 保存用户名
    EnterCriticalSection(&clients_lock);
    strcpy_s(clients[client_index].username, MAX_USERNAME_LEN, username);
    LeaveCriticalSection(&clients_lock);
    
    // 发送ACK确认（per-client 序列）
    create_ack_message(&response, ntohl(msg->header.sequence), 0, "登录成功", clients[client_index].sequence++);
    send_message(clients[client_index].socket, &response);
    
    // 用户列表仅在客户端主动请求时发送（使用 /users 命令）
    // send_user_list(client_index);
    
    // 广播用户加入消息（UTF-8）
    Message broadcast_msg;
    char join_text[MAX_CONTENT_LEN];
    char sender_utf8[32];
    format_join_text_utf8(join_text, MAX_CONTENT_LEN, username);
    wide_to_utf8(L"系统", sender_utf8, sizeof(sender_utf8));
    create_text_message(&broadcast_msg, sender_utf8, join_text, server_sequence++);
    broadcast_message(&broadcast_msg, client_index);
    
    printf("[服务器] 用户 %s 已登录\n", username);
}

// 处理登出消息
void handle_logout(int client_index) {
    char username[MAX_USERNAME_LEN];
    strcpy_s(username, MAX_USERNAME_LEN, clients[client_index].username);
    
    // 广播用户离开消息（UTF-8）
    if (strlen(username) > 0) {
        Message broadcast_msg;
        char leave_text[MAX_CONTENT_LEN];
        char sender_utf8[32];
        format_leave_text_utf8(leave_text, MAX_CONTENT_LEN, username);
        wide_to_utf8(L"系统", sender_utf8, sizeof(sender_utf8));
        create_text_message(&broadcast_msg, sender_utf8, leave_text, server_sequence++);
        broadcast_message(&broadcast_msg, client_index);
    }
    
    remove_client(client_index);
}

// 处理用户主动退出（使用 /quit 命令）
void handle_user_quit(int client_index) {
    char username[MAX_USERNAME_LEN];
    strcpy_s(username, MAX_USERNAME_LEN, clients[client_index].username);
    
    // 记录用户主动退出（服务器日志）
    if (strlen(username) > 0) {
        printf("[服务器] 用户 %s 主动退出\n", username);
    }
    
    // 调用通用的登出处理
    handle_logout(client_index);
}

// 处理文本消息
void handle_text(int client_index, Message* msg) {
    Message response;
    
    // 发送ACK确认（per-client 序列）
    create_ack_message(&response, ntohl(msg->header.sequence), 0, "消息已接收", clients[client_index].sequence++);
    send_message(clients[client_index].socket, &response);
    
    // 如果是 /users 命令，直接处理，不记录日志，不广播
    if (strcmp(msg->body.text.content, "/users") == 0) {
        send_user_list(client_index);
        return;
    }
    
    // 显示消息时间戳（转换网络字节序为主机字节序）
    char time_str[64];
    uint64_t timestamp = ntohll(msg->header.timestamp);
    format_timestamp(timestamp, time_str, sizeof(time_str));
    
    printf("[%s] %s: %s\n", time_str, msg->body.text.sender, msg->body.text.content);
    
    // 广播消息给其他用户
    broadcast_message(msg, -1);  // 发送给所有人包括发送者
}

// 处理私聊消息
void handle_private_text(int client_index, Message* msg) {
    Message response;
    
    // 发送ACK确认给发送者
    create_ack_message(&response, ntohl(msg->header.sequence), 0, "私聊消息已接收", clients[client_index].sequence++);
    send_message(clients[client_index].socket, &response);
    
    // 显示消息时间戳
    char time_str[64];
    uint64_t timestamp = ntohll(msg->header.timestamp);
    format_timestamp(timestamp, time_str, sizeof(time_str));
    
    printf("[私聊] [%s] %s → %s: %s\n", time_str, 
           msg->body.private_text.sender, 
           msg->body.private_text.receiver, 
           msg->body.private_text.content);
    
    // 查找目标用户
    int target_index = find_client_by_username(msg->body.private_text.receiver);
    if (target_index == -1) {
        // 目标用户不存在，发送错误消息给发送者
        create_error_message(&response, ERR_USER_NOT_FOUND, 
                           "目标用户不在线", clients[client_index].sequence++);
        send_message(clients[client_index].socket, &response);
        return;
    }
    
    // 转发私聊消息给目标用户
    EnterCriticalSection(&clients_lock);
    if (clients[target_index].active) {
        send_message(clients[target_index].socket, msg);
    }
    LeaveCriticalSection(&clients_lock);
}

// 客户端处理线程
unsigned int __stdcall client_thread(void* param) {
    int client_index = (int)(intptr_t)param;
    SOCKET client_sock = clients[client_index].socket;
    Message msg;
    
    printf("[服务器] 新客户端连接，等待登录...\n");
    
    while (1) {
        int result = recv_message(client_sock, &msg);
        
        if (result <= 0) {
            // 连接异常断开（非主动退出）
            if (strlen(clients[client_index].username) > 0) {
                printf("[服务器] 客户端 %s 连接异常断开\n", clients[client_index].username);
            } else {
                printf("[服务器] 客户端连接断开（未登录）\n");
            }
            handle_logout(client_index);
            break;
        }
        
        // 处理消息
        switch (msg.header.type) {
            case MSG_LOGIN:
                handle_login(client_index, &msg);
                break;
                
            case MSG_LOGOUT:
                handle_user_quit(client_index);
                return 0;
                
            case MSG_TEXT:
                handle_text(client_index, &msg);
                break;
                
            case MSG_PRIVATE_TEXT:
                handle_private_text(client_index, &msg);
                break;
                
            case MSG_KEEPALIVE:
                // 回复 Keepalive（per-client 序列）
                create_keepalive_message(&msg, clients[client_index].sequence++);
                send_message(client_sock, &msg);
                break;
                
            default:
                printf("[服务器] 收到未知消息类型: %d\n", msg.header.type);
                break;
        }
    }
    
    return 0;
}

int main(int argc, char* argv[]) {
    WSADATA wsa_data;
    SOCKET listen_sock, client_sock;
    struct sockaddr_in server_addr, client_addr;
    int client_addr_len;
    int port = DEFAULT_PORT;
    
    // 设置控制台UTF-8编码支持中文
    system("chcp 65001 > nul");
    
    printf("========================================\n");
    printf("        多人聊天服务器 \n");
    printf("========================================\n\n");
    
    // 解析命令行参数
    if (argc > 1) {
        port = atoi(argv[1]);
        if (port <= 0 || port > 65535) {
            printf("错误: 无效的端口号\n");
            return 1;
        }
    }
    
    // 初始化Winsock
    if (WSAStartup(MAKEWORD(2, 2), &wsa_data) != 0) {
        printf("错误: WSAStartup 失败\n");
        return 1;
    }
    
    // 初始化服务器
    initialize_server();
    
    // 创建socket
    listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listen_sock == INVALID_SOCKET) {
        printf("错误: 创建socket失败\n");
        WSACleanup();
        return 1;
    }
    
    // 设置地址重用
    int opt = 1;
    setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, (char*)&opt, sizeof(opt));
    
    // 绑定地址
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(port);
    
    if (bind(listen_sock, (struct sockaddr*)&server_addr, sizeof(server_addr)) == SOCKET_ERROR) {
        printf("错误: 绑定端口失败\n");
        closesocket(listen_sock);
        WSACleanup();
        return 1;
    }
    
    // 监听
    if (listen(listen_sock, SOMAXCONN) == SOCKET_ERROR) {
        printf("错误: 监听失败\n");
        closesocket(listen_sock);
        WSACleanup();
        return 1;
    }
    
    printf("[服务器] 正在监听端口 %d...\n", port);
    printf("[服务器] 按 Ctrl+C 停止服务器\n\n");
    
    // 主循环：接受客户端连接
    while (1) {
        client_addr_len = sizeof(client_addr);
        client_sock = accept(listen_sock, (struct sockaddr*)&client_addr, &client_addr_len);
        
        if (client_sock == INVALID_SOCKET) {
            printf("错误: 接受连接失败\n");
            continue;
        }
        
        char client_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, INET_ADDRSTRLEN);
        printf("[服务器] 收到来自 %s:%d 的连接\n", client_ip, ntohs(client_addr.sin_port));
        
        // 添加客户端
        int client_index = add_client(client_sock);
        if (client_index == -1) {
            printf("[服务器] 服务器已满，拒绝连接\n");
            Message error_msg;
            create_error_message(&error_msg, ERR_SERVER_FULL, "服务器已满", server_sequence++);
            send_message(client_sock, &error_msg);
            closesocket(client_sock);
            continue;
        }
        
        // 创建客户端处理线程
        clients[client_index].thread = (HANDLE)_beginthreadex(NULL, 0, client_thread, 
                                                               (void*)(intptr_t)client_index, 0, NULL);
    }
    
    // 清理
    closesocket(listen_sock);
    cleanup_server();
    WSACleanup();
    
    return 0;
}

// UTF-8 / 宽字符转换辅助
static void wide_to_utf8(const wchar_t* wstr, char* out, int out_len) {
    if (!wstr || !out || out_len <= 0) return;
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out, out_len, NULL, NULL);
}
static int utf8_to_wide(const char* u8, wchar_t* out, int out_len) {
    if (!u8 || !out || out_len <= 0) return 0;
    int n = MultiByteToWideChar(CP_UTF8, 0, u8, -1, out, out_len);
    if (n <= 0) return 0;
    return n;
}
static void format_join_text_utf8(char* out, int out_len, const char* username_utf8) {
    wchar_t wname[64];
    if (!utf8_to_wide(username_utf8, wname, 64)) {
        snprintf(out, out_len, "*** %s 加入了聊天室 ***", username_utf8);
        return;
    }
    wchar_t wmsg[256];
    swprintf(wmsg, 255, L"*** %ls 加入了聊天室 ***", wname);
    wide_to_utf8(wmsg, out, out_len);
}
static void format_leave_text_utf8(char* out, int out_len, const char* username_utf8) {
    wchar_t wname[64];
    if (!utf8_to_wide(username_utf8, wname, 64)) {
        snprintf(out, out_len, "*** %s 离开了聊天室 ***", username_utf8);
        return;
    }
    wchar_t wmsg[256];
    swprintf(wmsg, 255, L"*** %ls 离开了聊天室 ***", wname);
    wide_to_utf8(wmsg, out, out_len);
}
