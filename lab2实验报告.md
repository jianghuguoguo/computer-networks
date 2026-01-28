<center><b>目录

[TOC]



## 实验概述

### 实验目的

利用数据报套接字在用户空间实现面向连接的可靠数据传输协议，深入理解 TCP 协议的核心机制。

### 实验功能

(1) 连接管理：包括建立连接、关闭连接和异常处理。

(2) 差错检测：使用校验和进行差错检测。

(3) 确认重传：支持流水线方式，采用选择确认。

(4) 流量控制：发送窗口和接收窗口使用相同的固定大小窗口。

(5) 拥塞控制：实现RENO算法。

## 实验原理

​	本实验设计的可靠传输系统主要包含发送端（Sender）与接收端（Receiver）两大部分，两者通过 UDP 协议进行交互。整体流程始于**连接建立阶段**，双方通过三次握手同步初始序列号；随即进入核心的**数据传输阶段**，发送端将文件切片并封装成带有序列号和校验和的报文，依据滑动窗口机制和 RENO 拥塞控制算法动态调整发送速率，而接收端则负责报文的校验、排序与重组，并通过 ACK/SACK 机制反馈接收状态；最后，当数据传输完成后，双方通过四次挥手释放资源并断开连接。图 1 展示了从 Socket 初始化、握手交互、数据流转到最终文件落盘及连接关闭的完整生命周期逻辑。



<img src="assets/image-20251126190923338.png" alt="image-20251126190923338" style="zoom:40%;" />

<center><b>图1 项目流程图

### 连接管理

​	TCP 的三次握手和四次挥手分别对应连接的建立与释放，它们都体现了 TCP 作为面向连接、可靠传输协议所必须进行的状态同步与确认机制。在建立连接时，三次握手确保通信双方都确认对方具备发送与接收能力，并且同步了初始序列号；而在释放连接时，四次挥手让双方能够独立地完成数据发送的结束与连接资源的释放，从而实现半关闭与完全关闭的过程。

<img src="assets/image-20251126183336632.png" alt="image-20251126183336632" style="zoom:57%;" />

<center><b>图2 UDP可靠数据传输协议连接管理流程图

此过程中涉及两个比较重要的表示分别是SYN和FIN：

1. `SYN`（同步）标志位用于建立 TCP 连接的过程，属于三次握手的一部分。当客户端希望与服务器建立连接时，它会发送一个带有 `SYN` 标志的数据包，向服务器发起连接请求。
2. `FIN`（结束）标志用于终止 TCP 连接的过程，属于四次挥手的一部分。当一方完成数据传输并希望关闭连接时，它会发送一个带 `FIN` 标志的数据包，告知对方没有更多数据需要发送。

​	在连接建立阶段，TCP 通过“三次握手”来完成状态同步。首先，客户端向服务器发送一个包含 SYN 标志的报文段，表示请求建立连接，并携带一个客户端随机生成的初始序列号 seq=c，进入 SYN-SENT 状态。服务器收到该 SYN 后，如果愿意接受连接请求，就会回复一个同时带有 SYN 和 ACK 标志的报文段，其中 ACK 用于确认客户端的序列号（ack=c+1），SYN 则携带服务器自己的初始序列号 seq=s，服务器状态变为 SYN-RECEIVED。此时客户端收到 SYN+ACK 报文后，向服务器发送最终的 ACK 报文，用 ack=s+1 来确认服务器的序列号，客户端进入 ESTABLISHED 状态。服务器在收到这个 ACK 后也进入 ESTABLISHED 状态。至此，双方均确认对方的接收与发送能力正常，初始序列号也已经完全同步，三次握手结束，TCP 连接正式建立。

​	连接关闭时，TCP 使用“四次挥手”确保双方都能够独立地结束数据传输而不丢失信息。主动关闭方首先发送一个 FIN 报文，表示自己已经没有数据需要继续发送，但仍能接收对方的内容；此时它进入 FIN-WAIT-1 状态。被动关闭方收到 FIN 后，会先回复一个 ACK 报文确认这一请求，进入 CLOSE-WAIT 状态，而主动关闭方在收到这个 ACK 后进入 FIN-WAIT-2 状态，**等待对方把剩余数据发送完**并发起关闭。当被动关闭方所有数据发送完毕后，也会向主动关闭方发送自己的 FIN 报文，表明自己也结束了发送；主动关闭方收到这个 FIN 后立即发送一个 ACK 作为最终确认，并进入 TIME-WAIT 状态，确保对方能够正确收到最后一次确认。如果在 2MSL 的时间内**没有再出现需要重发的 FIN**，主动关闭方就认为连接彻底关闭并进入 CLOSED 状态。之所以需要 TIME-WAIT，是为了确保网络中可能滞留的报文不影响未来新的同端口连接，并保证双方的最后确认能够安全传递。

​	因此，三次握手关注连接的可靠建立与序列号同步，而四次挥手则保证连接的优雅关闭，使得双方的发送通道都能在不丢数据的情况下独立终止。两者配合，使得 TCP 能够在复杂的网络环境下维持可靠、有序的双向通信。

### 差错检测

​	差错检测是通过标准的16位校验和算法来实现的。发送端在封装数据包时，会将报文头部（跳过校验和字段本身）和数据载荷看作一系列16位的整数，对它们进行二进制反码求和运算，将计算出的结果填入报文头的校验和字段中。接收端收到报文后，对整个报文（包含头部、载荷和校验和）执行相同的求和运算。如果传输无误，计算结果应为全1；如果结果不符，说明数据在传输过程中发生了比特翻转或损坏，接收端会直接丢弃该报文，不发送任何确认，依靠发送端的超时机制来触发重传。

![image-20251126190615893](assets/image-20251126190615893.png)

<center><b>图3 基于校验和的差错检验流程图

### 确认重传

​	这部分我们首先介绍TCP的SACK(选择性确认机制)。SACK是为了弥补传统 ACK 机制在多包丢失情况下效率低下的问题，使接收方能够“精确告诉”发送方哪些数据已经收到、哪些数据还缺失，从而让发送方只重传真正丢失的报文段，大幅提升链路利用率与恢复效率。

​	要理解 SACK 的意义，需要先从传统的累计确认说起。在没有 SACK 时，TCP 的 ACK 只能用一个“ack number”表示“我已经按序正确收到你发送的前 N 字节”，但无法表达后续是否收到一些更高序号的数据。如果中间丢了一个包，即使后面的很多包已经到达，接收方也必须持续重复发送相同的 ACK，让发送方误以为后续所有内容都丢了，导致必须重传整个后半段。

​	SACK 机制正是为了解决这个问题而提出的。启用 SACK 之后，接收方除了传统的累积 ACK 外，还可以在 TCP 首部的 SACK 选项中携带多个“块信息”，用非常明确的方式告诉发送方：“哪些字节范围我已经收到”，而不是仅仅依赖最高连续字节位置。它其实是一个“接收窗口的点阵图”，每个 SACK Block 都表示一个已正确接收的无序数据段，比如 [Left Edge, Right Edge)。发送方收到多个 SACK Block 后，就能清晰判断哪些区间已经到达，哪些区间缺失，从而只重传真正丢失的间隙部分，而不会盲目重传一大片数据。**本实验的实现是基于UDP的可靠传输协议，采用了一种基于位掩码的SACK策略，不是标准TCP那样的块范围策略，此方法覆盖有限，但是头部开销极小。**

​	确认重传采用了流水线传输与SACK相结合的机制。为了提高链路利用率，发送端不需要等待前一个数据包的确认即可发送后续数据包，允许多个已发送但未确认的数据包同时存在于网络中。接收端采用“累积确认”加“SACK位图”的方式进行反馈：ACK字段表示接收端期望收到的下一个有序字节的序列号，而SACK字段则用来标记那些在期望序列号之后、但已经乱序到达并被缓存的数据块。如下图所示，接收端期望收到包2，但收到了包3和4，它会发送ACK=2，并在SACK掩码中标记位置1和2（对应包3和4）。发送端收到此类确认后，可以精确判断出只有包2丢失，从而只重传包2，而无需重传已经到达的包3和4，极大提高了重传效率。

<img src="assets/image-20251126184612748.png" alt="image-20251126184612748" style="zoom:57%;" />

<center><b>图4 基于SACK的流水线确认重传机制

### 流量控制

​	本项目中的流量控制本质上是构建了“滑动窗口”机制。这个原理可以想象成一个仅有固定数量“通行证”的传送带系统。在发送端，窗口大小（如图5中的 Size=4）限制了当前允许“在途”但未被确认的数据包数量。发送线程会持续消耗这些通行证将数据发出，一旦发出的数据包数量达到了窗口上限（即蓝框所示的“Window Full”状态），会强制发送线程进入“睡眠”状态，停止制造新的网络负载，从而防止了发送方因为速度过快而淹没接收方。

​	整个系统的流动完全依赖于接收端的反馈来驱动。当接收端成功收到数据并回复 ACK（即图中确认收到 P1）时，这相当于将一张“通行证”寄回给了发送端。发送端收到这个信号后，会将窗口的左边缘向右滑动（即“滑动窗口”），将已确认的 P1 移出窗口，同时将新的 P5 纳入允许发送的范围。这一动作会立即唤醒沉睡的发送线程，使其利用新腾出的额度发送 P5。通过这种机制，发送端的发送速率严格受制于接收端处理并返回确认的速度，实现了两者之间完美的动态平衡。

<img src="assets/image-20251126184633130.png" alt="image-20251126184633130" style="zoom:57%;" />

<center><b>图5 固定窗口流量控制流程图

### RENO拥塞控制

​	在 TCP Reno 中，拥塞控制机制由“慢启动 → 拥塞避免 → 快重传 → 快速恢复”四个阶段组成，它们共同保证 TCP 可以根据网络拥塞情况自适应调节发送窗口，从而提高吞吐量并避免网络过载。

<img src="assets/image-20251126183904280.png" alt="image-20251126183904280" style="zoom:57%;" />

<center><b>图6 RENO拥塞控制算法状态机与功能介绍

1）**慢启动阶段**：连接初始进入**慢启动阶段**，此时拥塞窗口(CWND)从一个很小的值开始增长，通常从 1 MSS 起。只要收到新的 ACK，CWND就增加 1 MSS，因此每经过一个往返时延(RTT) ，窗口大小就几乎翻倍，呈现典型的指数增长趋势。这个阶段的目标是迅速探测可用带宽，但同时也设立一个阈值（SSTHRESH）防止增长过快。当 CWND 增长到等于或超过 SSTHRESH 时，进入下一个阶段。

