#include "common.h"
#include "packet.h"
#include <iostream>
#include <fstream>
#include <map>
#include <chrono>
#include <thread>

using namespace std;

// 接收端主程序
int main(int argc, char** argv) {
    // 参数检查：至少需要绑定IP、端口、输出文件
    if (argc < 4) {
        cout << "Usage: receiver <bind_ip> <port> <out_file> [loss_rate] [win_size]\n";
        return 1;
    }
    string bind_ip = argv[1];
    int port = atoi(argv[2]);
    string out_file = argv[3];
    double loss = 0.0;
    if (argc >= 5) loss = atof(argv[4]);
    uint16_t recv_win = 32;
    if (argc >= 6) recv_win = atoi(argv[5]);

    // 初始化Socket库
    init_sockets();
    srand((unsigned)time(nullptr));

    // 创建UDP Socket
    SOCKET sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock == INVALID_SOCKET) { perror("socket"); return 1; }

    // 设置接收超时
    DWORD timeout = 200;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (char*)&timeout, sizeof(timeout));

    // 绑定地址
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, bind_ip.c_str(), &addr.sin_addr);

    if (bind(sock, (sockaddr*)&addr, sizeof(addr)) < 0) { perror("bind"); return 1; }

    // 打开输出文件
    ofstream ofs(out_file, ios::binary);
    if (!ofs) { cerr << "Cannot open out file\n"; return 1; }

    cout << "Receiver listening on " << bind_ip << ":" << port << "\n";

    sockaddr_in peer{}; socklen_t plen = sizeof(peer);

    // --- 三次握手（被动打开）---
    uint32_t expect_seq = 0;
    cout << "Waiting for handshake..." << endl;
    while (true) {
        uint8_t buf[1500];
        int n = recvfrom(sock, (char*)buf, sizeof(buf), 0, (sockaddr*)&peer, &plen);
        if (n <= 0) continue;
        
        // cout << "[DEBUG] Received " << n << " bytes" << endl; // Optional debug
        
        Packet pkt;
        if (!Packet::parse(buf, n, pkt)) {
             // cout << "[DEBUG] Checksum failed or invalid packet" << endl;
             continue;
        }
        
        if (pkt.hdr.flags & FLAG_SYN) {
            cout << "[LOG] RECV SYN" << endl;
            uint32_t syn_seq = ntohl(pkt.hdr.seq);
            // 发送SYN-ACK（ack = syn_seq + 1，自己的seq = 0）
            uint32_t my_seq = 0;
            Packet synack;
            synack.hdr.seq = htonl(my_seq);
            synack.hdr.ack = htonl(syn_seq + 1);
            synack.hdr.flags = FLAG_SYN | FLAG_ACK;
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
                if (m <= 0) { 
                    cout << "[DEBUG] No response, retrying..." << endl;
                    this_thread::sleep_for(chrono::milliseconds(80)); 
                    continue; 
                }
                Packet p2;
                if (!Packet::parse(rbuf, m, p2)) {
                    cout << "[DEBUG] Failed to parse packet" << endl;
                    continue;
                }
                cout << "[DEBUG] Received packet with flags: " << (int)p2.hdr.flags 
                     << ", ack: " << ntohl(p2.hdr.ack) << endl;
                if ((p2.hdr.flags & FLAG_ACK) && !(p2.hdr.flags & FLAG_SYN)) {
                    uint32_t acknum = ntohl(p2.hdr.ack);
                    // ACK应该确认我们的SYN-ACK的seq+1
                    cout << "[DEBUG] Checking ACK: acknum=" << acknum << ", expected=" << (my_seq + 1) << endl;
                    if (acknum >= my_seq + 1) {
                        cout << "[LOG] RECV ACK" << endl;
                        got_ack = true;
                        break;
                    }
                }
            }
            
            if (!got_ack) {
                cout << "[ERROR] Failed to complete handshake" << endl;
                continue; // 继续等待新的SYN
            }
            
            expect_seq = 0; // 从0开始数据序列
            cout << "Connection established\n";
            break;
        }
    }

    // --- 数据接收循环 ---
    map<uint32_t, vector<uint8_t>> buffer; // 缓冲区，用于乱序到达的数据
    size_t total_bytes = 0;
    auto tstart = chrono::steady_clock::now();

    while (true) {
        uint8_t buf[1500];
        int n = recvfrom(sock, (char*)buf, sizeof(buf), 0, (sockaddr*)&peer, &plen);
        if (n <= 0) continue;
        Packet pkt;
        if (!Packet::parse(buf, n, pkt)) continue;

        // 模拟丢失
        if (loss > 0.0) {
            double r = (double)rand() / RAND_MAX;
            if (r < loss) continue;
        }

        // FIN处理（对等方想要关闭）
        if (pkt.hdr.flags & FLAG_FIN) {
            cout << "[LOG] RECV FIN" << endl;
            uint32_t peer_fin_seq = ntohl(pkt.hdr.seq);
            // 1) ACK对等方的FIN
            Packet ack;
            ack.hdr.seq = 0;
            ack.hdr.ack = htonl(peer_fin_seq + 1);
            ack.hdr.flags = FLAG_ACK;
            ack.hdr.win = htons(recv_win);
            ack.hdr.len = 0;
            ack.hdr.sack_mask = 0;
            auto ab = ack.serialize();
            sendto(sock, (char*)ab.data(), (int)ab.size(), 0, (sockaddr*)&peer, plen);
            cout << "[LOG] SEND ACK for FIN" << endl;

            // 2) 发送我们的FIN（被动关闭）
            Packet fin;
            fin.hdr.seq = htonl(expect_seq);
            fin.hdr.ack = 0;
            fin.hdr.flags = FLAG_FIN;
            fin.hdr.win = htons(recv_win);
            fin.hdr.len = 0;
            fin.hdr.sack_mask = 0;
            auto fbuf = fin.serialize();

            // 重传直到收到我们FIN的ACK
            bool got_ack_for_fin = false;
            for (int i = 0; i < 12 && !got_ack_for_fin; ++i) {
                sendto(sock, (char*)fbuf.data(), (int)fbuf.size(), 0, (sockaddr*)&peer, plen);
                cout << "[LOG] SEND FIN (seq=" << expect_seq << ")" << endl;
                uint8_t rbuf[1500];
                socklen_t l = sizeof(peer);
                int m = recvfrom(sock, (char*)rbuf, sizeof(rbuf), 0, (sockaddr*)&peer, &l);
                if (m <= 0) { this_thread::sleep_for(chrono::milliseconds(100)); continue; }
                Packet p2;
                if (!Packet::parse(rbuf, m, p2)) continue;
                if (p2.hdr.flags & FLAG_ACK) {
                    uint32_t acknum = ntohl(p2.hdr.ack);
                    if (acknum >= expect_seq + 1) {
                        cout << "[LOG] RECV ACK for our FIN (ack=" << acknum << ")" << endl;
                        got_ack_for_fin = true;
                        break;
                    }
                }
            }

            break; // 退出接收循环并关闭
        }

        // 处理普通的数据包
        uint32_t seq = ntohl(pkt.hdr.seq);
        uint16_t payload_len = ntohs(pkt.hdr.len);

        if (seq == expect_seq) {
            if (payload_len) {
                ofs.write((char*)pkt.payload.data(), payload_len);
                total_bytes += payload_len;
            }
            expect_seq++;
            // 检查缓冲区
            while (buffer.count(expect_seq)) {
                auto &v = buffer[expect_seq];
                ofs.write((char*)v.data(), v.size());
                total_bytes += v.size();
                buffer.erase(expect_seq);
                expect_seq++;
            }
        } else if (seq > expect_seq) {
            if (!buffer.count(seq)) buffer[seq] = pkt.payload;
        }

        // 发送带有SACK掩码的ACK
        uint8_t sack = 0;
        for (int i = 1; i <= 8; ++i) {
            if (buffer.count(expect_seq + i)) sack |= (1 << (i-1));
        }
        Packet ackpkt;
        ackpkt.hdr.seq = 0;
        ackpkt.hdr.ack = htonl(expect_seq);
        ackpkt.hdr.flags = FLAG_ACK;
        ackpkt.hdr.win = htons(recv_win);
        ackpkt.hdr.len = 0;
        ackpkt.hdr.sack_mask = sack;
        auto ackbuf = ackpkt.serialize();
        sendto(sock, (char*)ackbuf.data(), (int)ackbuf.size(), 0, (sockaddr*)&peer, plen);
    }

    // 计算并输出统计信息
    auto tend = chrono::steady_clock::now();
    double seconds = chrono::duration<double>(tend - tstart).count();
    cout << "Received " << total_bytes << " bytes in " << seconds << " s\n";
    if (seconds > 0) cout << "Throughput: " << (total_bytes * 8.0 / seconds / 1e6) << " Mbps\n";

    ofs.close();
    closesocket(sock);
    cleanup_sockets();
    return 0;
}
