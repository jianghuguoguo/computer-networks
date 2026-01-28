# 实验3：配置 Web 服务器，捕获 HTTP 报文并分析（HTTP/1.1）

本项目提供了一个最小可用的 HTTP 静态网站与简易服务器，帮助你完成“搭建 Web 服务器、抓取并分析 HTTP 报文”的实验要求。页面简洁但美观，包含专业、学号、姓名与 6 幅图片。

> 要求明确：仅使用 HTTP，不使用 HTTPS。建议在本机或同一局域网完成。

---

## 目录结构

```
lab3/
├─ index.html            # 实验网页（请填入你的专业/学号/姓名）
├─ server.py             # 简易 HTTP 服务器（端口 8080）
├─ css/
│  └─ style.css          # 页面样式
└─ images/               # 6 幅示例图片（SVG）
   ├─ pic1.svg ... pic6.svg
```

---

## 环境准备

- 操作系统：Windows / macOS / Linux（本说明以 Windows 为例）
- 需要安装 Python 3（建议 3.8+）。
- 抓包工具：Wireshark（已安装 Npcap）。

提示（Windows）：
- 若要在 127.0.0.1 捕获本机回环流量，请确认安装了 “Npcap Loopback Adapter”。否则可用本机局域网 IP 替代（例如 192.168.x.x）。

---

## 一键运行本地服务器

1) 打开 PowerShell，切到本项目目录：

```powershell
cd "d:\大三上课程\计算机网络\lab3"
```

2) 启动服务器（HTTP/1.1，端口 8080）：

```powershell
python .\server.py
```

看到“服务器已启动，按 Ctrl+C 停止”即成功。

3) 在浏览器访问：

- http://127.0.0.1:8080/
- 或者使用你的局域网 IP，如 http://192.168.x.x:8080/

注意：一定是 http:// 开头（非 https://）。

---

## 填写个人信息（提交前必做）

打开 `index.html`，将以下占位内容替换为你的真实信息：

- 专业：`请填写你的专业`
- 学号：`请填写你的学号`
- 姓名：`请填写你的姓名`

保存后刷新页面即可看到更新。

---

## 使用 Wireshark 抓取 HTTP 交互

1) 启动 Wireshark，选择合适的网卡：
   - 若用 127.0.0.1 访问，选择 “Npcap Loopback Adapter”。
   - 若用局域网 IP 访问，选择你的真实以太网/Wi-Fi 网卡。

2) 点击开始捕获（蓝色鲨鱼鳍按钮）。

3) 在浏览器访问你的网站主页和图片资源（可多刷新几次，或点开图片）。

4) 停止捕获（红色方块按钮）。

5) 显示过滤 HTTP 报文（显示过滤器）：

```
http
```

可选强化过滤：只看 8080 端口的 HTTP 流量

```
tcp.port == 8080 && http
```

6) 另存抓包文件：`文件 -> 另存为`，命名为：

- `capture_http_lab3.pcapng`（建议放在本项目目录下，提交时一并打包）

---

## 报文封装层次分析要点（两帧示例）

请各选取一帧“HTTP 请求（例如 GET /index.html）”与“一帧 HTTP 响应（例如 200 OK）”，从下到上分析：

- 数据链路层（Ethernet II）
  - 目的 MAC、源 MAC、类型（0x0800）
- 网际层（IPv4）
  - 版本、头部长度、总长度、标识、标志与片偏移、TTL、协议（TCP=6）、源 IP、目的 IP、首部校验和
- 传输层（TCP）
  - 源端口/目的端口（客户端临时端口 ↔ 8080）、序号、确认号、首部长度、标志位（SYN/ACK/PSH/FIN）、窗口大小、校验和
- 应用层（HTTP/1.1）
  - 请求起始行（例：`GET / HTTP/1.1`），常见首部（Host、User-Agent、Accept、Connection 等）
  - 响应起始行（例：`HTTP/1.1 200 OK`），首部（Content-Type、Content-Length、Date、Server 等）
  - 负载：HTML 或 SVG 图片字节（响应体）

辅助技巧：
- 右键某帧 -> “Follow” -> “TCP Stream” 查看完整请求/响应对话。
- 在“Frame”与“Ethernet II / Internet Protocol / Transmission Control Protocol / Hypertext Transfer Protocol”四个折叠层级展开观察字段。

---

## 实验流程建议（对照要求）

1) 搭建 Web 服务器并制作页面
   - 已提供 `server.py` 与 `index.html` + `images/` 6 图；你只需替换页面里的个人信息。

2) 通过浏览器访问页面并抓包
   - 按上节步骤完成 Wireshark 捕获，过滤为 `http`。

3) 分析两个报文的封装层次
   - 各选一条请求与响应，按上节“四层”检查与截图标注。

4) 说明整个 HTTP 交互过程
   - 建议在报告中描述：TCP 三次握手、HTTP 请求-响应、长连接的复用（若 Connection: keep-alive）、多张图片的并发传输、TCP 四次挥手（若发生）。

5) 提交材料
   - 网页源码（`index.html`、`css/`、`images/`、`server.py`）
   - Wireshark 捕获文件（`capture_http_lab3.pcapng`）
   - 实验报告（可基于 `report_template.md` 填写并导出 PDF）

---

## 常见问题排查（FAQ）

- 8080 端口被占用？
  - 修改 `server.py` 中 `PORT = 8080` 为其他端口（如 8000），重启后用新端口访问。
- 浏览器自动跳转到 HTTPS？
  - 请手动输入地址以 `http://` 开头；若输入域名有 HSTS 规则，改用 `127.0.0.1:端口` 或局域网 IP。
- Wireshark 看不到回环流量？
  - Windows 选择 “Npcap Loopback Adapter”，或改用局域网 IP 访问并抓对应网卡。
- 抓到了 DNS/ARP 等杂项？
  - 使用显示过滤器：`http` 或 `tcp.port == 8080 && http` 即可聚焦 HTTP。

---

## 评分点对照（建议在报告中呈现）

- 页面含专业、学号、姓名与 6 幅图片（截图）
- Wireshark 成功抓到 HTTP 访问过程，并通过过滤器显示 HTTP 报文
- 至少两帧详细分层分析（请求 + 响应），字段标注清晰
- 对整体交互（握手、请求响应、连接管理）有清楚描述
- 提交齐全：HTML 文档、捕获文件、实验报告

---

## 许可证与用途

仅用于教学实验示例，代码与素材可自由修改用于课程提交。
