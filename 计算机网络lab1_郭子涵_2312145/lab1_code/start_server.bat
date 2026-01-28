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