2）**拥塞避免阶段**：当 CWND 达到 SSTHRESH 后，Reno 进入**拥塞避免阶段**。这个阶段的目的不是快速探测带宽，而是在尽可能避免拥塞的情况下降低增长速度。此时 CWND 不再按指数扩张，而是变为线性增长：每收到一个 RTT 的所有 ACK，CWND 总共只增加 1 MSS。由于线性增长更加平稳，所以可以在长时间的数据传输中维持更高的吞吐量而不容易造成拥塞。

3）**快重传阶段**：在数据传输过程中，如果发送方连续收到 3 个重复 ACK（即 3 Dup ACKs），Reno 会判断网络中丢失了某个报文段，但整体链路仍有能力继续转发其他数据。此时 Reno 会立即启动**快重传阶段**，即无需等待超时计时器（RTO）到期，就马上重传丢失的报文段。这个机制极大提高了恢复效率，因为避免了耗时的超时等待，而重复 ACK 本身就是一种可靠的、延迟较低的“丢包信号”。

4）**快速恢复阶段**：快重传之后，TCP Reno 不会把 CWND完全降回 1，而是进入**快速恢复阶段**。在进入该阶段时，Reno 会把 SSTHRESH 设置为当前 CWND 的一半（表示网络可能出现轻度拥塞），然后把 CWND 设置为 SSTHRESH + 3，以补偿已收到的三个重复 ACK 表示有 3 个报文离开了网络。快速恢复阶段期间，如果继续收到重复 ACK，则 CWND 会随之增加，让发送方可以继续发送新的数据；而一旦收到真正的新的 ACK，说明丢失的报文已经被成功确认，此时 CWND 会被重置到 SSTHRESH，TCP 回到拥塞避免阶段继续线性增长。

<div style="page-break-after: always; break-after: page;"></div>

## 具体实现

### common.h——基础函数

此文件保证我们的代码既可以再Window上运行，也可以在Linux上运行，屏蔽底层操作系统的差异。

1. **头文件与宏定义：**

```c++
#include <winsock2.h>  // Windows Socket 2 核心头文件
#include <ws2tcpip.h>  // 包含 inet_pton 等更现代的网络函数
#pragma comment(lib, "ws2_32.lib") 
using socklen_t = int;
// 类型别名。
```

2. **核心算法：校验和** 这是**差错检测** 的核心实现。

```c++
static inline uint16_t checksum16(const void* data, size_t len) {
    const uint8_t* p = (const uint8_t*)data;
    uint32_t sum = 0;
    // 1. 两两拼接：将数据看作 16位 (2字节) 的整数序列进行累加
    while (len > 1) {
        sum += (p[0] << 8) | p[1]; // 每次取2个字节拼成一个 16位整数
        p += 2;
        len -= 2;
    }
    // 2. 处理奇数个字节：如果剩下一个字节，补0凑成16位
    if (len) {
        sum += (p[0] << 8);
    }
    // 3. 循环进位：将高16位的进位加回到低16位
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    // 4. 取反：返回反码
    return ~((uint16_t)sum);
}
```

此代码可以分为四个阶段来解读：

1)**两两拼接与累加：** 将输入的字节流数据看作一系列 16 位的整数。程序使用一个循环，每次从内存中读取两个相邻的 8 位，按照大端序（第一个字节做高 8 位，第二个字节做低 8 位）拼接成一个 16 位整数。然后，将这个 16 位整数累加到一个更大的 32 位容器（`sum`）中，以防止加法溢出丢失。重复此过程直到剩余数据不足两个字节。

2)**奇数尾部处理：** 如果原始数据的总字节长度是奇数，那么在第一阶段结束后会剩下一个“落单”的字节。根据算法规范，需要将这个剩下的字节视为一个 16 位整数的高 8 位，其低 8 位虚拟补零。将这个补零后的 16 位数值也累加到 32 位容器中。

3)**循环进位：** 这是反码求和的关键步骤。由于之前的累加是在 32 位容器中进行的，结果可能会超过 16 位所能表示的最大值（即产生了溢出到高 16 位的进位）。此阶段通过一个循环，不断地将 32 位累加器中的**高 16 位**提取出来，加回到**低 16 位（数据部分）**中。重复这个过程，直到高 16 位完全为零，确保所有的进位信息都被合并到了最终的 16 位结果中。

4)**取反输出：** 将第三阶段得到的最终 16 位和进行**按位取反**操作。这个取反后的结果就是最终要发送的校验和。**这样做是为了让接收方在验证时，只需将收到的所有数据（含校验和）调用校验和函数，判断结果是否为 0 即可（因为最后一步取反0xFFFF变成0）**。

3. **Socket初始化与清理**

```c++
static inline void init_sockets() {
    WSADATA wsa;
    // WSAStartup 启动 Winsock 服务。
    // MAKEWORD(2,2) 请求使用 2.2 版本的 Socket 库。
    WSAStartup(MAKEWORD(2,2), &wsa);
}
static inline void cleanup_sockets() {
    // 告诉系统该程序不再使用 Socket 了，释放资源。
    WSACleanup();
}
```

### packet.h——协议设计

此文件中定义了数据报的头部结构，以及数据报结构体（内含serialize()和parse()两个重要的函数）。

1. **标志位定义**

```c++
// 标志位定义 (位掩码)
constexpr uint8_t FLAG_SYN = 0x01; // 建立连接请求 (握手)
constexpr uint8_t FLAG_ACK = 0x02; // 确认号有效
constexpr uint8_t FLAG_FIN = 0x04; // 断开连接请求 (挥手)
```

连接管理部分需要用这些标志位来实现三次握手和四次挥手。

2. **协议头部结构体 (PacketHeader)**：

```c++
// 内存对齐处理：确保结构体在内存中紧凑排列，没有空隙
#pragma pack(push, 1) 
struct PacketHeader {
    uint32_t seq;      // 序列号
    uint32_t ack;      // 累积确认
    uint16_t win;      // 接收窗口，用于流量控制
    uint16_t len;      // 负载长度
    uint16_t csum;     // 校验和
    uint8_t flags;     // 标志
    uint8_t sack_mask; // 选择性确认掩码。
};
#pragma pack(pop)//恢复编译器默认的内存设置
```

数据报头部格式的具体设计，如下图示：

<img src="assets/image-20251128141348646.png" alt="image-20251128141348646" style="zoom:60%;" />

<center><b>图7 数据包格式

3. **Packet结构体定义**

```c++
static_assert(sizeof(PacketHeader) == 16, "PacketHeader must be 16 bytes");
struct Packet {
    PacketHeader hdr = {};// 头部实例，默认初始化为0
    std::vector<uint8_t> payload;// 载荷数据，使用 vector 动态存储字节
	//序列化 (Serialize): 对象 -> 二进制流
std::vector<uint8_t> serialize() const {
        // 1. 分配总内存：头部大小 + 载荷大小
        std::vector<uint8_t> buf(sizeof(PacketHeader) + payload.size());        
        // 2. 复制头部
        PacketHeader tmp = hdr; 
        tmp.csum = 0;          
        uint8_t* p = buf.data(); 
        memcpy(p, &tmp, sizeof(PacketHeader)); 
        // 3. 复制载荷
        if (!payload.empty()) 
            memcpy(p + sizeof(PacketHeader), payload.data(), payload.size());       
        // 4. 计算并回填校验和
        uint16_t cs = checksum16(buf.data(), buf.size()); // 对整个 buffer 计算校验和
        // offsetof(PacketHeader, csum) 获取 csum 字段在结构体中的偏移量
        memcpy(p + offsetof(PacketHeader, csum), &cs, sizeof(cs)); // 把算出来的校验和填回去        
        return buf; // 返回填好的二进制数据
    }
//反序列化：二进制流->对象
static bool parse(const uint8_t* data, size_t size, Packet &out) {
        // 1. 长度检查：包太小，连头都装不下，直接丢弃
        if (size < sizeof(PacketHeader)) return false;
        // 2. 校验和验证 
        if (checksum16(data, size) != 0) {
            return false; 
        }
        // 3. 提取头部
        PacketHeader hdr;
        memcpy(&hdr, data, sizeof(PacketHeader));
        out.hdr = hdr;
        // 4. 提取载荷
        if (size > sizeof(PacketHeader)) {
            out.payload.assign(data + sizeof(PacketHeader), data + size);
        } else {
            out.payload.clear();
        }        
        return true;
    }
```

定义了Packet结构体，实现了两个关键的函数。

1. 序列化 (Serialize): 数据包转化为二进制流，同时调用checksum16()函数计算校验和，一并发送。
2. 反序列化(parse)：序列化函数的逆过程。将二进制流转换为Packet对象，同时调用checksum16()函数进行**差错校验**。这里直接将接收到的数据计算校验和检验是否为0即可，因为计算校验和函数最后一步为取反操作，原本应为0xFFFF变为 0。

### sender.cpp

 `sender.cpp` 代码实现了一个基于UDP的**可靠数据传输协议的发送端**核心逻辑。它不仅负责发送数据，还通过多线程协作实现了复杂的**拥塞控制（RENO算法）**、**超时重传**、**快速重传**以及**选择性确认（SACK）**处理。

1. **头文件与数据结构定义**

```c++
#include "common.h"
#include "packet.h"
#include <iostream>
// ... (引入标准库：多线程、互斥锁、哈希表、时间计算等)

using namespace std;
struct SentPacket {
    vector<uint8_t> buf; // 数据包的二进制副本。
    chrono::steady_clock::time_point sent_time; // 发送时刻。用于计算 RTT。
    bool acked = false; //是否已被确认接收
    uint32_t seq;       // 该包的序列号。
    int retrans_count = 0; //重传计数
};
```

​	这部分定义了程序的基础。引入 `common.h` 和 `packet.h` 是为了使用之前定义的 `Packet` 类和 socket 工具。`SentPacket` 结构体至关重要。在可靠传输协议中，发送方必须有一个“发送缓冲区”。当我们把数据发出去后，不能立刻删除，必须存着。只有收到对方的确认（ACK），才能删除。

2. **Main 函数与 Socket 初始化**

```c++
int main(int argc, char** argv) {
    // 1. 参数校验
    if (argc < 5) {
        cout << "Usage: sender <dest_ip> <port> <in_file> <mss> [win_size] [loss_rate]\n";
        return 1;
    }
    // 2. 参数解析
    string dest_ip = argv[1];       // 目标 IP
    int port = atoi(argv[2]);       // 目标端口
    string in_file = argv[3];       // 要发送的文件路径
    int mss = atoi(argv[4]);        // 最大分段大小 (MSS)，决定一个包发多少字节
    uint16_t win_size = 32;         // 默认接收窗口大小
    if (argc >= 6) win_size = atoi(argv[5]);
    double loss = 0.0;              // 模拟丢包率 (0.0 - 1.0)
    if (argc >= 7) loss = atof(argv[6]);

    // 3. 初始化网络库Winsock
    init_sockets();
    srand((unsigned)time(nullptr)); // 初始化随机种子，用于模拟丢包

    // 4. 创建 UDP 套接字SOCK_DGRAM
    SOCKET sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock == INVALID_SOCKET) { perror("socket"); return 1; }

    // 5. 设置 Socket 接收超时
    DWORD timeout = 100; 
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (char*)&timeout, sizeof(timeout));
    // 6. 填充目标地址结构体
    sockaddr_in peer{}; peer.sin_family = AF_INET; peer.sin_port = htons(port);
    inet_pton(AF_INET, dest_ip.c_str(), &peer.sin_addr);//将IP字符串转换为网络字节序
    socklen_t plen = sizeof(peer);
```

