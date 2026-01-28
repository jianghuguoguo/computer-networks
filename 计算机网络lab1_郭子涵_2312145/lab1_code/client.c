#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <process.h>
#include <conio.h>
#include "protocol.h"
#include <windows.h>
#include <stdarg.h>
#include<time.h>

#pragma comment(lib, "ws2_32.lib")

#define DEFAULT_SERVER "127.0.0.1"
#define DEFAULT_PORT 8888
#define KEEPALIVE_INTERVAL 30000      // Keepalive 间隔：30秒
#define ACK_TIMEOUT 3000              // 等待登录 ACK 的超时（ms）

// 函数声明
unsigned int __stdcall receive_thread(void* param);
unsigned int __stdcall keepalive_thread(void* param);
int connect_to_server(const char* server_ip, int port);
int login_to_server(const char* user);
void print_message(const char* format, ...);
void cleanup_connection();
void generate_random_username(char* buffer, size_t buffer_size);

// 全局变量
SOCKET client_sock = INVALID_SOCKET;
char username[MAX_USERNAME_LEN];
uint32_t client_sequence = 0;
volatile int connected = 0;
volatile int logged_in = 0;
volatile int user_quit = 0;  // 用户主动退出标志
HANDLE recv_thread = NULL;
HANDLE keepalive_handle = NULL; // Keepalive Thread 句柄
CRITICAL_SECTION console_lock;

// 登录等待同步
volatile int login_ack_received = 0;       // 接收线程设置为 1 表示收到了登录 ACK
volatile uint32_t login_expected_seq = 0; // 保存发送的登录序列号以便匹配 ACK
volatile int login_error_code = 0;        // 登录错误代码（0=无错误）

// Windows 控制台 UTF-8 输出与输入支持
static void console_write_utf8(const char* s) {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut == INVALID_HANDLE_VALUE) { fputs(s, stdout); return; }
    int wlen = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (wlen <= 0) { fputs(s, stdout); return; }
    wchar_t* wbuf = (wchar_t*)malloc(sizeof(wchar_t) * wlen);
    if (!wbuf) { fputs(s, stdout); return; }
    MultiByteToWideChar(CP_UTF8, 0, s, -1, wbuf, wlen);
    DWORD written = 0;
    WriteConsoleW(hOut, wbuf, (DWORD)(wlen - 1), &written, NULL);
    free(wbuf);
}

static int read_line_utf8(char* out, int maxlen) {
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    if (hIn == INVALID_HANDLE_VALUE) {
        // 回退到 fgets
        if (fgets(out, maxlen, stdin) == NULL) return 0;
    } else {
        wchar_t wbuf[1024];
        DWORD read = 0;
        if (!ReadConsoleW(hIn, wbuf, 1023, &read, NULL) || read == 0) return 0;
        wbuf[read] = L'\0';
        // 去除末尾的\r\n
        size_t wl = wcslen(wbuf);
        while (wl > 0 && (wbuf[wl - 1] == L'\r' || wbuf[wl - 1] == L'\n')) { wbuf[--wl] = L'\0'; }
        int len = WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, out, maxlen, NULL, NULL);
        if (len <= 0) return 0;
    }
    // 统一去除末尾换行
    out[strcspn(out, "\n")] = '\0';
    return 1;
}

// 统计变量
uint32_t sent_messages = 0;
uint32_t received_messages = 0;
uint32_t lost_packets = 0;
uint32_t last_received_seq = 0;
uint32_t last_seq_server = 0;  // 服务器侧产生的序列：ACK/ERROR/USER_LIST/KEEPALIVE
uint32_t last_seq_self = 0;    // 客户端自身TEXT回显的序列

// 自身文本序列队列（避免与 Keepalive 等序列跳跃导致误判）
static uint32_t self_text_seq_queue[128];
static int self_q_head = 0, self_q_tail = 0;
static void self_seq_push(uint32_t seq) {
    int next_tail = (self_q_tail + 1) % 128;
    if (next_tail != self_q_head) { self_text_seq_queue[self_q_tail] = seq; self_q_tail = next_tail; }
}
static uint32_t self_seq_pop(void) {
    if (self_q_head == self_q_tail) return 0; // 空
    uint32_t v = self_text_seq_queue[self_q_head];
    self_q_head = (self_q_head + 1) % 128;
    return v;
}

