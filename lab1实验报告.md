## 实验要求

1. 设计聊天协议，并给出聊天协议的完整说明。

2. 利用C或C++语言，使用基本的Socket函数进行程序编写，不允许使用CSocket等封装后的类。

3. 程序应有基本的对话界面，但可以不是图形界面。程序应有正常的退出方式。

4. 完成的程序应能支持英文和中文聊天。

5. 采用多线程，支持多人聊天。

6. 编写的程序应结构清晰，具有较好的可读性。

7. 在实验中观察是否有数据包的丢失，提交程序源码、可执行代码和实验报告。


## 实验原理

​	本实验实现了一个基于TCP的客户端-服务器架构多人聊天系统，总体实验流程图如图1所示。传输层采用TCP协议确保可靠的字节流传输，应用层则使用自定义二进制消息协议，包括固定头部和可变消息体，**支持登录、文本、私聊、ACK、ERROR、Keepalive等多种类型**。服务器端采用经典的监听套接字模型：通过socket()创建监听socket，bind()绑定端口，listen()开始监听，然后在主循环中accept()阻塞等待新连接，每次成功返回一个新的已连接socket，并为该conn启动一个独立处理线程，该线程负责循环接收和处理来自该客户端的消息，退出时关闭conn。监听socket与各conn区分开，仅在服务器整体关闭时才关闭。客户端则包含主线程处理用户输入、接收线程循环接收服务器消息，以及Keepalive线程定期发送心跳包以维持连接健康。

​	<img src="D:\大三上课程\计算机网络\lab1\assets\image-20251107173821181.png" alt="image-20251107173821181" style="zoom:42%;" />

<center><b>图1 基于TCP协议的SOCKET编程总流程

​	系统启动后，客户端通过socket()和connect()建立TCP连接，连接成功后立即发送MSG_LOGIN消息，服务器在handle_login()函数中验证用户名非空、检查服务器容量、确认用户名不重复，若验证通过则在共享的clients[]数组中登记该用户并发送MSG_ACK确认，随后广播"用户加入"的系统消息给其他在线用户，建立完整的会话。

​	普通群聊消息处理采用**广播机制**：客户端构造MSG_TEXT消息（包含发送者、内容、时间戳、序列号）并发送，服务器接收后记录日志、可返回ACK确认，然后遍历在线clients[]数组，将消息逐一转发给所有其他客户端（broadcast_message()函数），接收端格式化时间戳后显示规定的格式信息。

​	同时本实验还实现了**私聊功能**。通过**"@用户名 消息内容"**的输入格式实现：客户端主线程检测到以'@'开头的输入后，解析出目标用户名和消息内容，构造MSG_PRIVATE_TEXT 消息发送到服务器。**服务器在 handle_private_text 函数中首先向发送者返回ACK确认**，然后在clients[]中**查找目标用户**，若目标不在线则返回ERR_USER_NOT_FOUND 错误消息给发送者；若在线则**仅将消息转发给目标用户的socket**（点对点传输），并在服务器日志记录"[私聊] 时间 发送者 → 接收者: 内容"。接收端显示格式为"[私聊] [时间] 发送者 → 你: 内容"，确保**消息仅在发送者和接收者之间可见。**

<img src="assets/image-20251108195350235.png" alt="image-20251108195350235" style="zoom:65%;" />

<center><b>图2 私聊机制的流程图

​	Keepalive机制用于检测连接存活：客户端每30秒发送MSG_KEEPALIVE消息，服务器可回复确认或仅接收以维持连接。若接收线程的recv()返回小于等于0或Keepalive超时，系统判定为断开并执行清理。主动退出时，客户端发送MSG_LOGOUT，服务器handle_logout()广播离开通知并记录"用户X主动退出"，然后释放资源；异常断连则记录"连接异常断开"，清理socket、线程句柄，并从clients[]中移除用户名以避免重连冲突。所有资源清理必须确保socket关闭、线程结束，并广播系统离线消息。

​	并发控制是系统核心：对**共享结构clients[]和全局序列号的访问必须在临界区（EnterCriticalSection/LeaveCriticalSection）保护下进行**，避免竞态条件。发送消息实现send_all()循环确保短写被补足，接收则保证完整读取消息头和体并进行**字节序转换**。常见防护包括登录时检查用户名重复和服务器容量超限（返回ERR_SERVER_FULL）、重连时避免多个线程竞争同一socket。

<div style="page-break-after: always; break-after: page;"></div>

## 协议设计(protocol.h)

​	这个协议是为基于TCP的多人聊天系统设计的，支持登录、登出、群聊、私聊、用户列表、错误处理和连接保持。消息采用固定头+可变体格式，便于解析。服务器管理用户（限20人），客户端通过序列号和确认确保可靠性。

###  定义消息类型、常量与错误码

**定义消息类型。**这里定义了协议中各种消息的类型码，使用十六进制常量（从0x01开始）。每个类型对应一种操作，这些类型码存储在消息头的 type 字段中，帮助接收方解析消息。