（1）<u>SOCKET sock = socket(AF_INET, SOCK_DGRAM, 0)</u>;

​	这是网络通信的入口。它的作用是向操作系统申请一个“插座”（Socket），用于后续的数据传输。AF_INET是指定地址族，表示使用IPv4协议，例如127.0.0.1，如果要用 IPv6，则是 `AF_INET6`；**`SOCK_DGRAM` **：指定**套接字类型**，这个就是数据包套接字，如果是TCP就是SOCK_STREAM。0指具体的协议，自动选择默认协议。

（2）<u>setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (char*)&timeout, sizeof(timeout))</u>;

​	此函数用于修改套接字的属性。**SOL_SOCKET**：**选项级别**。表示我们要设置的选项是属于“通用套接字层”的，而不是特定于 TCP 或 IP 层的。**SO_RCVTIMEO**：**选项名称**。全称是 **S**ocket **O**ption **R**e**C**ei**V**e **TIME** **O**ut。表示我们要设置“接收超时时间”。**(char\*)&timeout**：**选项的值**。指向存储时间值的变量的指针。如果不写这一行代码，那么默认UDP是的接收行为是阻塞的。这是这个参数，超时会强行唤醒程序，返回一个错误，防止死锁。

（3）目标地址结构体部分详解：

1. `sockaddr_in peer{}`：sockaddr_in是IPV4专用的socket**地址结构体**，`peer{}`：声明并初始化一个结构体实例，命名为 `peer`（对端）。
2. `peer.sin_family = AF_INET`：告诉系统后面的地址是 IPv4 格式,将主机的字节序转换为网络字节序。
3. `peer.sin_port = htons(port)`：**H**ost **TO** **N**etwork **S**hort。保证无论点到的结构是什么，发出的端口号都是符合网络标准的格式。
4. `inet_pton(AF_INET, dest_ip.c_str(), &peer.sin_addr)`：将人类可读的IP字符串转换为机器可读的二进制网络字节格式。
5. `socklen_t plen = sizeof(peer)`;

​	这里完成了网络编程的“基建工作”，完成命令行参数的解析、网络库的初始化、socket初始化等功能。其中setsockopt 设置 SO_RCVTIMEO非常关键。设置接收超时。因为 UDP `recvfrom` 默认是阻塞的，如果没有这个设置，如果没有收到 ACK，程序会死锁在接收函数。这里设置 100ms 超时，让接收线程能定期醒来检查状态。

3. **连接建立（三次握手）**

```c++
ifstream ifs(in_file, ios::binary); // 二进制模式打开文件
    if (!ifs) { cerr << "Cannot open input file\n"; return 1; }
// connection handshake: send SYN, wait for SYN-ACK
    Packet syn; 
    syn.hdr.seq = 0; 
    syn.hdr.ack = 0;
    syn.hdr.flags = FLAG_SYN; // 设置 SYN 标志位
    syn.hdr.win = htons(win_size);
    syn.hdr.len = 0;
    syn.hdr.sack_mask = 0;
    auto synbuf = syn.serialize(); // 序列化
    for (int retry = 0; retry < 5; retry++) { // 最多重试5次
        sendto(sock, (char*)synbuf.data(), ...); // 发送 SYN
        cout << "[LOG] SEND SYN" << endl;
        
        uint8_t rbuf[1500];
        int n = recvfrom(sock, (char*)rbuf, ...); // 等待接收，如果超时 ，recfrom会返回-1或0，外层的for循环会触发重传SYN
        if (n > 0) {
            Packet r; 
            if (Packet::parse(rbuf, n, r)) { // 解析包
                // 检查是否是 SYN-ACK
                if ((r.hdr.flags & (FLAG_SYN|FLAG_ACK)) == (FLAG_SYN|FLAG_ACK)) {
                    cout << "[LOG] RECV SYN-ACK" << endl;                 
                    // 发送第三次握手 ACK
                    Packet ack;
                    ack.hdr.seq = 0;
                    ack.hdr.ack = htonl(ntohl(r.hdr.seq) + 1); // 确认号=对方序列号 + 1
                    ack.hdr.flags = FLAG_ACK;
                    // ... 序列化并发送 ACK ...
                    cout << "[LOG] SEND ACK" << endl;
                    cout << "Handshake complete" << endl;
                    break; // 握手成功，跳出循环
                }
            }
        }
    }.    
```

这是模仿标准的 TCP 三次握手建立连接过程。

1. Sender 发送 **SYN**。
2. Sender 等待 **SYN-ACK**。
3. 收到后，Sender 发送 **ACK**。

如果等待超时（recvfrom 返回 -1 或 0），外层的 `for` 循环会触发重传 SYN。

4. **文件读取与分片**

```c++
    // prepare packets
    vector<vector<uint8_t>> chunks; // 存储切分后的文件块
    ifs.seekg(0, ios::end);         // 移动指针到文件末尾
    size_t file_size = ifs.tellg(); // 获取文件大小
    ifs.seekg(0, ios::beg);         // 回到文件开头
    cout << "File size: " << file_size << " bytes\n";
    
    while (!ifs.eof()) {
        vector<uint8_t> data(mss);//创建一个临时向量，大小固定为MSS
        ifs.read((char*)data.data(), mss); // 读取 MSS 大小的数据
        streamsize got = ifs.gcount();//检测实际多少数据
        if (got <= 0) break;//如果读完了直接结束
        data.resize((size_t)got);          // 调整实际大小，只读10字节，那就把vector的size从1024变成10
        chunks.push_back(move(data));      // 存入 chunks 向量
    }
    cout << "Total chunks: " << chunks.size() << "\n";
    ifs.close();
```

​	为了简化逻辑，代码在发送前把整个文件全部读入内存，并切分好了chunks 数组的下标 0, 1, 2... 天然对应了数据包的序列号 seq = 0, seq = 1...。这比在发送过程中实时读取文件并计算字节流偏移量要简单得多，更加适合实验环境。

5. **控制变量与并发工具**

```c++
    // 滑动窗口状态变量
    uint32_t base = 0;// 滑动窗口的左边界 (最早未确认的包的序列号)
    uint32_t nextseq = 0; // 下一个准备发送的包序号  
    // 存储已发送数据包的哈希表 (用于重传)
    unordered_map<uint32_t, SentPacket> sent;    
    // 线程同步工具
    mutex mtx;             // 互斥锁，保护上述变量
    condition_variable cv; // 条件变量，用于“窗口满了等待”和“收到ACK唤醒”
    atomic<bool> done(false);//结束标志
    // RENO 拥塞控制变量
    double cwnd = 1.0;     // 拥塞窗口 (Congestion Window)，单位：个包
    double ssthresh = 64.0;// 慢启动阈值 (Slow Start Threshold)
    
    // RTT 测量与动态 RTO 计算
    double srtt = 0.0;     // 平滑 RTT
    double rttvar = 0.0;   // RTT 波动值，偏差
    double rto = 1000.0;   // 超时重传时间，初始 1秒
    bool first_rtt = true; // 标记是否是第一次测量
    
    // 快速重传相关变量
    uint32_t last_ack = 0; // 上一次收到的最大 ACK
    int dup_ack_count = 0; // 重复 ACK 计数器
```

这是整个协议的大脑。`base` 和 `nextseq` 构成了滑动窗口。窗口内的包是 `[base, base + window_size)`。

**流量控制 vs 拥塞控制**：`win_size` 是对方处理能力的上限（流量控制），`cwnd` 是网络传输能力的估算（拥塞控制）。实际发送窗口大小取两者的最小值。

**RENO 算法核心**：`cwnd` 和 `ssthresh` 的变化决定了当前处于“慢启动”还是“拥塞避免”阶段。

6. **发送线程**

```c++
auto send_thread = thread([&]{
        while (true) {
            unique_lock<mutex> lk(mtx);
            if (base >= chunks.size()) break; // 所有数据都确认完毕            
            // 计算有效窗口：取 接收方通告窗口(win_size) 和 拥塞窗口(cwnd) 的最小值
            uint32_t effective_win = min<uint32_t>(win_size, (uint32_t)max(1.0, floor(cwnd)));          
            // 流量控制：如果窗口已满，等待条件变量唤醒
            cv.wait(lk, [&]{ return (nextseq - base) < effective_win || base >= chunks.size(); });//现成在这里休眠，锁被释放。出口检查            
            if (base >= chunks.size()) break;           
            // 如果在窗口内，且还有数据要发
            if (nextseq < chunks.size() && (nextseq - base) < effective_win) {
                Packet p;
                p.hdr.seq = htonl(nextseq); // 设置序列号
                p.payload = chunks[nextseq]; // 装填数据
                auto buf = p.serialize();                
                bool send_success = false;
                // 模拟丢包：如果随机数 > loss，则真正调用 sendto
                if (loss <= 0.0 || ((double)rand()/RAND_MAX) >= loss) {
                    int ret = sendto(sock, ...);
                    send_success = (ret > 0);
                }               
                // 无论是否"模拟"丢失，只要逻辑上发送了，就要记录
                if (send_success || loss > 0.0) {
                    SentPacket sp; 
                    sp.buf = buf; 
                    sp.sent_time = chrono::steady_clock::now(); // 记录发送时间
                    sp.seq = nextseq;
                    sent[nextseq] = move(sp); // 存入缓冲区
                    nextseq++; // 指针后移
                }
            }
        }
    });
```

​	这是生产者线程。它的核心职责是：**填满发送窗口**。只要窗口允许（`effective_win`），它就不停地把 `chunks` 里的数据打包发出去。首先流量控制体现在 `effective_win` 的计算和 `cv.wait` 上。

​	同时代码特意加了一段 `rand()` 逻辑来模拟丢包。此处逻辑为选取一个小的随机数，如果比我们在命令行设置的丢包率要小，就不发送该数据包，如果大或者说没有设置丢包率就正常发送。

7. **接收与 ACK 处理线程**

这是最复杂的线程，涵盖了拥塞控制的所有算法。