// 打印消息（线程安全，UTF-8 -> 控制台）
void print_message(const char* format, ...) {
    EnterCriticalSection(&console_lock);
    char buf[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(buf, sizeof(buf), format, args);
    va_end(args);
    console_write_utf8(buf);
    LeaveCriticalSection(&console_lock);
}

// 丢包检测辅助
static void track_loss(uint32_t* last_seq, uint32_t current_seq) {
    if (*last_seq != 0) {
        if (current_seq > *last_seq + 1) {
            uint32_t lost = current_seq - *last_seq - 1;
            lost_packets += lost;
            print_message("[警告] 检测到丢包！丢失 %u 个数据包\n", (unsigned)lost);
        }
    }
    *last_seq = current_seq;
}

// 接收消息线程
unsigned int __stdcall receive_thread(void* param) {
    Message msg;
    int keepalive_started = 0;

    while (connected) {
        int result = recv_message(client_sock, &msg);

        if (result <= 0) {
            if (!user_quit) {
                print_message("\n[系统] 与服务器的连接已断开\n");
            }
            connected = 0;
            logged_in = 0;
            break;
        }

        received_messages++;
        uint32_t current_seq = ntohl(msg.header.sequence);

        switch (msg.header.type) {
            case MSG_ACK: {
                track_loss(&last_seq_server, current_seq);
                uint8_t status = msg.body.ack.status;
                uint32_t ack_seq = ntohl(msg.body.ack.ack_seq);

                // 如果这是登录 ACK（匹配 login_expected_seq），通知 login 成功
                if (!login_ack_received && ack_seq == login_expected_seq) {
                    login_ack_received = 1;   // 通知 login 等待方
                    logged_in = 1;            // 表示已经登录成功
                    // 由接收线程负责启动 Keepalive Thread，避免重复启动
                    if (!keepalive_started) {
                        uintptr_t th = _beginthreadex(NULL, 0, keepalive_thread, NULL, 0, NULL);
                        if (th != 0) {
                            keepalive_handle = (HANDLE)th;
                            keepalive_started = 1;
                        }
                    }
                }

                if (status != 0) {
                    print_message("[错误] %s\n", msg.body.ack.message);
                }
                break;
            }

            case MSG_ERROR: {
                track_loss(&last_seq_server, current_seq);
                uint16_t error_code = ntohs(msg.body.error.error_code);
                
                // 如果是登录错误，保存错误代码
                if (!logged_in && error_code >= 100 && error_code <= 103) {
                    login_error_code = error_code;
                }
                
                print_message("[错误 %d] %s\n", error_code, msg.body.error.description);
                break;
            }

            case MSG_TEXT: {
                // 如果是自己发送的消息回显，清空队列但不检测丢包
                // （因为服务器转发时保持原序列号，无法准确检测）
                if (strcmp(msg.body.text.sender, username) == 0) {
                    self_seq_pop();  // 清空期望队列
                }
                char time_str[64];
                uint64_t timestamp = ntohll(msg.header.timestamp);
                format_timestamp(timestamp, time_str, sizeof(time_str));
                print_message("[%s] %s: %s\n", time_str, msg.body.text.sender, msg.body.text.content);
                break;
            }

            case MSG_PRIVATE_TEXT: {
                // 接收私聊消息
                char time_str[64];
                uint64_t timestamp = ntohll(msg.header.timestamp);
                format_timestamp(timestamp, time_str, sizeof(time_str));
                print_message("[私聊] [%s] %s → 你: %s\n", 
                            time_str, 
                            msg.body.private_text.sender, 
                            msg.body.private_text.content);
                break;
            }

            case MSG_USER_LIST: {
                track_loss(&last_seq_server, current_seq);
                uint16_t count = ntohs(msg.body.user_list.count);
                if (count > MAX_USERS) count = MAX_USERS;
                print_message("\n===== 在线用户列表 (%d) =====\n", count);
                for (int i = 0; i < count; i++) {
                    if (msg.body.user_list.users[i][0] == '\0') continue;
                    print_message("  %d. %s\n", i + 1, msg.body.user_list.users[i]);
                }
                print_message("=============================\n\n");
                break;
            }

            case MSG_KEEPALIVE:
                track_loss(&last_seq_server, current_seq);
                break;

            default:
                // 只在连接正常时打印警告（连接断开时可能收到损坏的数据）
                if (connected) {
                    print_message("[警告] 收到未知消息类型: %d\n", msg.header.type);
                }
                break;
        }
    }

    return 0;
}

// Keepalive Thread - 定期发送 Keepalive 消息以维持连接
unsigned int __stdcall keepalive_thread(void* param) {
    Message msg;

    while (connected && logged_in) {
        Sleep(KEEPALIVE_INTERVAL);

        if (connected && logged_in) {
            create_keepalive_message(&msg, client_sequence++);
            if (send_message(client_sock, &msg) < 0) {
                print_message("[系统] 发送 Keepalive 消息失败\n");
                connected = 0;
                break;
            }
            sent_messages++;
        }
    }

    return 0;
}

// 连接到服务器
int connect_to_server(const char* server_ip, int port) {
    struct sockaddr_in server_addr;

    // 创建socket
    client_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (client_sock == INVALID_SOCKET) {
        printf("错误: 创建socket失败\n");
        return 0;
    }

    // 设置服务器地址
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);
    inet_pton(AF_INET, server_ip, &server_addr.sin_addr);

    // 连接到服务器
    printf("正在连接到 %s:%d...\n", server_ip, port);
    if (connect(client_sock, (struct sockaddr*)&server_addr, sizeof(server_addr)) == SOCKET_ERROR) {
        printf("错误: 连接服务器失败\n");
        closesocket(client_sock);
        client_sock = INVALID_SOCKET;
        return 0;
    }

    printf("已连接到服务器!\n\n");
    connected = 1;

    // 创建接收线程
    uintptr_t th = _beginthreadex(NULL, 0, receive_thread, NULL, 0, NULL);
    if (th == 0) {
        printf("错误: 创建接收线程失败\n");
        closesocket(client_sock);
        client_sock = INVALID_SOCKET;
        connected = 0;
        return 0;
    }
    recv_thread = (HANDLE)th;

    return 1;
}

