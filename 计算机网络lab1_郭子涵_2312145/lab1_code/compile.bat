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
