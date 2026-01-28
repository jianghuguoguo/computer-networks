#include "common.h"
#include "packet.h"
#include <iostream>
#include <fstream>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <unordered_map>
#include <atomic>
#include <ctime>
#include <cmath>

using namespace std;

// 发送缓冲区的结构体，用于跟踪重传和确认
struct SentPacket {
    vector<uint8_t> buf;
    chrono::steady_clock::time_point sent_time;
    bool acked = false;
    uint32_t seq;
    int retrans_count = 0;
};

int main(int argc, char** argv) {
    // 参数检查：至少需要目标IP、端口、输入文件、MSS
    if (argc < 5) {
        cout << "Usage: sender <dest_ip> <port> <in_file> <mss> [win_size] [loss_rate]\n";
        return 1;
    }
    string dest_ip = argv[1];
    int port = atoi(argv[2]);
    string in_file = argv[3];
    int mss = atoi(argv[4]);
    uint16_t win_size = 32;
    if (argc >= 6) win_size = atoi(argv[5]);
    double loss = 0.0;
    if (argc >= 7) loss = atof(argv[6]);

    // 初始化Socket库
    init_sockets();
    srand((unsigned)time(nullptr));
    
    // 创建UDP Socket
    SOCKET sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock == INVALID_SOCKET) { perror("socket"); return 1; }

    // 设置接收超时
    DWORD timeout = 100;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (char*)&timeout, sizeof(timeout));

    // 填充目标地址结构体
    sockaddr_in peer{}; peer.sin_family = AF_INET; peer.sin_port = htons(port);
    inet_pton(AF_INET, dest_ip.c_str(), &peer.sin_addr);
    socklen_t plen = sizeof(peer);

    // 打开文件
    ifstream ifs(in_file, ios::binary);
    if (!ifs) { cerr << "Cannot open input file\n"; return 1; }

    // 连接握手：发送SYN，等待SYN-ACK
    Packet syn; 
    syn.hdr.seq = 0; 
    syn.hdr.ack = 0;
    syn.hdr.flags = FLAG_SYN; 
    syn.hdr.win = htons(win_size);
    syn.hdr.len = 0;
    syn.hdr.sack_mask = 0;
    auto synbuf = syn.serialize();
    bool handshake_success = false;
    for (int retry = 0; retry < 5; retry++) {
        sendto(sock, (char*)synbuf.data(), (int)synbuf.size(), 0, (sockaddr*)&peer, plen);
        cout << "[LOG] SEND SYN" << endl;
        uint8_t rbuf[1500];
        int n = recvfrom(sock, (char*)rbuf, sizeof(rbuf), 0, (sockaddr*)&peer, &plen);
        if (n > 0) {
            Packet r; 
            if (Packet::parse(rbuf, n, r)) {
                if ((r.hdr.flags & (FLAG_SYN|FLAG_ACK)) == (FLAG_SYN|FLAG_ACK)) {
                    cout << "[LOG] RECV SYN-ACK" << endl;
                    
                    // 发送ACK（握手的第三部分），确认SYN
                    Packet ack;
                    ack.hdr.seq = 0;
                    // 确认接收方的序列号（r.hdr.seq）+1
                    ack.hdr.ack = htonl(ntohl(r.hdr.seq) + 1);
                    ack.hdr.flags = FLAG_ACK;
                    ack.hdr.win = htons(win_size);
                    ack.hdr.len = 0;
                    ack.hdr.sack_mask = 0;
                    auto ackbuf = ack.serialize();
                    sendto(sock, (char*)ackbuf.data(), (int)ackbuf.size(), 0, (sockaddr*)&peer, plen);
                    cout << "[LOG] SEND ACK" << endl;

                    cout << "Handshake complete" << endl;
                    handshake_success = true;
                    break;
                }
            }
        }
    }

    if (!handshake_success) {
        cerr << "Handshake failed. Exiting." << endl;
        closesocket(sock);
        cleanup_sockets();
        return 1;
    }

    // 文件读取与分片
    vector<vector<uint8_t>> chunks;
    ifs.seekg(0, ios::end);
    size_t file_size = ifs.tellg();
    ifs.seekg(0, ios::beg);
    cout << "File size: " << file_size << " bytes\n";
    
    while (!ifs.eof()) {
        vector<uint8_t> data(mss);
        ifs.read((char*)data.data(), mss);
        streamsize got = ifs.gcount();
        if (got <= 0) break;
        data.resize((size_t)got);
        chunks.push_back(move(data));
    }
    cout << "Total chunks: " << chunks.size() << "\n";
    ifs.close();
    // 滑动窗口控制变量
    uint32_t base = 0;//最早未被确认的包的序列号
    uint32_t nextseq = 0;
    unordered_map<uint32_t, SentPacket> sent; // 已发送包的映射(用于重传)
    mutex mtx; 
    condition_variable cv;// 条件变量，用于“窗口满了等待”和“收到ACK唤醒”
    atomic<bool> done(false);

    // RENO拥塞控制变量：cwnd以包为单位，ssthresh
    double cwnd = 1.0;
    double ssthresh = 64.0;
    
    // RTT测量和动态RTO
    double srtt = 0.0;
    double rttvar = 0.0;
    double rto = 1000.0;
    bool first_rtt = true;
    
    // 快速重传
    uint32_t last_ack = 0;
    int dup_ack_count = 0;

    auto tstart = chrono::steady_clock::now();

    // ------------发送线程：负责发送数据包---------------------------------------------------------------------
    auto send_thread = thread([&]{
        while (true) {
            unique_lock<mutex> lk(mtx);
            if (base >= chunks.size()) break;
            uint32_t effective_win = min<uint32_t>(win_size, (uint32_t)max(1.0, floor(cwnd)));
            // 流量控制：如果窗口已满，等待条件变量唤醒
            cv.wait(lk, [&]{ return (nextseq - base) < effective_win || base >= chunks.size(); });
            if (base >= chunks.size()) break;
            // 如果在窗口内，且还有数据要发
            if (nextseq < chunks.size() && (nextseq - base) < effective_win) {
                Packet p;
                p.hdr.seq = htonl(nextseq);
                p.hdr.ack = 0;
                p.hdr.flags = 0;
                p.hdr.len = htons((uint16_t)chunks[nextseq].size());
                p.hdr.win = htons(win_size);
                p.hdr.sack_mask = 0;
                p.payload = chunks[nextseq];
                auto buf = p.serialize();
                bool send_success = false;
                //模拟丢包
                if (loss <= 0.0 || ((double)rand()/RAND_MAX) >= loss) {
                    int ret = sendto(sock, (char*)buf.data(), (int)buf.size(), 0, (sockaddr*)&peer, plen);
                    send_success = (ret > 0);
                }
                if (send_success || loss > 0.0) {
                    SentPacket sp; 
                    sp.buf = buf; 
                    sp.sent_time = chrono::steady_clock::now(); 
                    sp.acked = false; 
                    sp.seq = nextseq;
                    sp.retrans_count = 0;
                    sent[nextseq] = move(sp);
                    nextseq++;
                }
            }
        }
    });

    // ------------ACK处理线程：处理接收到的ACK和SACK---------------------------------------------------------------------
    auto ack_thread = thread([&]{
        uint8_t rbuf[1500];
        while (true) {
            if (done.load()) break;
            int n = recvfrom(sock, (char*)rbuf, sizeof(rbuf), 0, (sockaddr*)&peer, &plen);
            if (n <= 0) {
                int err = WSAGetLastError();
                // 如果不是超时错误，或者即使是超时但任务已完成，则退出
                if (err != WSAETIMEDOUT && err != WSAEWOULDBLOCK) {
                    unique_lock<mutex> lk(mtx);
                    if (base >= chunks.size() || done.load()) break;
                }
                continue;
            }
            Packet ackp; 
            if (!Packet::parse(rbuf, n, ackp)) continue;
            // 处理ACK
            if (ackp.hdr.flags & FLAG_ACK) {
                uint32_t ack = ntohl(ackp.hdr.ack);
                auto recv_time = chrono::steady_clock::now();
                unique_lock<mutex> lk(mtx);
                // 1.---处理在途包的ACT,更新RTT(仿照Jacobson算法)---
                if (ack > base && sent.count(base)) {
                    auto rtt_sample = chrono::duration<double, milli>(recv_time - sent[base].sent_time).count();
                    if (first_rtt) {
                        srtt = rtt_sample;
                        rttvar = rtt_sample / 2.0;
                        first_rtt = false;
                    } else {
                        const double alpha = 0.125;
                        const double beta = 0.25;
                        rttvar = (1 - beta) * rttvar + beta * abs(srtt - rtt_sample);
                        srtt = (1 - alpha) * srtt + alpha * rtt_sample;
                    }
                    rto = srtt + max(1.0, 4.0 * rttvar);
                    rto = max(200.0, min(rto, 2000.0));
                }
                // 2.---处理重复ACK和拥塞控制---
                if (ack == last_ack && ack < chunks.size()) {
                    dup_ack_count++;
                    if (dup_ack_count == 3) {
                        if (sent.count(ack)) {
                            auto &sp = sent[ack];
                            sendto(sock, (char*)sp.buf.data(), (int)sp.buf.size(), 0, (sockaddr*)&peer, plen);
                            sp.sent_time = chrono::steady_clock::now();
                            sp.retrans_count++;
                        }
                        // 快速恢复
                        ssthresh = max(2.0, cwnd / 2.0);
                        cwnd = ssthresh + 3.0;
                    } else if (dup_ack_count > 3) {
                        cwnd += 1.0;//快速恢复期，每收到一个重复ACK，拥塞窗口加1
                    }
                // 3.---正常ACK处理---
                } else if (ack > last_ack) {
                    dup_ack_count = 0;
                    last_ack = ack;
                    uint32_t old_base = base;
                    //滑动窗口推进
                    while (base < ack && base < chunks.size()) {
                        if (sent.count(base)) {
                            sent[base].acked = true;
                            sent.erase(base);
                        }
                        base++;
                    }
                    //拥塞窗口调整(RENO的慢启动和拥塞避免)
                    if (base > old_base) {
                        if (cwnd < ssthresh) {
                            cwnd += 1.0;
                        } else {
                            cwnd += 1.0 / max(1.0, floor(cwnd));
                        }
                    }
                }
                //SACK处理
                uint8_t sack = ackp.hdr.sack_mask;
                for (int i = 0; i < 8; i++) {
                    uint32_t sack_seq = ack + i + 1;
                    // 计算掩码位，掩码是1就标记该包为已确认，否则检查是否需要重传
                    if (sack & (1 << i)) {
                        if (sent.count(sack_seq)) {
                            sent[sack_seq].acked = true;
                        }
                    } else {
                        //激进重传未确认的SACK包
                        if (sent.count(sack_seq) && !sent[sack_seq].acked) {
                            auto &sp = sent[sack_seq];
                            auto elapsed = chrono::duration_cast<chrono::milliseconds>(recv_time - sp.sent_time).count();
                            if (elapsed > rto / 2 && sp.retrans_count < 3) {
                                //不必死等RTO，经过RTO一半时间就重传
                                sendto(sock, (char*)sp.buf.data(), (int)sp.buf.size(), 0, (sockaddr*)&peer, plen);
                                sp.sent_time = recv_time;
                                sp.retrans_count++;
                            }
                        }
                    }
                }
                cv.notify_all();//唤醒发送线程 
            }
        }
    });

    // -----------------重传循环----------------------------------------------------------------------------------
    while (true) {
        this_thread::sleep_for(chrono::milliseconds(50));//防止CPU空转
        unique_lock<mutex> lk(mtx);
        if (base >= chunks.size()) break;
        auto now = chrono::steady_clock::now();
        bool timeout_occurred = false;
        double current_rto = rto;
        
        vector<uint32_t> timeout_seqs;
        // 1.扫描阶段：找出所有超时的包
        for (auto &kv : sent) {
            if (kv.second.acked) continue;
            auto dur = chrono::duration_cast<chrono::milliseconds>(now - kv.second.sent_time).count();
            if (dur > current_rto) {
                timeout_seqs.push_back(kv.first);
            }
        }
        //2.重传阶段：重传所有超时的包
        for (auto seq : timeout_seqs) {
            if (sent.count(seq) && !sent[seq].acked) {
                auto &sp = sent[seq];
                int ret = sendto(sock, (char*)sp.buf.data(), (int)sp.buf.size(), 0, (sockaddr*)&peer, plen);
                if (ret > 0) {
                    sp.sent_time = chrono::steady_clock::now();
                    sp.retrans_count++;
                    // 超时发生，调整拥塞控制参数
                    if (!timeout_occurred) {
                        ssthresh = max(2.0, cwnd/2.0);
                        cwnd = 1.0;
                        rto = min(rto * 2.0, 4000.0);
                        dup_ack_count = 0;
                        timeout_occurred = true;//一次扫描只触发一次惩罚
                    }
                }
            }
        }
    }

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
    auto tend = chrono::steady_clock::now();
    double seconds = chrono::duration<double>(tend - tstart).count();
    cout << "Transmitted " << file_size << " bytes in " << seconds << " s\n";
    if (seconds > 0) {
        cout << "Throughput: " << (file_size * 8.0 / seconds / 1e6) << " Mbps\n";
    }

    closesocket(sock);
    cleanup_sockets();
    cout << "Done sending" << endl;
    return 0;
}