// 清理当前连接
void cleanup_connection() {
    if (keepalive_handle != NULL) {
        CloseHandle(keepalive_handle);
        keepalive_handle = NULL;
    }
    
    if (recv_thread != NULL) {
        CloseHandle(recv_thread);
        recv_thread = NULL;
    }
    
    if (client_sock != INVALID_SOCKET) {
        closesocket(client_sock);
        client_sock = INVALID_SOCKET;
    }
    
    connected = 0;
    logged_in = 0;
}

// 登录到服务器（改造：返回错误代码，0=超时，1=成功，>100=服务器错误）
int login_to_server(const char* user) {
    Message msg;

    strcpy_s(username, MAX_USERNAME_LEN, user);

    // 准备要匹配的登录序列号
    login_expected_seq = client_sequence; // 登录将使用此序列号
    create_login_message(&msg, username, client_sequence++);
    login_ack_received = 0; // 清零标志
    login_error_code = 0;   // 清零错误代码

    if (send_message(client_sock, &msg) < 0) {
        printf("错误: 发送登录消息失败\n");
        return 0;
    }

    sent_messages++;

    // 等待登录确认（由接收线程设置 login_ack_received），超时则认为失败
    int waited = 0;
    const int step = 50; // 50ms 轮询
    while (waited < ACK_TIMEOUT) {
        if (!connected) return 0; // 连接中断
        
        // 检查是否收到错误消息
        if (login_error_code > 0) {
            return login_error_code; // 返回错误代码
        }
        
        if (login_ack_received) {
            // 成功（接收线程会把 logged_in 设置为 1 并启动心跳线程）
            return 1;
        }
        Sleep(step);
        waited += step;
    }

    // 超时未收到登录 ACK
    printf("错误: 登录超时（未收到服务器确认）\n");
    return 0;
}

