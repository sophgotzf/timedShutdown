@echo off
chcp 65001 >nul
setlocal

:: MinGW g++ 路径（本机）
set "MINGW=D:\tzf\softwares\x86_64-8.1.0-release-win32-seh-rt_v6-rev0\mingw64\bin"
set "PATH=%MINGW%;%PATH%"

if not exist bin mkdir bin

echo [1/2] 编译命令行版 TimedShutdown ...
g++ -std=c++17 -O2 -Wall -static -municode -mconsole ^
    -o bin\TimedShutdown.exe main.cpp ^
    -ladvapi32
if %ERRORLEVEL% NEQ 0 (
    echo [错误] 命令行版编译失败
    pause
    exit /b 1
)

echo [2/2] 编译图形看板版 ShutdownDashboard ...
g++ -std=c++17 -O2 -Wall -static -municode -mwindows ^
    -o bin\ShutdownDashboard.exe dashboard.cpp ^
    -ladvapi32 -lgdi32
if %ERRORLEVEL% NEQ 0 (
    echo [错误] 看板版编译失败
    pause
    exit /b 1
)

echo.
echo [完成]
echo   bin\TimedShutdown.exe      命令行版
echo   bin\ShutdownDashboard.exe  图形看板版
echo.
echo 用法示例:
echo   bin\TimedShutdown.exe 23:00      今天 23:00 关机
echo   bin\TimedShutdown.exe +90        90 分钟后关机
echo   bin\TimedShutdown.exe -cancel    取消定时
pause