```c#
#define MSG_LOGIN       0x01    // 登录消息
#define MSG_LOGOUT      0x02    // 登出消息
#define MSG_TEXT        0x03    // 文本消息
#define MSG_USER_LIST   0x04    // 用户列表
#define MSG_ACK         0x05    // 确认消息
#define MSG_ERROR       0x06    // 错误消息
#define MSG_HEARTBEAT   0x07    // 心跳消息
#define MSG_PRIVATE_TEXT 0x08   // 私聊消息
```

**定义常量。**这些是协议中的限制常量，确保消息大小可控，避免缓冲区溢出：

```c#
#define MAX_USERNAME_LEN    32//用户名最大长度32字节
#define MAX_CONTENT_LEN     480//聊天内容最大480字节
#define MAX_USERS           20//服务器支持的最大同时在线用户20人
#define MAX_MESSAGE_LEN     64//ACK消息中的附加消息最大64字节
#define MAX_ERROR_DESC      128//错误描述最大128字节
#define MAX_BODY_LEN        1024// 计算最大消息体长度（UserListMessage 最大：2 + 20*32 = 642 字节）
```

**定义错误码。**协议层面的错误编号，用ERROR消息体或ACK的 status/message 返回对端。

```apl
#define ERR_USERNAME_EXISTS     100//用户名已存在（登录时冲突）
#define ERR_USERNAME_INVALID    101//用户名无效（可能格式错误或非法字符）
#define ERR_SERVER_FULL         102//服务器已满（达到MAX_USERS）
#define ERR_MESSAGE_FORMAT      103//消息格式错误（解析失败）
#define ERR_USER_NOT_FOUND      104//用户未找到（私聊或操作目标不存在）
```

### 消息头结构

首先是 **编译器指令（pragma）**，用来控制**结构体的内存对齐方式**。C 编译器为了让 CPU 高效访问数据，会默认给结构体字段之间**插入填充字节 (padding)**。

 **#pragma pack(push, 1)** 强制“无填充”，把当前对齐方式保存，并启用 1 字节对齐。MessageHeader各个字段含义如注释所示。

```c#
#pragma pack(push, 1)
typedef struct {
    uint8_t  type;          // 消息类型
    uint8_t  reserved;      // 保留字段
    uint16_t length;        // 消息体长度（网络字节序）
    uint32_t sequence;      // 序列号（网络字节序）
    uint64_t timestamp;     // 时间戳（网络字节序，毫秒）
} MessageHeader;
```

### 各种消息体结构

这些是特定消息类型的体结构。最后代码\#pragma pack(pop) 表示恢复默认打包。

```c#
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
```

### 完整消息结构

​	这是一个联合体，允许根据消息类型访问不同结构，节省内存。协议实现约定：**发送时** header 的 multi-byte 字段需先转换为**网络字节序**；**接收后**，recv_message() 已把 header 和常用 body 的多字节字段转换回**主机字节序**，调用方可直接使用这些字段。

```c
typedef struct {// recv_message返回的 Message 中，所有多字节字段已转换为主机字节序
    MessageHeader header;//固定头
    union {
        LoginMessage    login;
        TextMessage     text;
        PrivateTextMessage private_text;
        UserListMessage user_list;
        AckMessage      ack;
        ErrorMessage    error;
        uint8_t         raw[1024];// 原始数据缓冲区（增大以容纳最大消息体，如用户列表）
    } body;
} Message;
```

### 工具函数声明

```c#
uint64_t get_timestamp_ms();                   // 获取当前时间戳（毫秒）
void format_timestamp(uint64_t timestamp, char* buffer, size_t size);  // 格式化时间戳
uint64_t htonll(uint64_t value);              // 主机字节序转网络字节序（64位）
uint64_t ntohll(uint64_t value);              // 网络字节序转主机字节序（64位）
```

### 消息构造函数

​	这些函数负责初始化 Message 结构：设置头中的类型、长度、序列号、时间戳（自动生成），填充体字段。例如，create_login_message() 设置类型为MSG_LOGIN，体为用户名，计算长度。同时所有函数都需要序列号 seq，用于跟踪。

```c#
void create_login_message(Message* msg, const char* username, uint32_t seq);
void create_logout_message(Message* msg, uint32_t seq);
void create_text_message(Message* msg, const char* sender, const char* content, uint32_t seq);
void create_private_text_message(Message* msg, const char* sender, const char* receiver, const char* content, uint32_t seq);
void create_user_list_message(Message* msg, char users[][MAX_USERNAME_LEN], int count, uint32_t seq);
void create_ack_message(Message* msg, uint32_t ack_seq, uint8_t status, const char* message, uint32_t seq);
void create_error_message(Message* msg, uint16_t error_code, const char* description, uint32_t seq);
void create_keepalive_message(Message* msg, uint32_t seq);
```

<div style="page-break-after: always; break-after: page;"></div>

## 协议实现（protocol.c）

​	protocol.c实现了协议的工具函数（时间/字节序）、一组用于构造各类消息的 create\_*\_message() 函数、以及用于可靠发送/接收消息的 send_all()、send_message() 和 recv_message()。总体目标是把 Message（16 字节 header + 可变 body）序列化到 socket 并从 socket 反序列化回来。