```c++
    auto ack_thread = thread([&]{
        uint8_t rbuf[1500];
        while (true) {
            // 接收数据
            int n = recvfrom(sock, (char*)rbuf, sizeof(rbuf), 0, (sockaddr*)&peer, &plen);            
            // 错误处理与退出检查
            if (n <= 0) {
                // 检查是否是超时 (EAGAIN/WSAETIMEDOUT)
                // 如果是超时，说明这一轮没收到包，检查一下任务是否完成了
                unique_lock<mutex> lk(mtx);
                if (base >= chunks.size()) break; // 任务完成，退出
                continue;
            }            
            Packet ackp; 
            // 反序列化失败（校验和错误）则丢弃
            if (!Packet::parse(rbuf, n, ackp)) continue;         
            // 处理 FIN 包 (如果是双向传输，这里需要处理对方的关闭请求)
            if (ackp.hdr.flags & FLAG_FIN) {
                // 回复 FIN-ACK
                // ... (构造并发送 FIN-ACK 的代码)
                break;
            }           
            // 处理 ACK
            if (ackp.hdr.flags & FLAG_ACK) {
                uint32_t ack = ntohl(ackp.hdr.ack); // 获取确认号
                auto recv_time = chrono::steady_clock::now();
                unique_lock<mutex> lk(mtx); // 加锁修改全局状态                
                // --- 1. 更新 RTT (Jacobson 算法)---
                if (ack > base && sent.count(base)) {
                    // 计算本次采样 RTT
                    auto rtt_sample = chrono::duration<double, milli>(recv_time - sent[base].sent_time).count();
                    if (first_rtt) {
                        srtt = rtt_sample;
                        rttvar = rtt_sample / 2.0;
                        first_rtt = false;
                    } else {
                        const double alpha = 0.125;//权重因子
                        const double beta = 0.25;
                        rttvar = (1 - beta) * rttvar + beta * abs(srtt - rtt_sample);
                        srtt = (1 - alpha) * srtt + alpha * rtt_sample;
                    }
                    rto = srtt + max(1.0, 4.0 * rttvar);
                    rto = max(200.0, min(rto, 2000.0));
                }                
                // --- 2. 快速重传 (Fast Retransmit) ---
                if (ack == last_ack && ack < chunks.size()) {
                    dup_ack_count++; // 收到重复 ACK
                    if (dup_ack_count == 3) {
                        // 收到 3 个重复 ACK，认为包丢了，但网络没断
                        // 立即重传 seq = ack 的那个包
                        if (sent.count(ack)) {
                            auto &sp = sent[ack];
                            sendto(sock, (char*)sp.buf.data(), (int)sp.buf.size(), 0, (sockaddr*)&peer, plen);
                            sp.sent_time = chrono::steady_clock::now(); // 重置计时器
                            sp.retrans_count++;
                        }
                        // RENO 算法：快速恢复。
                        ssthresh = max(2.0, cwnd / 2.0); // 阈值减半
                        cwnd = ssthresh + 3.0;           // 窗口膨胀，为那三个重复的ACK就是说乱序的包留下位置
                    } else if (dup_ack_count > 3) {
                        cwnd += 1.0; // 快速恢复期间，每收到一个重复 ACK，窗口+1
                    }
                } 
                // --- 3. 新的 ACK (New ACK) ---
                else if (ack > last_ack) {
                    dup_ack_count = 0; // 重置重复计数
                    last_ack = ack;                    
                    // 滑动窗口：移除 sent 队列中已经被确认的包
                    uint32_t old_base = base;
                    while (base < ack && base < chunks.size()) {
                        if (sent.count(base)) {
                            sent[base].acked = true;
                            sent.erase(base); // 删除
                        }
                        base++; // 窗口右移
                    }                    
                    // --- 4. 拥塞控制：调整 cwnd ---
                    if (base > old_base) {
                        if (cwnd < ssthresh) { // 慢启动阶段: 指数增长
                            cwnd += 1.0; 
                        } else {// 拥塞避免阶段: 线性增长每个 ACK 加 1/cwnd
                            cwnd += 1.0 / max(1.0, floor(cwnd));
                        }
                    }
                }                
                // --- 5. 处理 SACK (Selective ACK) 掩码(8 bits)---
                uint8_t sack = ackp.hdr.sack_mask;
                for (int i = 0; i < 8; i++) {
                    uint32_t sack_seq = ack + i + 1; // SACK 对应的序列号
                    if (sack & (1 << i)) {
                        // 接收方说收到这个包了，我们在本地标记一下
                        if (sent.count(sack_seq)) {
                            sent[sack_seq].acked = true;
                        }
                    } 
                }
                cv.notify_all(); // 唤醒发送线程（因为窗口可能空出来了）
            }
        }
    });
```

这是实验的核心逻辑所在：

（1）**RTT 估算**：每次收到新的 ACK，计算一下往返花了多久，动态调整 RTO。如果网络卡，RTO 自动变长，避免误判。

1. **`rtt_sample`**: **采样值**。刚刚发出去的那个包，实际花了多久才收到 ACK。

2. **`srtt` ： **平滑 RTT**。也就是“平均往返时间”。它不是简单的算术平均，而是加权平均，过滤掉偶尔的抖动。

3. **`rttvar`**: **RTT 波动值**（偏差）。用来衡量网络稳不稳定。如果网络一会儿快一会儿慢，这个值就大。

4. **`rto` **: **最终计算出的超时时间**。我们真正要用的那个“闹钟”数值。

5. RTT更新算法这里仿照Jacobson 算法，具体实现流程如下述流程图所示：

   <img src="assets/image-20251128143513804.png" alt="image-20251128143513804" style="zoom:60%;" />

   <center><b>图8 Jacobson 算法更新RTT计算RTO流程

（2）**快速重传**：当发送端连续收到 3 次相同的 ACK，此时不等待超时，立即重传该数据包。

（3）**滑动窗口调整：**如果收到正常的ACK报文， 会移除 sent 队列中已经被确认的包，实现滑动窗口右移。

（3）**拥塞窗口调整**：**慢启动阶段**：CWND 小于 SSTHRESH 时，呈现指数增长。**拥塞避免阶段**：CWND 大于 SSTHRESH 时，线性增长。

（4）**SACK**：通过位掩码（mask）知道在**当前确认ACK序列号后八个包中**哪些包“插队”到达了，标记为 acked=true，这样主线程的超时检测就不会重传这些包，节省带宽。如果没有被确认，这里采取比较激进的SACK策略，在超过RTO/2的时间就立即重传。

（5）唤醒发送线程：代码最后还有一行 `cv.notify_all()`，这非常重要。因为窗口空出来了（`base` 移到了 `ack`），或者 SACK 确认了一些包，我们需要唤醒正在睡觉的发送线程起来干活。

8. **超时重传循环** 

发送线程只管发新包，ACK 线程只管收包。那谁来处理“既没收到 ACK，也没触发快速重传”的死包呢，是主线程。

```c++
    // 重传循环
    while (true) {
        this_thread::sleep_for(chrono::milliseconds(50)); // 每 50ms 轮询一次        
        unique_lock<mutex> lk(mtx);
        if (base >= chunks.size()) break; // 发完了，退出        
        auto now = chrono::steady_clock::now();
        bool timeout_occurred = false;
        double current_rto = rto;        
        // 收集需要重传的包
        vector<uint32_t> timeout_seqs;
        for (auto &kv : sent) {
            // 如果这个包还没被 ACK (包括 SACK)
            if (kv.second.acked) continue; 
            
            // 检查时间差是否超过 RTO
            auto dur = chrono::duration_cast<chrono::milliseconds>(now - kv.second.sent_time).count();
            if (dur > current_rto) {
                timeout_seqs.push_back(kv.first);
            }
        }        
        // 执行重传
        for (auto seq : timeout_seqs) {
            if (sent.count(seq) && !sent[seq].acked) {
                auto &sp = sent[seq];
                // 重新发送
                int ret = sendto(sock, (char*)sp.buf.data(), (int)sp.buf.size(), 0, (sockaddr*)&peer, plen);
                if (ret > 0) {
                    sp.sent_time = chrono::steady_clock::now(); // 重置发送时间
                    sp.retrans_count++;                    
                    // --- 拥塞控制：超时惩罚 ---
                    // 超时意味着网络严重拥塞，RENO 算法要求：
                    if (!timeout_occurred) {
                        ssthresh = max(2.0, cwnd/2.0); // 阈值减半
                        cwnd = 1.0;                    
                        rto = min(rto * 2.0, 4000.0);  // RTO 指数退避
                        dup_ack_count = 0;
                        timeout_occurred = true;       // 一次轮询只惩罚一次
                    }
                }
            }
        }
    }
```

1. **超时检测**：遍历所有已发送但未确认的包。
2. **SACK 优化**：`if (kv.second.acked) continue;` 这行代码利用了 SACK 信息。如果接收端通过 SACK 告诉我们包到了，哪怕 `base` 还没移过去，我们也不重传它。
3. **RENO 超时处理**：一旦发生超时，意味着网络状况极差。算法动作非常大：`cwnd = 1.0`。这与快速重传（窗口减半）形成对比。同时 RTO 翻倍（指数退避），防止不断重传加剧网络拥塞。

​	到这里，**发送线程、ACK处理线程和重传线程**代码均已介绍完，现在我们从整体的角度来介绍这三者的联系：

<img src="assets/image-20251128145026321.png" alt="image-20251128145026321" style="zoom:67%;" />

<center><b>图9 发送线程、ACK处理线程和重传线程三者的联系

​	此架构图展示了我们所设计的典型的**基于共享内存并发模型**的可靠传输系统。整个系统由**互斥锁**保护的**共享状态**为核心，协调三个独立线程的工作，形成了一个闭环的自动重传请求系统。

​	首先，**发送线程充当数据生产者的角色。它负责将应用层数据封装为协议包并通过 UDP 套接字发送。其运行逻辑严格受限于流量控制和拥塞控制**机制：在发送前，它必须检查当前的**滑动窗口**状态（即 `nextseq` 与 `base` 的差值）是否小于接收端通告窗口（`rwnd`）和拥塞窗口（`cwnd`）。如果窗口已满，该线程会通过**条件变量**主动挂起，释放互斥锁并进入休眠状态，以避免无效的 CPU 轮询和网络拥塞。

​	其次，ACK 处理线程是系统的驱动引擎和状态更新者。**它阻塞在 socket 的接收端，监听来自对等方的确认报文（ACK/SACK）**。**一旦收到有效 ACK，它会立即获取互斥锁更新共享状态：包括利用Jacobson 算法更新平滑往返时间（RTT）和超时时间（RTO），执行 AIMD 算法调整拥塞窗口（如慢启动或拥塞避免），并推进滑动窗口的基准指针（`base`）。更关键的是，当窗口向前滑动释放了发送空间后，它会通过条件变量发送信号（Signal/Notify），唤醒处于休眠状态的发送线程，**从而维持数据传输的流水线流动。

