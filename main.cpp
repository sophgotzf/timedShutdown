/**
 * TimedShutdown - 根据指定时间关闭 Win10 主机
 *
 * 用法:
 *   TimedShutdown.exe 23:00          今天 23:00 关机
 *   TimedShutdown.exe 23:00 -r       今天 23:00 重启
 *   TimedShutdown.exe +90            90 分钟后关机
 *   TimedShutdown.exe +5h            5 小时后关机
 *   TimedShutdown.exe +30s           30 秒后关机
 *   TimedShutdown.exe -cancel        取消已计划的关机/重启
 *   TimedShutdown.exe -help          显示帮助
 *
 * 实现方式:
 *   InitiateSystemShutdownExW 系统级定时关机，到期前 Windows 会
 *   弹出全屏倒计时警告框，期间可随时用 -cancel（或 shutdown /a）中止。
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <fcntl.h>
#include <io.h>

// ============================================================
// 关机权限与执行（powerctl 命名空间，避免与 winsock 的
// shutdown() 函数重名冲突）
// ============================================================
namespace powerctl {

// 启用关机所需权限
// 本机定时关机只需 SeShutdownPrivilege（普通用户即可）；
// SeRemoteShutdownPrivilege 仅远程关机需要，启用失败可忽略。
static bool EnableShutdownPrivilege() {
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(),
                          TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken)) {
        return false;
    }

    bool ok = false;
    const wchar_t* privileges[] = {L"SeShutdownPrivilege",
                                   L"SeRemoteShutdownPrivilege"};
    for (const wchar_t* name : privileges) {
        TOKEN_PRIVILEGES tkp = {};
        if (!LookupPrivilegeValueW(nullptr, name, &tkp.Privileges[0].Luid)) {
            continue;
        }
        tkp.PrivilegeCount = 1;
        tkp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        SetLastError(ERROR_SUCCESS);
        AdjustTokenPrivileges(hToken, FALSE, &tkp, 0, nullptr, nullptr);
        DWORD err = GetLastError();
        // 第一个权限是必需的；第二个（远程）失败不影响本机关机
        if (wcscmp(name, L"SeShutdownPrivilege") == 0) {
            ok = (err == ERROR_SUCCESS);
        }
    }
    CloseHandle(hToken);
    return ok;
}

// 计划关机/重启：timeoutSec 秒后执行，期间可被 Cancel 中止
static bool Schedule(int timeoutSec, bool reboot) {
    if (!EnableShutdownPrivilege()) return false;
    DWORD reason = SHTDN_REASON_MAJOR_APPLICATION |
                   SHTDN_REASON_MINOR_MAINTENANCE | SHTDN_REASON_FLAG_PLANNED;
    std::wstring msg = reboot ? L"系统将按时重启，请保存工作。"
                              : L"系统将按时关机，请保存工作。";
    // 参数: 本机, 提示消息, 倒计时秒数, 强制关应用, 是否重启, 原因码
    return InitiateSystemShutdownExW(nullptr, const_cast<LPWSTR>(msg.c_str()),
                                     static_cast<DWORD>(timeoutSec), TRUE,
                                     reboot ? TRUE : FALSE, reason) != FALSE;
}

// 取消已计划的关机/重启
static bool Cancel() {
    if (!EnableShutdownPrivilege()) return false;
    return AbortSystemShutdownW(nullptr) != FALSE;
}

} // namespace powerctl

// ============================================================
// 时间解析
// ============================================================

// 解析 "HH:MM"（24小时制）。合法返回 true 并填充 sec 为距现在的秒数。
static bool ParseClockTime(const wchar_t* arg, int& sec) {
    int hour = 0, minute = 0;
    if (swscanf(arg, L"%d:%d", &hour, &minute) != 2) return false;
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) return false;

    SYSTEMTIME st;
    GetLocalTime(&st);
    long nowSec = (long)st.wHour * 3600 + (long)st.wMinute * 60 + st.wSecond;
    long targetSec = (long)hour * 3600 + (long)minute * 60;

    long diff = targetSec - nowSec;
    if (diff < 0) diff += 86400; // 时间已过，视为明天
    sec = (int)diff;
    return true;
}

// 解析相对时间 "+90"（分）, "+5h", "+30s"
static bool ParseRelativeTime(const wchar_t* arg, int& sec) {
    if (arg[0] != L'+') return false;
    const wchar_t* p = arg + 1;
    long value = 0;
    if (!iswdigit(*p)) return false;
    while (iswdigit(*p)) {
        value = value * 10 + (*p - L'0');
        if (value > 86400 * 7) return false; // 上限一周
        ++p;
    }
    switch (*p) {
    case L'\0':           sec = (int)value * 60;    return true; // 默认分钟
    case L'h': case L'H': sec = (int)value * 3600;  return *++p == L'\0';
    case L'm': case L'M': sec = (int)value * 60;    return *++p == L'\0';
    case L's': case L'S': sec = (int)value;         return *++p == L'\0';
    default: return false;
    }
}

// 秒数格式化为 "H小时M分S秒"
static std::wstring FormatDuration(int sec) {
    wchar_t buf[64];
    swprintf(buf, 64, L"%d小时%02d分%02d秒",
             (int)(sec / 3600), (int)((sec % 3600) / 60), (int)(sec % 60));
    return buf;
}

// ============================================================
// 帮助
// ============================================================

static void Out(const std::wstring& s);
static void OutLine(const std::wstring& s);

static void PrintHelp() {
    OutLine(L"TimedShutdown - 定时关闭/重启 Win10 主机");
    OutLine(L"");
    OutLine(L"用法:");
    OutLine(L"  TimedShutdown.exe HH:MM        在指定时刻关机（如 23:00）");
    OutLine(L"  TimedShutdown.exe HH:MM -r     在指定时刻重启");
    OutLine(L"  TimedShutdown.exe +90          90 分钟后关机");
    OutLine(L"  TimedShutdown.exe +5h          5 小时后关机");
    OutLine(L"  TimedShutdown.exe +30s         30 秒后关机");
    OutLine(L"  TimedShutdown.exe -cancel      取消已计划的关机/重启");
    OutLine(L"  TimedShutdown.exe -help        显示本帮助");
    OutLine(L"");
    OutLine(L"说明:");
    OutLine(L"  * 指定时刻已过时自动顺延到明天同一时刻");
    OutLine(L"  * 倒计时期间系统会弹出警告框，可随时用 -cancel 或 shutdown /a 中止");
}

// ============================================================
// 控制台宽字符输出（WriteConsoleW 在任何代码页下都不乱码）
// ============================================================

static void Out(const std::wstring& s) {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(hOut, &mode)) {
        // 真控制台：直接写宽字符
        WriteConsoleW(hOut, s.c_str(), (DWORD)s.size(), nullptr, nullptr);
    } else {
        // 重定向到管道/文件：转 UTF-8 输出
        int len = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(),
                                      nullptr, 0, nullptr, nullptr);
        if (len > 0) {
            std::string utf8(len, '\0');
            WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(),
                                &utf8[0], len, nullptr, nullptr);
            fwrite(utf8.data(), 1, utf8.size(), stdout);
        }
    }
}

static void OutLine(const std::wstring& s) {
    Out(s + L"\n");
}

// ============================================================
// 入口
// ============================================================

int wmain(int argc, wchar_t* argv[]) {
    if (argc < 2) {
        PrintHelp();
        return 1;
    }

    std::vector<std::wstring> args(argv + 1, argv + argc);

    // -cancel / -help
    for (const auto& a : args) {
        if (a == L"-cancel" || a == L"/a") {
            if (powerctl::Cancel()) {
                OutLine(L"[成功] 已取消定时关机/重启");
                return 0;
            }
            OutLine(L"[失败] 取消失败（可能没有进行中的计划，或权限不足）");
            return 1;
        }
        if (a == L"-help" || a == L"-h" || a == L"/?") {
            PrintHelp();
            return 0;
        }
    }

    // 第一个参数必须是时间
    const std::wstring& timeArg = args[0];
    int sec = -1;
    bool isRelative = false;

    if (!ParseClockTime(timeArg.c_str(), sec)) {
        if (ParseRelativeTime(timeArg.c_str(), sec)) {
            isRelative = true;
        } else {
            OutLine(L"[错误] 无法识别时间格式: " + timeArg);
            OutLine(L"       支持 HH:MM（如 23:00）或 +分钟/+Nh/+Ns（如 +90 +5h）");
            return 1;
        }
    }
    if (sec <= 0) {
        OutLine(L"[错误] 时间间隔必须大于 0");
        return 1;
    }

    // -r 表示重启
    bool reboot = false;
    for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == L"-r" || args[i] == L"-restart") {
            reboot = true;
        }
    }

    if (!powerctl::Schedule(sec, reboot)) {
        DWORD err = GetLastError();
        wchar_t buf[128];
        swprintf(buf, 128, L"[失败] 设置定时%s失败 (错误码 %lu)",
                 reboot ? L"重启" : L"关机", (unsigned long)err);
        OutLine(buf);
        if (err == ERROR_NOT_ALL_ASSIGNED || err == 1314) {
            OutLine(L"       权限不足，请以管理员身份运行");
        }
        return 1;
    }

    // 计算实际执行时刻用于展示
    SYSTEMTIME st;
    GetLocalTime(&st);
    long total = (long)st.wHour * 3600 + (long)st.wMinute * 60 + st.wSecond + sec;
    total %= 86400;

    wchar_t buf[128];
    swprintf(buf, 128, L"  执行时刻 : %02d:%02d (%ls)",
             (int)(total / 3600), (int)(total % 3600 / 60),
             isRelative ? L"相对时间" : L"指定时间");

    OutLine(std::wstring(L"[成功] 已计划") + (reboot ? L"重启" : L"关机"));
    OutLine(buf);
    OutLine(L"  剩余时间 : " + FormatDuration(sec));
    OutLine(L"  取消命令 : TimedShutdown.exe -cancel");
    return 0;
}