### 工具函数
```c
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
```
​	**get_timestamp_ms()函数**获取当前系统时间戳（毫秒级）。使用Windows的 \_ftime64_s 函数填充 _timeb 结构，将秒转换为毫秒并添加毫秒部分。用于消息头的时间戳字段。

​	**format_timestamp()函数**将毫秒时间戳转换为人类可读的字符串格式（如 "YYYY-MM-DD HH:MM:SS.mmm"）。使用 localtime_s 获取本地时间，并用 snprintf 格式化输出到缓冲区。用于日志或显示目的。

​	**htonll()函数**将64位整数从主机字节序转换为网络字节序（大端序）。检查系统是否小端，如果是，则交换高低32位并使用 htonl 转换；否则直接返回。确保跨平台兼容。

​	**ntohll()函数**相反的操作，将网络字节序转换为主机字节序。类似逻辑，用于接收消息时转换。

### 消息创建函数（登录、登出、文本、私聊）
```c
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
```
​	这些函数用于构建特定类型的消息结构。每个函数首先用 `memset` 清零整个 `Message` 结构，确保无垃圾数据。通用步骤为：

1. 首先，设置消息头（类型、保留字段=0、长度转换为网络字节序、序列号转换为网络字节序、当前时间戳转换为网络字节序）。
2. 调用create_login_message()函数为登录消息设置用户名，使用 strncpy_s 安全复制。
3. 调用create_logout_message()函数，登出消息无体，长度为0。
4. 调用create_text_message()函数：群聊消息，复制发送者和内容。
5. 调用create_private_text_message()函数私聊消息，额外复制接收者。
6. 所有字符串复制使用 _TRUNCATE 标志，确保不超过最大长度。

### 消息创建函数（用户列表、确认、错误、心跳）
```c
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
```
继续消息构建逻辑，与前述类似。

**create_user_list_message()函数：**设置用户数（转换为网络字节序），循环复制用户名数组（限MAX_USERS）。

**create_ack_message()函数：**确认消息，设置被确认的序列号（网络字节序）、状态（0成功/1失败）和可选消息字符串。

**create_error_message()函数：**错误消息，设置错误码（网络字节序）和描述字符串。

**create_keepalive_message()函数：**心跳消息无体，长度为0，用于保持连接。

### 发送和接收函数
```c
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
// 发送消息（使用 send_all 处理短写问题）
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
```
​	send_message()函数发送完整消息。先用 send_all 发送头；然后根据头中长度（转换回主机序）发送体。返回总发送字节数或-1。

​	这里的send_all()为辅助函数，确保所有数据发送完毕。处理TCP的“短写”问题（send可能只发部分数据），循环调用send直到完成或错误。返回发送字节数或-1。

​	recv_message()函数接收消息。先清零结构，循环接收头直到完整，然后根据头长度接收体，检查不超过MAX_BODY_LEN以防溢出。返回总接收字节数，或<=0表示错误/关闭。

<div style="page-break-after: always; break-after: page;"></div>

## 客户端实现（client.c）

​	client.c 是一个 **主线程（UI/输入/发送） + 接收线程（receive_thread） + 保活线程（keepalive_thread）** 的并发客户端。**主线程负责：**启动/初始化、连接到服务器、登录交互、读取用户输入并发送消息（公开/私聊）、显示帮助与统计、退出与资源清理。**接收线程负责：**阻塞接收所有来自服务器的消息（ACK、ERROR、TEXT、PRIVATE_TEXT、USER_LIST、KEEPALIVE 等），基于消息类型分发处理、维护统计、在必要时启动保活线程或触发重连。**保活线程负责：**周期性发送 keepalive 以维持服务器上的会话状态。同时，客户端使用 protocol.c 的 create\_*\_message() 、 send_message() 和 recv_message() API 序列化与反序列化消息。

### 宏定义与全局变量

```c#
#define DEFAULT_SERVER "127.0.0.1"
#define DEFAULT_PORT 8888
#define KEEPALIVE_INTERVAL 30000      // Keepalive 间隔：30秒
#define ACK_TIMEOUT 3000              // 等待登录 ACK 的超时（ms）

SOCKET client_sock = INVALID_SOCKET;//客户端TCP套接字，初始为无效
char username[MAX_USERNAME_LEN];//当前用户名缓冲区
uint32_t client_sequence = 0;//客户端消息序列号，从0开始递增。
volatile int connected = 0;//连接状态标志
volatile int logged_in = 0;//登录状态标志
volatile int user_quit = 0;  //用户主动退出标志，用于区分正常退出和断开
HANDLE recv_thread = NULL;//接收线程句柄
HANDLE keepalive_handle = NULL; // Keepalive Thread 句柄
CRITICAL_SECTION console_lock;//临界区，用于线程安全控制台输出
// 登录等待同步
volatile int login_ack_received = 0;       // 接收线程设置为 1 表示收到了登录 ACK
volatile uint32_t login_expected_seq = 0; // 保存发送的登录序列号以便匹配 ACK
volatile int login_error_code = 0;        // 登录错误代码（0=无错误）
```

### 控制台 UTF-8 I/O 辅助函数

​	这里console_write_utf8()函数是将UTF-8字符串转换为宽字符（Unicode），使用WriteConsoleW输出到Windows控制台，支持中文等非ASCII字符。失败时回退到fputs。