​	最后，**重传线程作为可靠性的最后一道防线，独立于数据收发逻辑运行。它周期性地扫描已发送队列（SentPacket Map）**，对比当前时间与包的发送时间。一旦检测到某数据包的未确认时间超过了动态计算出的 RTO，它将判定发生超时丢失。此时，该线程不仅会立即重传该数据包，还会强制触发拥塞控制的**惩罚机制**（如将 `ssthresh` 减半并将 `cwnd` 重置为 1），让系统进入慢启动状态以缓解网络负载。

​	**总结来说**，这三者构成了紧密的协作关系：**发送线程**受限于窗口约束进行传输；**ACK 线程**通过处理反馈解除这些约束并驱动窗口滑动；而**重传线程**则在反馈缺失的极端情况下进行兜底，确保协议在丢包等恶劣网络环境下依然能够保证数据的可靠交付。

9. **连接关闭与统计**

```c++
   send_thread.join();//等待发送线程结束
    // 在关闭期间停止ack线程接收进一步的控制包
    done.store(true);//通知ack线程结束
    ack_thread.join();
    this_thread::sleep_for(chrono::milliseconds(200));
    // 发送FIN（四次挥手）使用与数据一致的序列号
    uint32_t fin_seq = nextseq; // 使用最后一个数据后的下一个序列号
    Packet fin; 
    fin.hdr.seq = htonl(fin_seq);
    fin.hdr.ack = 0;
    fin.hdr.flags = FLAG_FIN; 
    fin.hdr.win = 0;
    fin.hdr.len = 0;
    fin.hdr.sack_mask = 0;
    auto finbuf = fin.serialize();
    bool fin_acked = false;
    bool received_fin = false;
    int retries = 0;
    while ((!fin_acked || !received_fin) && retries < 40) {
        // 如果尚未确认，则发送FIN
        if (!fin_acked) {
            sendto(sock, (char*)finbuf.data(), (int)finbuf.size(), 0, (sockaddr*)&peer, plen);
            cout << "[LOG] SEND FIN (seq=" << fin_seq << ")" << endl;
        }
        uint8_t rbuf[1500];
        socklen_t l = sizeof(peer);
        int n = recvfrom(sock, (char*)rbuf, sizeof(rbuf), 0, (sockaddr*)&peer, &l);
        if (n > 0) {
            Packet p;
            if (!Packet::parse(rbuf, n, p)) { retries++; continue; }
            // 收到ACK,携带ack >= fin_seq+1
            if (p.hdr.flags & FLAG_ACK) {
                uint32_t acknum = ntohl(p.hdr.ack);
                if (!fin_acked && acknum >= fin_seq + 1) {
                    cout << "[LOG] RECV ACK for FIN (ack=" << acknum << ")" << endl;
                    fin_acked = true;
                }
            }
            // 收到对等方的FIN
            if (p.hdr.flags & FLAG_FIN) {
                uint32_t peer_fin_seq = ntohl(p.hdr.seq);
                cout << "[LOG] RECV FIN (seq=" << peer_fin_seq << ")" << endl;
                // 为对等方的FIN发送ACK
                Packet ack;
                ack.hdr.seq = 0;
                ack.hdr.ack = htonl(peer_fin_seq + 1);
                ack.hdr.flags = FLAG_ACK;
                ack.hdr.win = 0;
                ack.hdr.len = 0;
                ack.hdr.sack_mask = 0;
                auto ab = ack.serialize();
                sendto(sock, (char*)ab.data(), (int)ab.size(), 0, (sockaddr*)&peer, plen);
                cout << "[LOG] SEND ACK for FIN" << endl;
                received_fin = true;
            }
        }
        // 如果两者都看到，进入TIME-WAIT（等待2秒）然后中断
        if (fin_acked && received_fin) {
            cout << "Entering TIME-WAIT (Active Wait)" << endl;
            auto time_wait_start = chrono::steady_clock::now();
            
            // 2MSL等待（2秒）
            while (chrono::duration_cast<chrono::seconds>(
                chrono::steady_clock::now() - time_wait_start).count() < 2) {      
                uint8_t rbuf[1500];
                socklen_t l = sizeof(peer);
                // 套接字已经设置为超时
                int n = recvfrom(sock, (char*)rbuf, sizeof(rbuf), 0, (sockaddr*)&peer, &l);               
                if (n > 0) {
                    Packet p;
                    if (Packet::parse(rbuf, n, p)) {
                        // 如果我们再次收到FIN，意味着我们最后的ACK丢失了
                        if (p.hdr.flags & FLAG_FIN) {
                            cout << "[LOG] TIME-WAIT: Recv duplicate FIN, resending ACK" << endl;
                            Packet ack;
                            ack.hdr.seq = 0;
                            ack.hdr.ack = htonl(ntohl(p.hdr.seq) + 1); 
                            ack.hdr.flags = FLAG_ACK;
                            ack.hdr.win = 0; 
                            ack.hdr.len = 0;
                            ack.hdr.sack_mask = 0;
                            auto ab = ack.serialize();
                            sendto(sock, (char*)ab.data(), (int)ab.size(), 0, (sockaddr*)&peer, plen);
                        }
                    }
                }
                // 避免忙等待
                this_thread::sleep_for(chrono::milliseconds(10));
            }
            break;
        }
        retries++;
        this_thread::sleep_for(chrono::milliseconds(100));
    }
```

​	模仿标准 TCP 有四次挥手断开连接。这里发送方主动发 FIN，假设接收方收到 FIN 后会自动退出。为了防止 FIN 丢包，采用了“冗余发送”的策略。再发送方接收到FIN-ACK和FIN时，发送方再次发送ACK，这时完成四次挥手，进入TIME-WAIT阶段，等待2秒。

​	如果在TIME-WAIT阶段再次收到接收方发来的FIN，就说明我们的ACK丢包，再对接收方发来的FIN进行确认，防止接收方无法结束连接。

​	sender.cpp代码通过 **3 个并发执行流**（Send 线程、ACK 线程、主线程 Loop）完美模拟了 TCP 协议栈在内核中做的事情，完整实现了实验要求的所有功能点（连接管理、差错检测、确认重传、流量控制、拥塞控制）。

### reciver.cpp

​	receiver.cpp 实现了可靠传输协议的**接收端**。它的核心任务不仅仅是接收数据，更重要的是**处理乱序到达的数据包**（利用 Buffer 排序）以及**反馈确认信息**（发送 Cumulative ACK 和 SACK）。

1. **参数解析与环境初始化**

```c++
int main(int argc, char** argv) {
    // 1. 检查命令行参数
    if (argc < 4) {
        cout << "Usage: receiver <bind_ip> <port> <out_file> [loss_rate] [win_size]\n";
        return 1;
    }
    string bind_ip = argv[1];       // 绑定的 IP 地址 (通常是 0.0.0.0 或本机 IP)
    int port = atoi(argv[2]);       // 监听端口
    string out_file = argv[3];      // 接收到的数据写入哪个文件
    double loss = 0.0;
    if (argc >= 5) loss = atof(argv[4]); // 模拟接收端的丢包率（测试发送端重传用）
    uint16_t recv_win = 32;         // 告知发送端我的接收窗口大小
    if (argc >= 6) recv_win = atoi(argv[5]);
    // 2. 初始化网络库
    init_sockets();
    srand((unsigned)time(nullptr)); // 初始化随机数种子，用于模拟丢包
```

在参数解析与环境初始化部分代码逻辑与sender.cpp一致。Socket 创建与绑定

```c++
    // 3. 创建 UDP Socket
    SOCKET sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock == INVALID_SOCKET) { perror("socket"); return 1; }   
	DWORD timeout = 200; // 设置 200ms 超时
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (char*)&timeout, sizeof(timeout));//设置超时处理，如果接收端在握手或挥手阶段卡主超时能让他有机会重试或检查状态而不是一直死等
    // 4. 配置地址结构体
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, bind_ip.c_str(), &addr.sin_addr);
    // 5. 绑定端口 (Bind) - 关键步骤
    if (bind(sock, (sockaddr*)&addr, sizeof(addr)) < 0) { perror("bind"); return 1; }
    // 6. 打开输出文件
    ofstream ofs(out_file, ios::binary);
    if (!ofs) { cerr << "Cannot open out file\n"; return 1; }
    cout << "Receiver listening on " << bind_ip << ":" << port << "\n";
```

​	标准的 UDP 服务端启动流程。这里区别于发送端是接收端调用bind()函数。**`bind()`**：这是接收端最关键的函数。它告诉操作系统：“凡是发送到 `bind_ip` 和 `port` 的 UDP 数据包，都交给我这个程序处理”。

3. **三次握手（被动打开）**

```c++
    uint32_t expect_seq = 0; // 我们期望收到的下一个序列号
    while (true) {
        uint8_t buf[1500];
        // 接收数据，并把对方的地址填入 peer
        int n = recvfrom(sock, (char*)buf, sizeof(buf), 0, (sockaddr*)&peer, &plen);
        if (n <= 0) continue; // 超时或错误，继续等        
        Packet pkt;
        if (!Packet::parse(buf, n, pkt)) continue; // 解析包，校验和不对则丢弃        
        // 收到 SYN 包？
        if (pkt.hdr.flags & FLAG_SYN) {
            cout << "[LOG] RECV SYN" << endl;
            uint32_t syn_seq = ntohl(pkt.hdr.seq); // 记录对方的初始序列号            
            // 构造 SYN-ACK 包
            Packet synack;
            synack.hdr.seq = 0; // 接收端自己的序列号从 0 开始
            synack.hdr.ack = htonl(syn_seq + 1); // 确认号=对方seq + 1
            synack.hdr.flags = FLAG_SYN | FLAG_ACK; // 标志位
            synack.hdr.win = htons(recv_win);
            synack.hdr.len = 0;
            synack.hdr.sack_mask = 0;
            auto sabuf = synack.serialize();
            // 重传几次并等待最终ACK
            bool got_ack = false;
            for (int i = 0; i < 8 && !got_ack; ++i) {
                sendto(sock, (char*)sabuf.data(), (int)sabuf.size(), 0, (sockaddr*)&peer, plen);
                cout << "[LOG] SEND SYN-ACK" << endl;
                // 短暂等待
                uint8_t rbuf[1500];
                socklen_t l = sizeof(peer);
                int m = recvfrom(sock, (char*)rbuf, sizeof(rbuf), 0, (sockaddr*)&peer, &l);
              //如果秒回 ACK，recvfrom立即返回。如果对方没回，recvfrom阻塞，然后返回错误。
                if (m <= 0) { this_thread::sleep_for(chrono::milliseconds(80)); continue; }//如果超时了，设置一个额外的80ms的缓冲时间，避免在网络极差时，CPU疯狂循环发送。
                Packet p2;
                if (!Packet::parse(rbuf, m, p2)) continue;
                if ((p2.hdr.flags & FLAG_ACK) && !(p2.hdr.flags & FLAG_SYN)) {
                    uint32_t acknum = ntohl(p2.hdr.ack);
                    if (acknum >= syn_seq + 1) {
                        cout << "[LOG] RECV ACK" << endl;
                        got_ack = true;
                        break;
                    }
                }
            }
            expect_seq = 0; // 从0开始数据序列
            cout << "Connection established\n";
            break;
        }
```