// 发送文本消息
void send_text_message(const char* text) {
    if (!connected || !logged_in) {
        print_message("[系统] 未连接到服务器或未登录\n");
        return;
    }

    Message msg;
    
    // 检查是否是私聊消息（格式：@用户名 消息内容）
    if (text[0] == '@') {
        // 解析私聊命令
        char receiver[MAX_USERNAME_LEN];
        char content[MAX_CONTENT_LEN];
        
        // 查找第一个空格
        const char* space = strchr(text + 1, ' ');
        if (space == NULL || space == text + 1) {
            print_message("[系统] 私聊格式错误，正确格式: @用户名 消息内容\n");
            return;
        }
        
        // 提取接收者用户名
        size_t username_len = space - (text + 1);
        if (username_len >= MAX_USERNAME_LEN) {
            print_message("[系统] 用户名过长\n");
            return;
        }
        strncpy_s(receiver, MAX_USERNAME_LEN, text + 1, username_len);
        receiver[username_len] = '\0';
        
        // 提取消息内容（跳过空格）
        strncpy_s(content, MAX_CONTENT_LEN, space + 1, _TRUNCATE);
        
        // 创建并发送私聊消息
        create_private_text_message(&msg, username, receiver, content, client_sequence++);
        self_seq_push(ntohl(msg.header.sequence));
        
        if (send_message(client_sock, &msg) < 0) {
            print_message("[系统] 发送私聊消息失败\n");
            connected = 0;
            return;
        }
        
        // 显示发送的私聊消息
        char time_str[64];
        format_timestamp(ntohll(msg.header.timestamp), time_str, sizeof(time_str));
        print_message("[私聊] [%s] 你 → %s: %s\n", time_str, receiver, content);
        
        sent_messages++;
        return;
    }
    
    // 普通公开消息
    create_text_message(&msg, username, text, client_sequence++);
    // 记录本次文本消息的序列，用于与回显匹配（使用网络序转主机序时注意）
    self_seq_push(ntohl(msg.header.sequence));

    if (send_message(client_sock, &msg) < 0) {
        print_message("[系统] 发送消息失败\n");
        connected = 0;
        return;
    }

    sent_messages++;
}

// 生成随机用户名
void generate_random_username(char* buffer, size_t buffer_size) {
    const char* adjectives[] = {
        "Happy", "Lucky", "Smart", "Cool", "Brave",
        "Swift", "Bright", "Quick", "Clever", "Mighty",
        "Silent", "Golden", "Silver", "Crystal", "Azure"
    };
    const char* nouns[] = {
        "Tiger", "Eagle", "Dragon", "Phoenix", "Wolf",
        "Lion", "Hawk", "Bear", "Fox", "Panda",
        "Dolphin", "Falcon", "Shark", "Owl", "Raven"
    };
    
    int adj_count = sizeof(adjectives) / sizeof(adjectives[0]);
    int noun_count = sizeof(nouns) / sizeof(nouns[0]);
    
    // 使用当前时间作为随机种子
    srand((unsigned int)time(NULL));
    
    int adj_index = rand() % adj_count;
    int noun_index = rand() % noun_count;
    int number = rand() % 1000; // 0-999 的随机数
    
    snprintf(buffer, buffer_size, "%s%s%d", 
             adjectives[adj_index], nouns[noun_index], number);
}

// 显示帮助信息
void display_help() {
    printf("\n===== 命令帮助 =====\n");
    printf("  /help    - 显示此帮助信息\n");
    printf("  /users   - 显示在线用户列表\n");
    printf("  /stats   - 显示连接统计信息\n");
    printf("  /quit    - 退出聊天室\n");
    printf("  其他输入 - 发送聊天消息(@用户名 消息内容，可以实现私聊)\n");
    printf("====================\n\n");
}