​	read_line_utf8()函数从控制台读取宽字符输入，转换为UTF-8存储到缓冲区。去除末尾换行符，支持最大1023宽字符。失败时回退到fgets。这些函数确保程序在Windows下正确处理UTF-8编码。

```c#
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
```

### 统计变量和序列队列

​	定义统计变量：跟踪发送消息数 sent_messages、接收消息数 received_messages、丢失包数 lost_packets、最后接收序列 last_received_seq、服务器序列 last_seq_server、自身文本序列 last_seq_self。用于**/stats命令显示丢包率**等。

​	**序列队列为环形队列（大小128）存储自身文本消息序列号。**self_seq_push() 函数添加序列（避免溢出）、self_seq_pop() 函数取出。用于区分自身消息回显和心跳序列，防止误判丢包。

```c#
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
```

### print_message 函数：线程安全的控制台打印

线程安全打印函数，使用临界区保护。格式化字符串到缓冲区，然后调用console_write_utf8() 函数输出。支持可变参数，如printf。

```c#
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
```

### track_loss 函数：基于序列号的丢包检测

检测序列号跳跃（current_seq > last_seq + 1），计算丢失包数并更新lost_packets，打印警告。用于服务器消息（如ACK、ERROR）的序列跟踪。

```c#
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
```

### receive_thread 函数：接收消息线程

接收线程函数，使用recv_message()循环读取服务器消息。如果接收失败（<=0），打印断开信息，设置状态为未连接/未登录。同时更新接收消息计数，提取序列号current_seq。根据接收消息的类型，做不同的处理：

1. MSG_ACK：跟踪丢失，检查是否登录ACK（匹配序列，设置标志，启动心跳线程），打印错误消息如果status非0。
2. MSG_ERROR：跟踪丢失，保存登录错误码，打印错误。
3. MSG_TEXT：如果发送者是自己，使用队列pop预期序列检测丢失；格式化时间戳，打印消息。
4. MSG_PRIVATE_TEXT：格式化时间戳，打印私聊消息。
5. MSG_USER_LIST：跟踪丢失，打印用户列表。
6. MSG_KEEPALIVE：跟踪丢失，无其他操作。
7. 默认：打印未知类型警告。

```c#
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
// 与本地发送的文本序列进行回显匹配，避免把 Keepalive 等序列跳跃误判为丢包
                if (strcmp(msg.body.text.sender, username) == 0) {
                    uint32_t expected = self_seq_pop();
                    if (expected != 0 && current_seq != expected && current_seq > expected) {
                        uint32_t lost = current_seq - expected;
                        lost_packets += lost;
                        print_message("[警告] 检测到丢包！丢失 %u 个数据包\n", (unsigned)lost);
                    }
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
```

### keepalive_thread 线程：定期发送Keepalive 消息以维持连接

心跳线程是辅助组件，确保TCP连接不因空闲而被防火墙/路由器关闭。每30秒发送Keepalive消息,使用create_keepalive_message函数创建消息，递增序列号，发送并更新发送计数。如果发送失败设置connected=0，退出循环。心跳线程仅在连接和登录状态下运行。

```c#
unsigned int __stdcall keepalive_thread(void* param) {
    Message msg;//局部缓冲区，用于创建心跳消息。
    while (connected && logged_in) {
        Sleep(KEEPALIVE_INTERVAL);//休眠节省CPU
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
```

### connect_to_server 函数：建立 TCP 连接并启动接收线程

创建TCP套接字，设置服务器地址（IPv4），连接服务器。如果连接成功，设置connected=1，启动接收线程。如果连接失败，打印错误并清理套接字，返回0。

```c#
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
```

### cleanup_connection 函数：清理当前连接句柄与状态

此函数关闭心跳线程句柄，重置接收线程句柄（不关闭以避免死锁），关闭套接字，设置状态为未连接或未登录，用于重新连接服务器前的清理。

```c#
void cleanup_connection() {
    if (keepalive_handle != NULL) {
        CloseHandle(keepalive_handle);
        keepalive_handle = NULL;
    }    
    if (recv_thread != NULL) {
        // 注意：不要关闭，因为可能正在这个线程中调用此函数
        recv_thread = NULL;
    }   
    if (client_sock != INVALID_SOCKET) {
        closesocket(client_sock);
        client_sock = INVALID_SOCKET;
    }    
    connected = 0;
    logged_in = 0;
}
```

### login_to_server 函数：发送登录请求并等待 ACK / ERROR

登录函数，首先复制用户名，设置预期序列，创建并发送登录消息，更新发送计数。然后轮询等待ACK（每50ms检查，超时3秒）：检查连接、错误码以及ACK标志。最后的函数的返回值为：1表示成功、>100表示服务器错误码、0表示超时或发送失败，然后由接收线程处理实际ACK或错误。

```c#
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
        if (login_error_code > 0) {   // 检查是否收到错误消息
            return login_error_code; // 返回错误代码
        }       
        if (login_ack_received) {// 成功（接收线程会把 logged_in 设置为 1 启动心跳线程）
            return 1;
        }
        Sleep(step);
        waited += step;
    }
    printf("错误: 登录超时（未收到服务器确认）\n");    // 超时未收到登录 ACK
    return 0;
}
```