​	这段代码中，`expect_seq`是接收端逻辑的锚点。表示“我已经按顺序收到了 `expect_seq - 1` 之前的所有数据，现在只缺 `expect_seq`”。`buffer`是一个 `map`，用于自动排序。当收到乱序包（比如发来了后面的包，前面的还没到）时，暂存在这里。

5. **数据接收循环处理** 

```c++
    map<uint32_t, vector<uint8_t>> buffer; // 乱序缓冲区
    // map 的 key 是序列号，value 是数据。map 会自动按 key 从小到大排序。
    size_t total_bytes = 0;    
    while (true) {
        // 1. 接收网络包
        int n = recvfrom(sock, ...);
        if (n <= 0) continue;         
        Packet pkt;
        if (!Packet::parse(buf, n, pkt)) continue; // 校验失败丢弃

        // 2. 模拟接收端丢包 (为了测试发送端的重传能力)
        if (loss > 0.0) {
            double r = (double)rand() / RAND_MAX;
            if (r < loss) continue; // 假装没收到，直接 continue
        }
        // 3. 处理 FIN (连接终止)
		if (pkt.hdr.flags & FLAG_FIN) {
            cout << "[LOG] RECV FIN" << endl;
            uint32_t peer_fin_seq = ntohl(pkt.hdr.seq);            
            // 步骤 1: 发送 ACK 确认对方的 FIN
            Packet ack;
            ack.hdr.ack = htonl(peer_fin_seq + 1);
            ack.hdr.flags = FLAG_ACK;
            // ... 发送 ACK ...
            sendto(...);
            cout << "[LOG] SEND ACK for FIN" << endl;
            // 步骤 2: 发送我们自己的 FIN
            // (Server 也说我也不发了)
            Packet fin;
            fin.hdr.flags = FLAG_FIN;
            auto fbuf = fin.serialize();
            // 步骤 3: 等待对方确认我的 FIN
            bool got_ack_for_fin = false;
            for (int i = 0; i < 12 && !got_ack_for_fin; ++i) {
                sendto(...); // 发送 FIN
                cout << "[LOG] SEND FIN..." << endl;                
                // 接收对方的 ACK
                int m = recvfrom(...);
                if (m > 0) {
                     // ... 解析 ...
                    if (p2.hdr.flags & FLAG_ACK) {
                         // 收到 ACK，挥手彻底结束
                        cout << "[LOG] RECV ACK for our FIN..." << endl;
                        got_ack_for_fin = true;
                        break;
                    }
                }
            }
            break; // 跳出主循环，程序结束
        }
        // 4. 处理普通数据包
        uint32_t seq = ntohl(pkt.hdr.seq);
        uint16_t payload_len = ntohs(pkt.hdr.len);
        // === 情况 A: 正好是我们想要的包 ===
        if (seq == expect_seq) {
            // 写入文件
            if (payload_len) {
                ofs.write((char*)pkt.payload.data(), payload_len);
                total_bytes += payload_len;
            }
            expect_seq++; // 期望值 + 1           
            // === 检查缓冲区 (Buffer) ===
            while (buffer.count(expect_seq)) { // 只要 expect_seq 在 map 里存在
                auto &v = buffer[expect_seq];
                ofs.write((char*)v.data(), v.size()); // 写入文件
                total_bytes += v.size();
                buffer.erase(expect_seq); // 从 map 移除
                expect_seq++; // 期望值继续 + 1
            }
        } 
        // === 情况 B: 这是一个未来的包 (乱序到达) ===
        else if (seq > expect_seq) {
            if (!buffer.count(seq)) buffer[seq] = pkt.payload;
        }
        // 5. 发送 ACK (累积确认 + SACK)
        uint8_t sack = 0;
        for (int i = 1; i <= 8; ++i) {
            // 检查 expect_seq + 1 到 +8 是否在 buffer 里
            if (buffer.count(expect_seq + i)) sack |= (1 << (i-1));
        }
        Packet ackpkt;
        ackpkt.hdr.ack = htonl(expect_seq); // 告诉发送方：我想要 expect_seq
        ackpkt.hdr.sack_mask = sack;        // 告诉发送方：后面的这些我也存好了
        // ... 序列化并发送 ACK ...
        sendto(sock, ...);
    }
```

​	这段代码实现了接收端核心的**可靠数据接收与事件处理循环**，其功能涵盖了从数据重组到连接终止的全过程。

​	首先，它构建了一个持续运行的**事件循环**，通过阻塞式 Socket 接收 UDP 报文并进行校验和验证，同时集成了**丢包模拟机制**以测试协议鲁棒性。在核心的数据处理逻辑中，它采用了**乱序重排策略**：对于**按序到达**的数据包，直接写入文件流并推进接收窗口（`expect_seq`），随后立即扫描**乱序缓冲区（基于 Map 实现）**，将后续已缓存的连续数据一并“提交”写入，从而消除乱序空洞；对于**乱序到达**（即序列号大于期望值）的数据包，则将其暂存在缓冲区中，避免了重复传输。

​	其次，代码实施了**混合确认机制**来保障可靠性。无论收到何种数据，接收端都会向发送端回复一个 ACK 包，其中包含**累积确认号**（告知期望的下一字节）和 **SACK 掩码**（通过位图精确告知后续 8 个序列号范围内收到了哪些包），这种反馈机制能让发送方精准判断网络状况并仅重传丢失的数据。

​	最后，代码集成了标准的 TCP **被动关闭**流程。当检测到对方发送的 FIN 包时，程序会立即中断数据接收循环，进入挥手阶段，通过发送 ACK 确认对方的关闭请求，并可靠地发送自己的 FIN 包直至收到确认，从而确保连接的优雅断开。

<div style="page-break-after: always; break-after: page;"></div>

## 实验测试

### 基本传输检测

​	以给出的测试文件的1.jpg为例。在编译程序之后分别在两个终端输入下述指令，作为发送端与接收端。这里我们设置接收窗口和发送窗口为64，MSS为1024 bytes，丢包率为0%(本地回环测试)，TIME-WAIT 2秒(sender端强制等待)。

```c++
//接收端指令
.\receiver.exe 127.0.0.1 8080 .\test_output\test1.jpg 0 64
//发送端指令
.\sender.exe 127.0.0.1 8080 .\lab2测试环境\测试文件\1.jpg 1024 64 0
```

![image-20251128163323646](assets/image-20251128163323646.png)

<center><b>图10 接收端日志

![image-20251128163309510](assets/image-20251128163309510.png)

<center><b>图11 发送端日志

如果端口设置错误，超过接收ACK的延时，sender端会结束打印“Handshake failed.Exiting”

![image-20251203113859454](assets/image-20251203113859454.png)

<center><b>图12 发送端握手失败结束

<div style="page-break-after: always; break-after: page;"></div>

#### **详细分析连接管理日志**

通过对比 Sender 和 Receiver 的日志，可以清晰地验证程序**完美实现了 可靠传输的三次握手和四次挥手状态机**。

**A. 连接建立（三次握手）**

日志显示双方严格遵循了 `SYN` -> `SYN-ACK` -> `ACK` 的流程。

<center><b>表1 连接建立日志

| **步骤** | **Sender 日志**      | **Receiver 日志**        | **状态说明**                         |
| -------- | -------------------- | ------------------------ | ------------------------------------ |
| **1**    | `[LOG] SEND SYN`     | `[LOG] RECV SYN`         | Sender 发起连接，Receiver 收到请求   |
| **2**    | `[LOG] RECV SYN-ACK` | `[LOG] SEND SYN-ACK`     | Receiver 同意并回复，Sender 收到确认 |
| **3**    | `[LOG] SEND ACK`     | `[LOG] RECV ACK`         | Sender 确认连接，Receiver 收到确认   |
| **结果** | `Handshake complete` | `Connection established` | **双向连接成功建立**                 |

**B. 连接断开（四次挥手）**

