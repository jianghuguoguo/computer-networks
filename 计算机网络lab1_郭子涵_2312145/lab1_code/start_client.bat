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