### send_text_message 函数：解析并发送普通/私聊消息

发送广播消息或私聊消息函数。首先检查连接和登录状态。**如果输入以'@'开头，解析为私聊**：提取接收者和内容，创建、发送私聊消息，推送序列到队列，本地打印发送记录。否则为群聊（广播）：创建/发送文本消息，推送序列。如果发送失败设置connected=0，更新发送计数。

```c#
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
        const char* space = strchr(text + 1, ' ');// 查找第一个空格
        if (space == NULL || space == text + 1) {
            print_message("[系统] 私聊格式错误，正确格式: @用户名 消息内容\n");
            return;
        }        
        size_t username_len = space - (text + 1);// 提取接收者用户名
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
```

### generate_random_username 函数：随机生成用户名

增加随机生成用户名函数。如果在输入用户名时，用户输入为空或者直接敲击回车键，generate_random_username 函数回从列表里的形容词和名词数组随机选择，添加0-999数字，组合成用户名（如"HappyTiger123"），这里使用time(NULL)作为种子选取随机数。

```c#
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
```

### main 函数：主循环与程序初始化

​	主线程是程序入口，负责初始化、用户交互和清理。它不是专用线程，而是进程主线程，处理命令行、连接、登录和输入循环。

​	首先设置控制台编码，chcp 65001即UTF-8支持中文，然后初始化临界区，随后调用attempt_connect_with_retry 进行初始连接，进入登录循环：读取用户名（UTF-8），生成随机如果空；调用login_to_server（发送登录，轮询等待ACK）。处理错误如用户名存在（继续输入）、服务器满（可选等待）。

​	登录成功后进入主输入循环，循环读取输入（UTF-8），处理命令：/quit退出；/help显示帮助；/stats打印统计；其他发送消息。非阻塞输入，使用read_line_utf8。

​	最后短暂Sleep让线程自然退出；关闭句柄（释放资源）；关闭套接字；清理Winsock和临界区。

```c#
int main(int argc, char* argv[]) {
    WSADATA wsa_data;
    char server_ip[64] = DEFAULT_SERVER;
    int port = DEFAULT_PORT;
    char input[MAX_CONTENT_LEN];
    system("chcp 65001 > nul");// 设置控制台UTF-8编码支持中文
    InitializeCriticalSection(&console_lock); // 初始化 console lock
    if (argc > 1) {// 解析命令行参数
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
    if (WSAStartup(MAKEWORD(2, 2), &wsa_data) != 0) {// 初始化Winsock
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
        login_result = login_to_server(username);  // 尝试登录  
        if (login_result == 1) {// 登录成功
            break;
        } else if (login_result == ERR_USERNAME_EXISTS) {// 用户名已存在，提示重新输入
            printf("\n[提示] 用户名 '%s' 已被使用，请尝试其他用户名\n\n", username);
            continue;
        } else if (login_result == ERR_USERNAME_INVALID) {// 用户名无效，提示重新输入
            printf("\n[提示] 用户名无效，请重新输入\n\n");
            continue;
        } else if (login_result == ERR_SERVER_FULL) {// 服务器已满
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
        } else {// 其他错误（超时或连接断开）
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
```

<div style="page-break-after: always; break-after: page;"></div>

## 服务器端实现（server.c）

​	server.c 实现了一个基于TCP的多人聊天服务器，支持最多20个客户端同时在线，提供登录验证、登出处理、群聊广播、私聊转发、用户列表查询、心跳回复和错误响应。服务器使用Winsock API进行网络监听和通信，每个客户端分配独立线程处理消息，支持UTF-8编码。整体设计采用多线程模型：主线程负责监听和接受连接，子线程处理每个客户端的接收和消息分发。使用**临界区（clients_lock）确保客户端列表的线程安全**，序列号机制支持可靠通信和丢失检测。服务器在端口8888监听，支持地址重用，运行时打印日志，并在满员时拒绝新连接。

### 辅助函数声明和编译指令

1.前向声明UTF-8转换函数：wide_to_utf8、utf8_to_wide、format_join_text_utf8、format_leave_text_utf8，用于处理系统消息的中文兼容，确保广播消息正确显示。

2.\#pragma comment(lib, "ws2_32.lib")同client.c 代码，是Microsoft Visual C++指令，自动链接Winsock库，便于编译时访问socket函数。

3.定义常量：默认端口8888、最大客户端20（与协议MAX_USERS一致）、缓冲区大小1024（通用缓冲，但实际消息限MAX_BODY_LEN）。

这些部分连贯地准备服务器环境：头文件提供API支持，声明确保函数可用，常量限制资源使用，编译指令简化构建。

```c
// UTF-8 / 宽字符转换辅助（前向声明，需位于使用之前）
static void wide_to_utf8(const wchar_t* wstr, char* out, int out_len);
static int utf8_to_wide(const char* u8, wchar_t* out, int out_len);
static void format_join_text_utf8(char* out, int out_len, const char* username_utf8);
static void format_leave_text_utf8(char* out, int out_len, const char* username_utf8);

#pragma comment(lib, "ws2_32.lib")
#define DEFAULT_PORT 8888
#define MAX_CLIENTS 20
#define BUFFER_SIZE 1024
```
### 客户端信息

