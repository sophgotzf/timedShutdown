# TimedShutdown - 定时关闭 Win10 主机

C++ 实现的 Windows 定时关机/重启工具 + 实时监控看板，单文件、无依赖、静态链接。

## 项目结构

| 文件 | 说明 |
|---|---|
| `main.cpp` | 命令行版（约 280 行） |
| `dashboard.cpp` | 图形监控看板（深色主题 GUI） |
| `build.bat` | 一键编译脚本（MinGW g++） |
| `bin\TimedShutdown.exe` | 命令行版（静态链接无依赖） |
| `bin\ShutdownDashboard.exe` | 图形看板版（静态链接无依赖） |
| `dashboard_active.png` | 看板运行效果截图 |

## 监控看板（ShutdownDashboard.exe）

双击 `bin\ShutdownDashboard.exe` 打开深色看板：

- **大字倒计时**：每秒刷新，最后 5 分钟变黄、60 秒变红警示
- **目标时刻**显示 + **进度条**（最后 60 秒变红）
- **快捷设置**：`+30分` / `+1小时` / `+2小时` 一键定时
- **自定义时间**：输入 `23:30`（指定时刻）或 `90`（90 分钟后）
- **关机/重启**切换、取消定时、立即执行（带确认弹窗）
- **事件日志**：带时间戳记录全部操作，最新在最上面

### 看板限制

看板只能跟踪**由它自己设置**的定时任务。外部（命令行版或系统
`shutdown` 命令）设置的定时无法在看板中显示——Windows 没有提供
查询已计划关机的公开接口。

## 使用方法

```batch
cd D:\tzf\softwares\VScode\CPP_Projects\TimedShutdown

bin\TimedShutdown.exe 23:00      今天 23:00 关机
bin\TimedShutdown.exe 23:00 -r   今天 23:00 重启
bin\TimedShutdown.exe +90        90 分钟后关机
bin\TimedShutdown.exe +5h        5 小时后关机
bin\TimedShutdown.exe +30s       30 秒后关机
bin\TimedShutdown.exe -cancel    取消已计划的关机
bin\TimedShutdown.exe -help      显示帮助
```

## 设计特点

1. **系统级定时**：用 `InitiateSystemShutdownExW` API，关机由 Windows 系统调度——即使本程序退出，定时依然生效
2. **自带倒计时警告**：到期前系统弹出全屏倒计时框，期间随时可 `-cancel`（或系统自带 `shutdown /a`）中止
3. **时间已过自动顺延**：`23:00` 在当前时刻之后则安排明天
4. **普通权限可用**：只需 `SeShutdownPrivilege`（普通用户默认拥有），无需管理员
5. **中文输出不乱码**：`WriteConsoleW` 直接输出宽字符，任何代码页下都正常
6. **无依赖单文件**：静态链接，拷走 exe 即可用

## 开发中解决的坑（供参考）

- `namespace shutdown` 与 `<winsock.h>` 的 `shutdown()` 函数冲突 → 改名 `powerctl`
- MinGW 8.1 的 `wofstream` 不接受 `wstring` 路径 → 改用 `FILE*`
- `-mconsole` 下需要 `-municode` 才能链接 `wmain`
- 微软 CRT 宽字符格式化中 `%s` 默认是窄字符串，宽字符串必须用 `%ls`
- `SeRemoteShutdownPrivilege` 普通用户没有，启用会报错 1300（`ERROR_NOT_ALL_ASSIGNED`）→ 本机关机只需 `SeShutdownPrivilege`，远程权限启用失败可忽略

## 编译方法

```batch
build.bat
```

或手动编译：

```batch
:: 命令行版
g++ -std=c++17 -O2 -Wall -static -municode -mconsole ^
    -o bin\TimedShutdown.exe main.cpp -ladvapi32

:: 图形看板版
g++ -std=c++17 -O2 -Wall -static -municode -mwindows ^
    -o bin\ShutdownDashboard.exe dashboard.cpp -ladvapi32 -lgdi32
```

环境要求：MinGW-w64 g++（本机路径 `D:\tzf\softwares\x86_64-8.1.0-release-win32-seh-rt_v6-rev0\mingw64\bin`）