int main(int argc, char* argv[]) {
    WSADATA wsa_data;
    char server_ip[64] = DEFAULT_SERVER;
    int port = DEFAULT_PORT;
    char input[MAX_CONTENT_LEN];

    // 设置控制台UTF-8编码支持中文
    system("chcp 65001 > nul");

    printf("========================================\n");
    printf("        多人聊天客户端\n");
    printf("========================================\n\n");

    // 初始化 console lock
    InitializeCriticalSection(&console_lock);

    // 解析命令行参数
    if (argc > 1) {
        strncpy_s(server_ip, sizeof(server_ip), argv[1], _TRUNCATE);
    }
    if (argc > 2) {
        port = atoi(argv[2]);
        if (port <= 0 || port > 65535) {
            printf("错误: 无效的端口号\n");
            DeleteCriticalSection(&console_lock);
            return 1;
        }
    }

    // 初始化Winsock
    if (WSAStartup(MAKEWORD(2, 2), &wsa_data) != 0) {
        printf("错误: WSAStartup 失败\n");
        DeleteCriticalSection(&console_lock);
        return 1;
    }

    // 连接到服务器
    if (!connect_to_server(server_ip, port)) {
        printf("无法连接到服务器，程序退出\n");
        WSACleanup();
        DeleteCriticalSection(&console_lock);
        return 1;
    }

    // 输入用户名并登录（循环直到成功）
    int login_result = 0;
    while (1) {
        printf("请输入用户名: ");
        if (!read_line_utf8(username, MAX_USERNAME_LEN)) {
            WSACleanup();
            DeleteCriticalSection(&console_lock);
            return 1;
        }
        username[strcspn(username, "\n")] = '\0';  // 移除换行符

        // 如果用户名为空，自动生成随机用户名
        if (strlen(username) == 0) {
            generate_random_username(username, MAX_USERNAME_LEN);
            printf("已自动生成用户名: %s\n", username);
        }

        // 尝试登录
        login_result = login_to_server(username);
        
        if (login_result == 1) {
            // 登录成功
            break;
        } else if (login_result == ERR_USERNAME_EXISTS) {
            // 用户名已存在，提示重新输入
            printf("\n[提示] 用户名 '%s' 已被使用，请尝试其他用户名\n\n", username);
            continue;
        } else if (login_result == ERR_USERNAME_INVALID) {
            // 用户名无效，提示重新输入
            printf("\n[提示] 用户名无效，请重新输入\n\n");
            continue;
        } else if (login_result == ERR_SERVER_FULL) {
            // 服务器已满
            printf("\n[错误] 服务器已满，请稍后再试\n");
            printf("[系统] 是否继续等待？(y/n): ");
            
            char choice[10];
            if (read_line_utf8(choice, sizeof(choice))) {
                if (choice[0] == 'y' || choice[0] == 'Y') {
                    printf("[系统] 等待5秒后重试...\n");
                    Sleep(5000);
                    continue;
                }
            }
            
            // 用户选择退出
            closesocket(client_sock);
            client_sock = INVALID_SOCKET;
            WSACleanup();
            DeleteCriticalSection(&console_lock);
            return 1;
        } else {
            // 其他错误（超时或连接断开）
            printf("登录失败\n");
            closesocket(client_sock);
            client_sock = INVALID_SOCKET;
            WSACleanup();
            DeleteCriticalSection(&console_lock);
            return 1;
        }
    }

    printf("登录成功! 欢迎 %s\n", username);
    display_help();
    printf("开始聊天 (输入 /help 查看命令):\n\n");

    // 主循环：读取用户输入
    while (connected && logged_in) {
        printf("> ");
        if (!read_line_utf8(input, MAX_CONTENT_LEN)) {
            break;
        }

        if (strlen(input) == 0) {
            continue;
        }

        // 处理命令
        if (strcmp(input, "/quit") == 0) {
            user_quit = 1;  // 设置用户主动退出标志
            Message msg;
            create_logout_message(&msg, client_sequence++);
            send_message(client_sock, &msg);
            sent_messages++;
            printf("正在退出...\n");
            break;
        } else if (strcmp(input, "/help") == 0) {
            display_help();
        } else if (strcmp(input, "/users") == 0) {
            // 发送用户列表请求（使用特殊格式，服务器识别后不记录）
            Message msg;
            create_text_message(&msg, username, "/users", client_sequence++);
            if (send_message(client_sock, &msg) < 0) {
                print_message("[系统] 发送用户列表请求失败\n");
            } else {
                sent_messages++;
            }
        } else if (strcmp(input, "/stats") == 0) {
            // 计算统计信息
            uint32_t total_expected = received_messages + lost_packets;
            double loss_rate = (total_expected > 0) ? (lost_packets * 100.0 / total_expected) : 0.0;
            
            print_message("\n===== 连接统计 =====\n");
            print_message("  发送消息: %u\n", sent_messages);
            print_message("  接收消息: %u\n", received_messages);
            print_message("  丢失数据包: %u\n", lost_packets);
            print_message("  应收消息总数: %u\n", total_expected);
            print_message("  丢包率: %.2f%%\n", loss_rate);
            print_message("====================\n\n");
        } else {
            // 发送普通文本消息（UTF-8）
            send_text_message(input);
        }
    }

    // 清理：等待线程自然退出（或可强制终止）
    Sleep(500);
    if (recv_thread) CloseHandle(recv_thread);
    if (keepalive_handle) CloseHandle(keepalive_handle);
    if (client_sock != INVALID_SOCKET) closesocket(client_sock);
    WSACleanup();

    DeleteCriticalSection(&console_lock);

    printf("\n再见!\n");

    return 0;
}