**ClientInfo结体封装每个客户端的状态**，包括socket（连接句柄）、username（用户名）、sequence（per-client服务器序列号，用于ACK/ERROR/Keepalive回复，确保每个客户端独立跟踪）、active（激活标志，1表示在线）、thread（处理线程句柄）。

```c
// 客户端信息结构
typedef struct {
    SOCKET socket;
    char username[MAX_USERNAME_LEN];
    uint32_t sequence;
    int active;
    HANDLE thread;
} ClientInfo;
```
### 初始化和清理函数

initialize_server 函数调用InitializeCriticalSection初始化锁；循环重置所有clients元素，确保服务器启动时无残留状态。这连贯准备多线程环境，避免初始垃圾数据。

cleanup_server函数锁定临界区clients_lock，循环关闭active socket并重置active；解锁后删除锁。这确保安全释放资源，防止泄漏，与main的WSACleanup配合完成退出流程。

这两个函数连贯处理服务器启动/停止：初始化设置干净状态，清理回收资源。

```c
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
```
### 客户端查找函数

find_client_by_socket函数线性遍历clients，匹配active且socket相等，返回索引或-1。用于如remove_client时的定位。

find_client_by_username函数类似，匹配username（strcmp），用于登录检查唯一性和私聊转发。这两个函数连贯支持客户端查询：简单遍历，作为其他操作的基础。

```c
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
```
### 添加和移除客户端函数

add_client函数锁定clients_lock，找空闲槽，设置socket/active/sequence/username，返回索引；满则-1解锁。这在main accept后调用，确保安全添加。

remove_client函数验证索引，锁定，关闭socket，重置字段。这在断开/登出时调用，释放槽位。这两个函数连贯管理客户端生命周期：add添加新连接，remove清理旧连接，锁保护并发。

```c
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
```
### 广播和用户列表函数

broadcast_message 函数锁定，遍历active且有username的客户端（排除exclude_index），发送msg。用于群聊和系统广播（如加入），确保只发给已登录用户。

send_user_list函数构建msg，锁定收集用户名到数组，计数；解锁后创建MSG_USER_LIST（递增per-client sequence，htons count），发送给指定客户端。这响应"/users"命令，提供列表。

```c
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
```
### 登录处理函数

处理MSG_LOGIN：验证username非空（否则ERROR）；检查唯一性（find_client_by_username，存在则ERROR）。锁定设置username；发送ACK"登录成功"（ack客户端序列，递增per-client sequence）。构建广播MSG_TEXT（系统"\*\*\* username 加入了聊天室 \*\*\*"），向除了自己之外的用户广播，最后打印日志。同时这里还对用户端数量进行检验，如果超过最大限制MAX_CLIENTS，会报错打印**“服务器已满”**。

```c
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
```
### 登出处理函数

处理MSG_LOGOUT：复制username，构建广播MSG_TEXT然后对除了自己以外的客户端进行广播。调用remove_client清理。这里退出登录时如果使用的是/quit 命令主动退出，服务器会显示“用户XX主动退出”；如果使用ctrl+C强制退出，服务器会显示“客户端XX连接异常断开”。

```c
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

```
### 文本消息处理函数

处理MSG_TEXT：发送ACK"消息已接收"；格式化打印日志。检查内容是"/users"则send_user_list返回；否则广播msg（包括发送者，回显）。

```c
// 处理文本消息
void handle_text(int client_index, Message* msg) {
    Message response;
    
    // 发送ACK确认（per-client 序列）
    create_ack_message(&response, ntohl(msg->header.sequence), 0, "消息已接收", clients[client_index].sequence++);
    send_message(clients[client_index].socket, &response);
    
    // 显示消息时间戳（转换网络字节序为主机字节序）
    char time_str[64];
    uint64_t timestamp = ntohll(msg->header.timestamp);
    format_timestamp(timestamp, time_str, sizeof(time_str));
    
    printf("[%s] %s: %s\n", time_str, msg->body.text.sender, msg->body.text.content);
    
    // 如果是手动请求用户列表，不广播，直接回送
    if (strcmp(msg->body.text.content, "/users") == 0) {
        send_user_list(client_index);
        return;
    }
    
    // 广播消息给其他用户
    broadcast_message(msg, -1);  // 发送给所有人包括发送者
}
```
### 私聊消息处理函数

私聊消息处理函数处理MSG_PRIVATE_TEXT：发送ACK"私聊消息已接收"；打印日志。查找目标，若未找到发送ERROR；否则锁定转发msg给目标。

```c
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
```
### 客户端线程函数

提取index/socket，打印连接日志。循环recv_message：<=0则日志、handle_logout、break。否则switch类型调用handle_函数；Keepalive回复新msg；未知打印警告。登出return 0。这个函数连贯绑定接收和处理：阻塞I/O和实现分发，确保每个客户端独立。

```c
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
```
### main主函数

设置UTF-8，打印欢迎。解析端口。初始化Winsock、initialize_server。创建/设置reuseaddr/绑定/监听listen_sock。无限accept：获取IP/端口打印；add_client，如果满发送ERROR关闭；否则创建client_thread（传递index）。末尾清理。

