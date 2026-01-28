#!/usr/bin/env python3
# 简单HTTP服务器 (仅HTTP, 不使用HTTPS)
# 启动: python server.py  (默认端口 8080)
# 访问: http://127.0.0.1:8080/

import http.server
import socketserver
import logging
import mimetypes
from datetime import datetime

# 确保 .svg 文件被正确识别为 image/svg+xml
mimetypes.add_type('image/svg+xml', '.svg')

PORT = 8080

class LoggingHTTPRequestHandler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        # 禁用缓存机制
        self.send_header('Cache-Control', 'no-store, no-cache, must-revalidate')
        self.send_header('Pragma', 'no-cache')
        self.send_header('Expires', '0')
        super().end_headers()

    def log_message(self, format, *args):
        # 自定义日志输出，便于和抓包的时间对应
        logging.info("%s - %s" % (self.address_string(), format % args))

if __name__ == "__main__":
    logging.basicConfig(
        level=logging.INFO,
        format='[%(asctime)s] %(message)s',
        datefmt='%H:%M:%S'
    )
    logging.info(f"启动服务器端口: {PORT}")
    logging.info("当前时间用于与报文时间戳对应: %s" % datetime.now().isoformat())
    handler = LoggingHTTPRequestHandler
    # 指定当前目录作为静态根目录
    with socketserver.TCPServer(("0.0.0.0", PORT), handler) as httpd:
        try:
            logging.info("服务器已启动，按 Ctrl+C 停止")
            httpd.serve_forever()
        except KeyboardInterrupt:
            logging.info("接收到终止信号，准备关闭服务器 ...")
        finally:
            httpd.server_close()
            logging.info("服务器已关闭")