日志显示了标准的**双向关闭**流程，且序号逻辑严密。(以 1.jpg 测试为例（Seq=1814））：

<center><b>表2 连接断开日志(以1.jpg为例)

| **步骤** | **Sender 日志 (主动关闭)**          | **Receiver 日志 (被动关闭)**            | **逻辑验证**                               |
| -------- | ----------------------------------- | --------------------------------------- | ------------------------------------------ |
| **1**    | `[LOG] SEND FIN (seq=1814)`         | `[LOG] RECV FIN`                        | Sender 发送最后一个数据后的 FIN            |
| **2**    | `[LOG] RECV ACK for FIN (ack=1815)` | `[LOG] SEND ACK for FIN`                | Receiver 确认 Sender 的 FIN (Seq+1)        |
| **3**    | `[LOG] RECV FIN (seq=1814)`         | `[LOG] SEND FIN (seq=1814)`             | Receiver 发送自己的 FIN                    |
| **4**    | `[LOG] SEND ACK for FIN`            | `[LOG] RECV ACK for our FIN (ack=1815)` | Sender 确认 Receiver 的 FIN                |
| **5**    | `Entering TIME-WAIT`                | (程序退出)                              | Sender 进入 2MSL 等待，防止最后的 ACK 丢失 |

<div style="page-break-after: always; break-after: page;"></div>

#### **性能数据统计总结**

<center><b>表3 性能数据统计表

| **测试用例**       | **文件大小 (Bytes)** | **接收端耗时 (s)** | **接收端吞吐率 (Mbps)** | 发送端耗时 (s) | **发送端吞吐率 (Mbps)** | **备注**     |
| ------------------ | -------------------- | ------------------ | ----------------------- | -------------- | ----------------------- | ------------ |
| **1.jpg**          | 1,857,353 (1.77 MB)  | 0.5228             | **28.42**               | 2.5971         | 5.72                    | 正常         |
| **helloworld.txt** | 1,655,808 (1.58 MB)  | 0.4771             | **27.77**               | 2.5491         | 5.20                    | 正常         |
| **2.jpg**          | 5,898,505 (5.63 MB)  | 0.6043             | **78.09**               | 2.6550         | 17.77                   | 显著提升     |
| **3.jpg**          | 11,968,994 (11.4 MB) | 0.7932             | **120.71**              | 2.7523         | 34.79                   | **最佳性能** |

> *注：发送端耗时包含了强制的 2秒 TIME-WAIT 时间，因此发送端的吞吐率数值看起来较低。接收端吞吐率才是衡量数据传输能力的真实指标。

由结果可以看出：

**首先，吞吐量随文件增大而提升**：

- 小文件（1.5MB左右）吞吐率在 28 Mbps 左右。

- 中等文件（5.6MB）跃升至 78 Mbps。

- 大文件（11.4MB）达到了 **120.71 Mbps** 的峰值。


   这是 **RENO 拥塞控制的慢启动 ** 和 **拥塞避免** 算法的典型特征。文件越大，连接处于“拥塞窗口 (cwnd) 较高”状态的时间占比就越大，平均速度就被拉高了。小文件还没等窗口涨起来就发完了，所以平均速度较慢。

**其次，传输极其稳定**：对比 1.jpg 和 helloworld.txt，两者大小相近，接收端耗时也高度一致（0.52s vs 0.48s），说明协议的开销是固定的，没有任何异常卡顿。

### RENO 拥塞控制检测

​	为检测RENO拥塞控制算法是否正确实现，在本实验中我们添加了一些 RENO 拥塞控制状态日志，在不改变核心逻辑的前提下，通过打印详细日志来验证 RENO 算法的正确实现。具体体现在 `sender.cpp`中，在 RENO 拥塞控制的关键点（慢启动、拥塞避免、快速重传、快速恢复、超时）插入了 `[RENO]` 前缀的 cout语句，实时输出拥塞窗口、慢启动阈值等变量的变化。

​	本实验测试文件大小为7102 字节，在本地模拟 5% 丢包率下运行发送端和接收端，观察日志输出以确认 RENO 机制生效：

![image-20251225002654964](assets/image-20251225002654964.png)

<center><b>图13 RENO算法日志体现

通过上图，我们可以清晰地看到 TCP Reno 状态机在面对 5% 丢包率时的完整状态流转。日志中展现了所有核心机制（慢启动、拥塞避免、超时重传、快速重传、快速恢复）的行为，数值计算也符合 RFC 标准。以下是针对日志的详细逐行分析：

**(1)连接建立与初始化**

```powershell
[LOG] SEND SYN
[LOG] RECV SYN-ACK
[LOG] SEND ACK
Handshake complete
```

三次握手（SYN -> SYN-ACK -> ACK）逻辑正确，双方成功建立连接。

**(2)第一阶段：慢启动**

```powershell
[RENO] Timeout: seq=0, cwnd=1->1.0, ssthresh=2, rto=2000
[RENO] Slow Start: cwnd=1->2, ssthresh=2
[RENO] Congestion Avoidance: cwnd=2.5->3, ssthresh=2
```

**Timeout (seq=0)**: 刚开始发包就遇到了丢包（seq=0）。然后逻超时发生后，`cwnd` 被重置为 **1**。`ssthresh` 被设为 **2**（通常是 `max(2, cwnd/2)`，此时 `cwnd` 很小，取了下限 2）。**符合 Reno 规范**。收到新的 ACK 后，`cwnd` 从 1 增加到 2。因为 `cwnd (2) >= ssthresh (2)`，状态机立即切换到了拥塞避免。

**（3）第二阶段：拥塞避免与超时惩罚**

```powershell
[RENO] Timeout: seq=5, cwnd=3.66667->1.0, ssthresh=2, rto=400
```

在 `seq=5` 处再次发生超时。数超时前 `cwnd ≈ 3.67`。这是`ssthresh` 更新逻辑为$3.67 / 2 = 1.83$，取下限 **2**。日志显示 `ssthresh=2`，**正确**；然后`cwnd` 重置为 **1.0**，**正确**；`rto` 更新：RTO 变为 400ms，说明你、我们的的 RTT 测量（Jacobson 算法）在正常工作，根据网络状况更新了重传时间。

**（4）第三阶段：快速重传**

```powershell
[RENO] Fast Retransmit: seq=15, cwnd=4.5->5.25, ssthresh=2.25
```

**seq=15**时触发条件，收到 3 个重复 ACK。当前 `cwnd = 4.5`。$ssthresh = cwnd / 2 = 2.25$。日志显示 `2.25`。**完全正确**。进入快速恢复时，`cwnd` 应设置为 `ssthresh + 3` (3个重复ACK代表有3个包离开了网络)。**验证**：$2.25 + 3 = 5.25$。日志显示 `5.25`。**正确**。

```powershell
[RENO] Congestion Avoidance: cwnd=5.85->6.05, ssthresh=2.25
```

这里说明发送端收到了**新的 ACK**，标志着重传成功，退出了快速恢复状态，并将 `cwnd` 设置回了 `ssthresh` 附近（虽然这里显示已经长到了 5.85，因为期间又收到了几个 ACK），并重新进入拥塞避免模式（线性增长）。

**（5）第四阶段：连续的快速重传与恢复**

```
[RENO] Fast Retransmit: seq=23, cwnd=6.21667->6.10833, ssthresh=3.10833
[RENO] Fast Recovery: cwnd=7.10833
```

重新计算：

1. `cwnd` ≈ 6.21。
2. `ssthresh` = $6.21 / 2 \approx 3.108$。日志一致。
3. `cwnd` = $ssthresh + 3 = 3.108 + 3 = 6.108$。日志一致。

下一行 `cwnd=7.10833` 显示 `cwnd` 增加了 1。这代表**在快速恢复期间，每收到一个重复 ACK，cwnd 加 1**，标准的 Reno 行为，允许发送端在丢包恢复期间继续发送新数据。

**（6）第五阶段：快速重传失败转超时**

```powershell
[RENO] Fast Retransmit: seq=37, cwnd=5->5.5, ssthresh=2.5
[RENO] Timeout: seq=38, cwnd=5.7->1.0, ssthresh=2.85, rto=400
```

​	在 `seq=37` 处触发了快速重传,**紧接着**在 `seq=38` 处发生了超时。这通常发生在一个窗口内丢失了**多个**数据包时。标准 Reno 算法一次快速重传只能恢复一个包。当第一个包（37）重传成功后，ACK 确认了 37，但卡在了 38（因为 38 也丢了）。此时没有足够的后续数据包来触发新的 3 个重复 ACK，导致发送端“僵死”，最终只能等待 RTO 超时。超时后 `ssthresh` 再次减半（$5.7 / 2 = 2.85$），`cwnd` 归 1。**处理完全符合逻辑**。

![Code_Generated_Image](assets/Code_Generated_Image.png)

<center><b>图14 RENO算法可视化

综上，汇总上述分析，绘制RENO拥塞控制基于日志的可视化图像，验证编写算法的正确。

### 不同窗口检测

分别按照1、4、8、16、32、64的窗口大小测试给出的文件，整理结果如下表所示：

<center><b>表4 不同窗口传输性能结果表

| 窗口   | **1.jpg (1.8MB)** | **2.jpg (5.6MB)** | **3.jpg (11.4MB)** | **helloworld (1.6MB)** | **性能**     |
| ------ | ----------------- | ----------------- | ------------------ | ---------------------- | ------------ |
| **64** | 28.42             | 78.09             | 120.71             | 27.77                  | **最优**     |
| **32** | 28.86             | 77.24             | **134.22**         | 27.19                  | 正常波动     |
| **16** | 29.51             | 76.54             | 124.86             | 26.06                  | 无明显下降   |
| **8**  | 29.52             | 74.71             | 118.59             | 26.62                  | 很高         |
| **4**  | **30.40**         | 77.55             | 127.13             | 25.87                  | 很高         |
| **1 ** | **25.85**         | **58.98**         | **82.66**          | **21.84**              | **明显下降** |

​	通过这组数据，我们能清楚地看到**接收窗口大小 ** 对传输性能的影响。由于是在**本地回环 (127.0.0.1)** 环境下测试，**RTT (往返时延) 极低**，这使得实验结果呈现出一种特殊的规律：只有在窗口极小（Win=1）时性能才有明显下降，而只要窗口稍大，性能就基本由 CPU 和 硬盘 I/O 决定了。以下是整理后的数据表格和深度原理分析。

1. **大文件更能体现性能差距**：在传输最大的 `3.jpg` 时，窗口从 64 降到 1，吞吐量从 **~120 Mbps** 下降到了 **~82 Mbps**，跌幅约为 **31.5%**。而小文件（如 1.jpg）受限于启动开销（慢启动），窗口大小的影响不明显。
2. **本地环境下，小窗口依然很快**：通过结果惊讶的发现小文件（1.jpg）在`Win=4` 和 `Win=64` 速度差不多。搜集资料发现，这是因为 **本地回环的 RTT 极短**（可能只有几微秒）。即使一次只发 4 个包，ACK 回来得太快了，发送端几乎不需要等待就可以发下一批，流水线几乎没断过。
3. **Win=1 (停等协议) 是性能拐点**：只有当窗口降为 1 时，协议变成了**停等协议**（发一个，等一个）。即使 RTT 再短，CPU 处理、线程切换、日志打印的开销使得“等待”变得可感知，导致吞吐量明显下滑。

要理解这个现象，接下来引入一个核心公式：**带宽时延积 **。理论最大吞吐量公式：

<img src="assets/image-20251128171843457.png" alt="image-20251128171843457" style="zoom:55%;" />

**场景 A：本地回环** 

**RTT 极小**：假设本地 RTT 为 0.0005秒 (0.5ms)。

测试 Win=4：$$Throughput = \frac{4 \times 1024 \times 8}{0.0005} \approx 65 \text{ Mbps}$$

由于程序里有大量的 `cout` 打印日志和文件写入操作（I/O），这些操作的耗时可能远大于网络传输。所以在本地测试中，**瓶颈主要在 CPU/硬盘 I/O，而不是网络窗口**。只要窗口 > 1，网络就能喂饱 CPU，所以 Win=4 和 Win=64 看起来差不多。

**场景 B：真实网络 (如果放到两台电脑间测)**

**RTT 较大**：假设是局域网 WiFi，RTT = 0.01秒 (10ms)。

测试 Win=4：$$Throughput = \frac{4 \times 1024 \times 8}{0.01} \approx 3.2 \text{ Mbps}$$

测试 Win=64：$$Throughput = \frac{64 \times 1024 \times 8}{0.01} \approx 52.4 \text{ Mbps}$$

这里我们推测如果在真实网络环境下，**Win=4 和 Win=64 的差距会拉大到 10 倍以上**。

所以综上所述，本部分实验可以得出下列结论：

​	首先，流量控制生效实验数据显示，随着窗口大小的改变，吞吐率呈现预期的变化趋势，证明了**流量控制机制**在协议栈中生效。

​	其次，窗口大小对性能的影响：
1. 在**流水线模式**（Win > 1）下，由于本地环境 RTT 极低，带宽时延积（BDP）较小，较小的窗口（如 4）即可达到链路或 IO 的性能瓶颈。
2. 在**停等模式**（Win = 1）下，发送方必须等待每一个 ACK 才能发送下一个包，线程切换和处理时延无法被流水线掩盖，导致吞吐率出现显著下降（在大文件传输中下降约 30%）。

​	最后是系统瓶颈分析，在 Win >= 4 时，吞吐率趋于稳定(~120 Mbps)，说明此时限制性能的不再是网络协议的窗口大小，而是**系统 I/O或控制台日志打印**的开销。

### 不同丢包率测试

本次实验测测采用Router程序用来网络环境模拟。它用于在“客户端（Sender）”和“服务器（Receiver）”之间充当中间人。它的核心作用是**模拟不可靠的网络传输**，具体功能如下：

1. **中间转发：** 它工作在应用层。你的客户端不直接把数据发给服务器，而是发给 Router；Router 再把数据转发给服务器 。
2. **模拟丢包：** 它可以根据你设定的“丢包率（%）”，随机丢弃来自客户端的数据包，用来测试你的协议是否具备**超时重传**机制。
3. **模拟延时：** 它可以设置毫秒（ms）级的延时，模拟网络拥堵，用来测试你的协议在**高 RTT（往返时间）** 下的表现。
4. **单向处理机制：**
  - **Client $\rightarrow$ Server：** Router 会进行丢包或延时处理 4。
  - **Server $\rightarrow$ Client：** Router **不做处理**，直接转发（通常用于返回 ACK 确认包）

测试流程及测试IP与端口号如下图所示：

![image-20251128161930667](assets/image-20251128161930667.png)

<center><b>图15 使用Router程序原理及IP设置
本次测试均采用窗口大小为64进行测试。


<center><b>表5 不同丢包率传输性能结果表

|           **测试用例**            | **接收端耗时 (s)**                    | **接收端吞吐率 (Mbps)** | **丢包率** |
| :-------------------------------: | ------------------------------------- | ----------------------- | ---------- |
|     **1.jpg<br />(1.77 MB)**      | 4.5268                                | **3.2824**              | 0%         |
|                                   | 73.1833<br />(多次测量，确有大幅升高) | 0.20303                 | 3%         |
|                                   | 48.778                                | 0.30462                 | 5%         |
|                                   | 60.2311                               | 0.24667                 | 10%        |
|     **2.jpg<br />(5.63 MB)**      | 15.8227                               | 2.9823                  | 0%         |
|                                   | 209.812                               | 0.224907                | 3%         |
|                                   | 219.906                               | 0.214583                | 5%         |
|                                   | 208.908                               | 0.22588                 | 10%        |
|     **3.jpg<br /> (11.4 MB)**     | 26.0143                               | 3.68074                 | 0%         |
|                                   | 353.443                               | 0.270912                | 3%         |
|                                   | 353.032                               | 0.271227                | 5%         |
|                                   | 336.095                               | 0.284896                | 10%        |
| **helloworld.txt<br />(1.58 MB)** | 3.2997                                | 4.01444                 | 0%         |
|                                   | 50.4292                               | 0.262675                | 3%         |
|                                   | 37.5526                               | 0.352744                | 5%         |
|                                   | 37.1875                               | 0.356207                | 10%        |

> *注：此实验部分，即使router.exe的丢包率设置为0%，传输速度也比前述实验的sender直接发送给receiver的速度慢很多，因为传输经过router存在存储转发时延、上下文切换等环节耗时。

<img src="assets/image-20251203103817079.png" alt="image-20251203103817079" style="zoom:50%;" />

<center><b>图16 不同丢包率环境下文件接收端耗时

<div style="page-break-after: always; break-after: page;"></div>

通过对比基准环境（0% 丢包）与有损环境（3%、5%、10% 丢包）的实验数据，详细分析得出以下结论：

​	**首先，最直观的现象是性能的断崖式下跌**，一旦引入丢包（即便仅有 3%），传输性能即发生**断崖式下跌**。

在无丢包环境下，吞吐率维持在 3~4 Mbps（如 1.jpg 为 3.28 Mbps）；而在 3% 丢包环境下，吞吐率瞬间暴跌至 0.2~0.3 Mbps，性能降幅高达 10 到 15 倍。

这一现象有力验证了本协议所采用的 **“超时重传 + 拥塞窗口重置”** 策略的执行逻辑，但也暴露了其对性能的副作用：
- **RTO 惩罚**：代码设定的最小 RTO 为 200ms。一旦发生丢包，发送端即被迫停止发送至少 0.2 秒。
- **慢启动惩罚**：每次超时后，拥塞窗口被强制重置为 1。这意味着发送端此前积累的流水线发送能力瞬间归零，必须重新经历慢启动过程。
- **恶性循环**：在 3% 的丢包率下，系统往往在窗口尚未充分扩张时便再次遭遇丢包，导致发送端长期由于“等待超时”和“慢启动”而处于低效运行状态，有效传输时间被极度压缩。

​	**其次，在高丢包率下的性能较稳**：观察 3%、5% 和 10% 的丢包数据可以发现一个显著特征：当丢包率从 3% 增加到 10% 时，性能并未进一步显著恶化，而是维持在一个低水平的“地板”上（约 0.2~0.3 Mbps）。这表明在 3% 丢包率时，传输机制已退化至接近 **“停等协议”** 的极限状态。此时，**200ms 的固定 RTO 等待成为了绝对的主导因素**。无论丢失的是 3 个包还是 10 个包，系统的主要耗时皆消耗在超时等待上。此时，网络带宽与处理能力不再是瓶颈，真正的瓶颈在于协议机制本身的等待逻辑。

​	**最后是数据波动性与随机事件影响**：实验中出现个别反直觉的数据，例如 1.jpg 在 3% 丢包时的耗时（73秒）反而高于 10% 丢包时（60秒）。这也反映了网络传输中**随机性**的影响。

- **概率分布**：丢包属于随机事件。在小样本测试中，若不幸遭遇连续丢包（导致 RTO 指数退避，如翻倍至 400ms），或丢包发生在握手/挥手等关键阶段，均会显著拉长总耗时。
- **样本量影响**：对于小文件（1.jpg），少量的偶发性丢包会对结果产生较大扰动；而对于大文件（3.jpg），随着样本量的增加，这种随机性被平摊，数据因此呈现出更高的稳定性。

综上所述,实验结果符合预期，成功验证了“可靠传输”机制的有效性，同时也生动展示了在恶劣网络环境下，**“可靠性”与“效率”之间存在的必然权衡**。

<div style="page-break-after: always; break-after: page;"></div>

## 心得体会

​	通过本次实验，我从零开始在用户空间基于 UDP 实现了一套包含连接管理、差错控制、流量控制及拥塞控制的可靠传输协议。这一过程不仅让我将课堂上抽象的计算机网络理论转化为具体的代码逻辑，更让我在调试与性能分析中对 TCP 协议的设计哲学有了深刻的理解。以下是我在实验过程中的几点核心思考：

**1.状态机的复杂性**。 在理论学习中，TCP 的三次握手和滑动窗口似乎逻辑简单明了。但在实际编码中，我深刻体会到维护协议“状态”的艰难。特别是发送端采用了多线程架构（发送线程、ACK 处理线程、超时重传线程），如何利用互斥锁和条件变量保证共享状态（如 `base`, `nextseq`, `cwnd`）的一致性是一个巨大的挑战。例如，在处理 ACK 时需要同时更新 RTT、滑动窗口和触发重传，稍有不慎就会导致死锁或窗口滑动异常。这让我认识到，协议栈的健壮性不仅取决于算法本身，更取决于对并发模型的精准控制。

**2. 对“可靠性代价”的直观认知：性能与可靠性的权衡** 。在丢包率测试中，我观察到了极具冲击力的现象：仅仅 3% 的丢包率就导致吞吐量从 3.28 Mbps 暴跌至 0.2 Mbps，性能下降了十几倍。通过分析日志，我意识到这是朴素的 RENO 算法与固定 RTO 机制带来的代价。一旦丢包，发送端不仅要等待至少 200ms 的超时时间（在此期间链路几乎是空闲的），而且 `cwnd` 会被重置为 1，导致传输“一夜回到解放前”。这让我深刻理解了为什么现代 TCP 协议致力于优化丢包后的恢复速度，以及为什么快速重传对于维持高吞吐量如此重要。

**3. 对滑动窗口与 BDP（带宽时延积）的重新审视**。 在不同窗口大小的测试中，我发现了一个反直觉的现象：在本地回环测试中，窗口大小为 4 和 64 时的性能差异并不明显。经过查阅资料和思考，我明白了这是因为本地环境 RTT 极低（微秒级），导致带宽时延积（BDP）很小，即使很小的窗口也能填满“管道”。这提示我，在真实的广域网（高延时）环境中，滑动窗口的作用才会真正凸显。这一发现让我学会了在分析网络性能时，不能只看单一指标，而要结合 RTT、带宽和窗口大小进行综合建模。

**4. 机制设计的细节决定成败** 实验中可以改进的地方还有很多。例如，目前的 SACK 实现较为简单，仅覆盖了 ACK 后的 8 个包，面对大规模突发丢包时效率有限。此外，RTO 的计算完全依赖 Jacobson 算法，但在 RTT 波动剧烈时（如模拟丢包环境），RTO 的指数退避策略显得过于保守。这些细节让我意识到，TCP 协议历经几十年的演进，每一个看似不起眼的参数（如 RTO 的最小值、快速恢复的阈值）背后都是无数次工程实践的结晶。

​	总而言之，本次实验是一次从知其然到知其所以然的跨越。我不仅掌握了 Socket 编程和多线程协作的技巧，更重要的是建立了**一种在不可靠的信道上构建可靠抽象**的系统设计思维，这对未来的学习和工程实践都大有裨益。

<div style="page-break-after: always; break-after: page;"></div>

## 附录

### 编译说明

**直接编译 (MinGW/G++)**：

```powershell
g++ -o sender.exe sender.cpp -lws2_32
g++ -o receiver.exe receiver.cpp -lws2_32
```

### 使用说明

**启动接收端**：

```powershell
./receiver.exe <bind_ip> <port> <out_file> [loss_rate] [win_size]
```

**启动发送端**：

```powershell
./sender.exe <dest_ip> <port> <in_file> <mss> [win_size] [loss_rate]
```

**示例**：

```powershell
# 接收端 (窗口64, 无丢包)
.\receiver.exe 127.0.0.1 8080 .\test_output\testhelloworld.txt 0 64

# 发送端 (窗口64, mss1024,无丢包)
.\sender.exe 127.0.0.1 8080 .\helloworld.txt 1024 64 0
```