```c
int main(int argc, char* argv[]) {
    WSADATA wsa_data;
    SOCKET listen_sock, client_sock;
    struct sockaddr_in server_addr, client_addr;
    int client_addr_len;
    int port = DEFAULT_PORT;    
    // 设置控制台UTF-8编码支持中文
    system("chcp 65001 > nul"); 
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
    int opt = 1;    // 设置地址重用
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
    if (listen(listen_sock, SOMAXCONN) == SOCKET_ERROR) {    // 监听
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
                                       (void*)(intptr_t)client_index, 0, NULL);}    
    closesocket(listen_sock);    // 清理
    cleanup_server();
    WSACleanup();
    return 0;
}
```
<div style="page-break-after: always; break-after: page;"></div>

## 功能验证

### 编写启动脚本

**Step1.编译脚本：**

```bat
@echo off
chcp 65001 > nul
echo ========================================
echo          编译聊天系统
echo ========================================
echo.
echo [1/2] 编译服务器端...
gcc -o server.exe server.c protocol.c -lws2_32
if %errorlevel% neq 0 (
    echo 错误: 服务器编译失败!
    pause
    exit /b 1
)
echo 服务器编译成功: server.exe
echo.
echo [2/2] 编译客户端...
gcc -o client.exe client.c protocol.c -lws2_32
if %errorlevel% neq 0 (
    echo 错误: 客户端编译失败!
    pause
    exit /b 1
)
echo 客户端编译成功: client.exe
echo.
echo ========================================
echo          编译完成!
echo ========================================
echo.
echo 生成的文件:
echo   - server.exe  (服务器程序)
echo   - client.exe  (客户端程序)
pause
```

**Step2.启动服务器脚本：**

```bat
@echo off
chcp 65001 > nul
title 聊天系统 - 服务器
color 0A
echo.
echo ========================================
echo          启动聊天服务器
echo ========================================
echo.
if not exist server.exe (
    echo 错误: 找不到 server.exe
    echo 请先运行 compile.bat 编译程序
    echo.
    pause
    exit /b 1
)
echo 正在启动服务器...
echo.
server.exe 8888
```

**Step3.启动客户端脚本：**

```bat
@echo off
chcp 65001 > nul
title 聊天系统 - 客户端
color 0B
echo.
echo ========================================
echo          启动聊天客户端
echo ========================================
echo.
if not exist client.exe (
    echo 错误: 找不到 client.exe
    echo 请先运行 compile.bat 编译程序
    echo.
    pause
    exit /b 1
)
echo 正在连接到本地服务器 (127.0.0.1:8888)...
echo.
client.exe 127.0.0.1 8888
```

### 基本连接测试 

首先启动编译脚本，成功编译界面如下。

![image-20251108004219005](assets/image-20251108004219005.png)

<center><b>图3 编译成功界面

如果首先运行 start_client.bat 启动一个客户端，此时服务器还未启动，这是用户端连接不到服务器就会输出**“错误：连接服务器失败”，然后退出。**

![image-20251108182258700](assets/image-20251108182258700.png)

<center><b>图4 用户端连接失败界面

运行 start_server.bat 启动服务器，下图显示 server 界面。

![image-20251108004244859](assets/image-20251108004244859.png)

<center><b>图5  服务器启动界面

在服务器启动之后再次运行 start_client.bat 启动一个聊天客户端，下图显示 client 界面。提示“请输入用户名”，输入之后，显示在线用户列表（1），输出“登陆成功！欢迎XXX”，输出命令帮助，然后即可开始聊天：

![image-20251108004343525](assets/image-20251108004343525.png)

<center><b>图6 客户端连接成功界面

### 多人聊天展示

**同时创建三个客户端**，用户名分别为：gzh、123和郭子涵，可以看到用户2和用户3进入聊天室和发出的消息在用户1了解界面均可收到，同时聊天信息带有时间标签。

可以看到测试结果符合预期，**所有消息都能准确送达到除发送者外的其他用户**，消息显⽰格式正确包含发送者信息，**中英⽂消息都能正确处理，消息送达延迟很小**，⽤⼾体验流畅。

![image-20251108155224495](assets/image-20251108155224495.png)

<center><b>图7 多人聊天展示

服务器端也依次收到三个用户的连接请求，回复并依次建立连接，**显示三个用户的连接、登录和聊天信息，同时聊天信息带有时间标签**。

![image-20251108155400695](assets/image-20251108155400695.png)

<center><b>图8 服务器端记录日志

### 命令功能测试

#### /users 功能

输入/users 命令，显示当前在线用户列表：

![image-20251108155747803](assets/image-20251108155747803.png)

<center><b>图9 /users 功能展示

#### /help 功能

输入/help 命令，显示命令帮助信息：

![image-20251108155750372](assets/image-20251108155750372.png)

<center><b>图10  /help 功能展示

#### /stats 功能

输入/stats 命令，显示当前连接统计信息，包含发送消息、接受消息条数、丢失数据包个数以及丢包率。当前状态显示未丢包。

![image-20251108155753618](assets/image-20251108155753618.png)

<center><b>图11 /stats 功能展示

#### /quit功能

输入/quit 命令，主动退出聊天。

![image-20251108004927222](assets/image-20251108004927222.png)

<center><b>图12 /quit 功能展示

这里退出登录时如果使用的是/quit 命令主动退出，服务器会显示“用户XX主动退出”；如果使用ctrl+C强制退出，服务器会显示“客户端XX连接异常断开”。

![image-20251108161331917](assets/image-20251108161331917.png)

<center><b>图13 服务器日志记录区别

#### 用户端上限限制

为便于检测，这里修改 MAX_CLIENTS 为5，连续创建5个用户端均成功，再创建第6个用户端是，报错**“服务器已满”**，符合预期。

![image-20251108183559276](assets/image-20251108183559276.png)

<center><b>图14 用户端上限限制

#### 用户名重复检验

首先创建一个用户端用户名为 gzh ,然后再创建一个用户端使用相同的用户名，这时会报错**“用户名XX已被使用，请尝试其他用户名”**，符合预期。

![image-20251108183724133](assets/image-20251108183724133.png)

<center><b>图15 用户名重复检测

### 附加功能测试

#### 随机生成用户名

创建一个新的客户端，提示输入用户名时，敲击回车键，实现自动生成用户名，符合预期。

![image-20251108181156249](assets/image-20251108181156249.png)

<center><b>图16 随机生成用户名

#### 私聊功能

同样创建三个用户，用户1 **@用户2 私聊“密码是什么”**，此**消息前会显示[私聊]字样提示**，用户2 看到同样私聊回复。**用户1 也可以收到[私聊]信息**，同时我们查看早已加入聊天室的用户3，发现用户3 不能

![image-20251108182001596](assets/image-20251108182001596.png)

<center><b>图17 用户1向用户2发送私聊信息

![image-20251108182113270](assets/image-20251108182113270.png)

<center><b>图18 用户2私聊回复用户1

![image-20251108182211224](assets/image-20251108182211224.png)

<center><b>图19 其他用户看不到私聊信息

同时，服务器也会**正常显示[私聊]信息**，并且也会**记录谁向谁发的。**

![image-20251108184842434](assets/image-20251108184842434.png)

<center><b>图20 服务器记录私聊日志

如果私聊的格式错误，系统会提示**“私聊格式错误，正确格式：@用户名 消息内容”**；如果用户@的对象不存在，就会**报错“目标用户不在线”**，符合预期。

![image-20251108185114295](assets/image-20251108185114295.png)

<center><b>图21 私聊格式错误与用户不存在报错

<div style="page-break-after: always; break-after: page;"></div>

## 实验总结及心得体会

​	在本实验中，成功设计并实现了一个基于TCP协议的多人聊天系统。系统包括客户端和服务器端，**客户端采用多线程架构（主线程处理用户输入和发送、接收线程处理服务器消息、心跳线程维持连接）**，**服务器端则使用主线程监听连接并为每个客户端分配独立处理线程，支持并发多人聊天。**协议设计采用固定消息头（16字节，包括类型、长度、序列号和时间戳）+可变消息体格式，支持登录、登出、群聊、私聊、用户列表、ACK确认、ERROR错误和Keepalive心跳等多种消息类型，确保了通信的可靠性和扩展性。系统实现了英文和中文聊天支持，通过UTF-8编码和宽字符转换处理中文显示问题；提供了命令行界面，支持/help、/users、/stats和/quit等命令，以及私聊格式"@用户名 消息内容"；并在服务器端限制最大用户数，防止资源溢出。

​	功能验证环节，我们通过编译脚本、启动脚本和多客户端测试，确认了系统的稳定性和完整性：基本连接、登录/登出、多人群聊、私聊、随机用户名生成、命令功能、上限限制和用户名重复检测均正常工作。私聊机制确保消息仅在发送者和接收者间传输，群聊通过广播实现实时共享；服务器日志记录了所有事件，包括私聊细节；丢包检测基于序列号机制，在正常网络下未观察到丢失，但/stats命令可实时监控丢包率。异常处理如连接断开、登录超时和服务器满员也符合预期。系统通过临界区确保线程安全，没有观察到明显数据包丢失。

​	此实验从协议设计开始，我学会了如何定义高效的二进制格式，确保跨平台兼容（如字节序转换），这让我理解了TCP作为可靠传输协议的优势，同时也意识到自定义应用层协议的重要性——它不仅决定了系统的功能边界，还影响了性能和安全性。在实现过程中，多线程编程是最大挑战：客户端的接收、心跳线程与主线程同步，以及服务器的客户端线程间共享clients数组，需要仔细使用volatile和临界区避免竞态条件调试时，曾多次遇到字节序问题导致序列号混乱，通过htonll/ntohll函数解决后，系统稳定性大幅提升。

​	实验加深了我对Socket API的掌握：从socket创建、bind/listen/accept到send/recv的细节，都在实践中得到强化。测试环节让我意识到网络延迟和丢包的潜在影响，虽然本地测试未丢包，但序列队列和track_loss函数的设计为实际部署提供了保障。整体而言，这个实验将理论知识转化为实际代码，收获颇丰。





























































