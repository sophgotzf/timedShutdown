/**
 * ShutdownDashboard - 定时关机实时监控看板
 *
 * 深色看板风格 Win32 原生 GUI：
 *   - 大字实时倒计时（每秒刷新）
 *   - 目标时刻显示
 *   - 进度条（最后 60 秒变红警示）
 *   - 快捷设置（HH:MM 或分钟数 / +30分 / +1小时 / +2小时）
 *   - 关机/重启切换、取消定时、立即执行
 *   - 事件日志（带时间戳）
 *
 * 说明：看板管理由本程序设置的定时任务；
 * 外部（TimedShutdown.exe / shutdown 命令）设置的定时无法被查询，
 * 这是 Windows 未提供查询接口所致。
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

// ============================================================
// 关机权限与执行（与 main.cpp 相同，独立拷贝保持单文件可编译）
// ============================================================
namespace powerctl {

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
        if (wcscmp(name, L"SeShutdownPrivilege") == 0) {
            ok = (err == ERROR_SUCCESS);
        }
    }
    CloseHandle(hToken);
    return ok;
}

static bool Schedule(int timeoutSec, bool reboot) {
    if (!EnableShutdownPrivilege()) return false;
    DWORD reason = SHTDN_REASON_MAJOR_APPLICATION |
                   SHTDN_REASON_MINOR_MAINTENANCE | SHTDN_REASON_FLAG_PLANNED;
    std::wstring msg = reboot ? L"系统将按时重启，请保存工作。"
                              : L"系统将按时关机，请保存工作。";
    return InitiateSystemShutdownExW(nullptr, const_cast<LPWSTR>(msg.c_str()),
                                     static_cast<DWORD>(timeoutSec), TRUE,
                                     reboot ? TRUE : FALSE, reason) != FALSE;
}

static bool Cancel() {
    if (!EnableShutdownPrivilege()) return false;
    return AbortSystemShutdownW(nullptr) != FALSE;
}

} // namespace powerctl

// ============================================================
// 控件 ID / 常量
// ============================================================
constexpr UINT IDC_TIMER_TICK = 1;

constexpr int IDC_EDIT_TIME  = 1001;
constexpr int IDC_RADIO_SD   = 1002;
constexpr int IDC_RADIO_RS   = 1003;
constexpr int IDC_BTN_SET    = 1004;
constexpr int IDC_BTN_CANCEL = 1005;
constexpr int IDC_BTN_NOW    = 1006;
constexpr int IDC_BTN_P30    = 1007;
constexpr int IDC_BTN_H1     = 1008;
constexpr int IDC_BTN_H2     = 1009;
constexpr int IDC_LIST_LOG   = 1010;
constexpr int IDC_ST_STATUS  = 1011;
constexpr int IDC_ST_TARGET  = 1012;
constexpr int IDC_ST_REMAIN  = 1013;

constexpr wchar_t WINDOW_CLASS[] = L"ShutdownDashboardWnd";

// 深色看板配色
constexpr COLORREF CLR_BG     = RGB(24, 26, 32);    // 背景
constexpr COLORREF CLR_PANEL  = RGB(34, 38, 46);    // 面板
constexpr COLORREF CLR_TEXT   = RGB(220, 224, 230); // 常规文字
constexpr COLORREF CLR_DIM    = RGB(120, 128, 140); // 次要文字
constexpr COLORREF CLR_GREEN  = RGB(80, 220, 130);  // 正常
constexpr COLORREF CLR_RED    = RGB(240, 90, 80);   // 警示
constexpr COLORREF CLR_YELLOW = RGB(250, 200, 70);  // 接近警示
constexpr COLORREF CLR_BAR_BG = RGB(50, 54, 62);    // 进度条底

// ============================================================
// 全局状态
// ============================================================
struct SchedState {
    bool active = false;
    bool reboot = false;
    bool fired  = false;   // 倒计时归零标记
    time_t target = 0;     // 目标时刻
    int totalSec = 0;      // 总时长（进度条用）
};

HINSTANCE g_hInst = nullptr;
HWND g_hWnd = nullptr;
SchedState g_sched;

// 控件句柄
HWND g_editTime, g_radioSd, g_radioRs;
HWND g_btnSet, g_btnCancel, g_btnNow;
HWND g_listLog, g_stStatus, g_stTarget, g_stRemain;

// 字体
HFONT g_fontBig   = nullptr; // 40pt 倒计时
HFONT g_fontMed   = nullptr; // 16pt 状态
HFONT g_fontSmall = nullptr; // 10pt 控件
HBRUSH g_brBg = nullptr, g_brPanel = nullptr, g_brBarBg = nullptr;

// ============================================================
// 工具
// ============================================================

static void AddLog(const std::wstring& msg) {
    time_t now = time(nullptr);
    struct tm* tmv = localtime(&now);
    wchar_t buf[256];
    swprintf(buf, 256, L"[%02d:%02d:%02d] %ls",
             tmv->tm_hour, tmv->tm_min, tmv->tm_sec, msg.c_str());
    SendMessageW(g_listLog, LB_INSERTSTRING, 0, (LPARAM)buf);
    // 限制日志条数
    while (SendMessageW(g_listLog, LB_GETCOUNT, 0, 0) > 200) {
        SendMessageW(g_listLog, LB_DELETESTRING,
                     SendMessageW(g_listLog, LB_GETCOUNT, 0, 0) - 1, 0);
    }
}

static std::wstring FormatHMS(int sec) {
    if (sec < 0) sec = 0;
    wchar_t buf[32];
    swprintf(buf, 32, L"%02d:%02d:%02d",
             sec / 3600, (sec % 3600) / 60, sec % 60);
    return buf;
}

static int RemainingSeconds() {
    if (!g_sched.active) return -1;
    int r = (int)(g_sched.target - time(nullptr));
    return r < 0 ? 0 : r;
}

// ============================================================
// 状态刷新（每秒调用）
// ============================================================

static void RefreshStatus() {
    if (g_sched.active) {
        int remain = RemainingSeconds();
        const wchar_t* action = g_sched.reboot ? L"重启" : L"关机";

        if (remain <= 0 && !g_sched.fired) {
            g_sched.fired = true;
            AddLog(std::wstring(L"时间已到，系统正在执行") + action);
        }

        SetWindowTextW(g_stStatus,
            g_sched.fired ? L"● 执行中"
                          : (std::wstring(L"● 已计划") + action).c_str());

        time_t t = g_sched.target;
        struct tm* tmv = localtime(&t);
        wchar_t buf[64];
        swprintf(buf, 64, L"目标时刻  %02d:%02d:%02d",
                 tmv->tm_hour, tmv->tm_min, tmv->tm_sec);
        SetWindowTextW(g_stTarget, buf);

        swprintf(buf, 64, L"剩余  %ls", FormatHMS(remain).c_str());
        SetWindowTextW(g_stRemain, buf);

        EnableWindow(g_btnCancel, !g_sched.fired);
    } else {
        SetWindowTextW(g_stStatus, L"○ 无定时任务");
        SetWindowTextW(g_stTarget, L"目标时刻  --:--:--");
        SetWindowTextW(g_stRemain, L"剩余  --:--:--");
        EnableWindow(g_btnCancel, FALSE);
    }
    // 重绘进度条 + 状态颜色
    InvalidateRect(g_hWnd, nullptr, TRUE);
}

// ============================================================
// 定时操作
// ============================================================

static bool DoSchedule(int sec, const wchar_t* source) {
    bool reboot = (SendMessageW(g_radioRs, BM_GETCHECK, 0, 0) == BST_CHECKED);
    if (!powerctl::Schedule(sec, reboot)) {
        AddLog(std::wstring(L"[失败] 设置定时失败（错误码 ") +
               std::to_wstring(GetLastError()) + L"）");
        return false;
    }
    g_sched.active = true;
    g_sched.reboot = reboot;
    g_sched.fired = false;
    g_sched.target = time(nullptr) + sec;
    g_sched.totalSec = sec;

    wchar_t buf[96];
    swprintf(buf, 96, L"[成功] 已设置定时%s（%ls，%d 秒后）",
             reboot ? L"重启" : L"关机", source, sec);
    AddLog(buf);
    RefreshStatus();
    return true;
}

// 解析编辑框: "HH:MM" 指定时刻 / "N" N 分钟后
static bool ScheduleFromEdit() {
    wchar_t buf[64] = {};
    GetWindowTextW(g_editTime, buf, 64);

    int h = -1, m = 0;
    if (swscanf(buf, L"%d:%d", &h, &m) == 2 &&
        h >= 0 && h <= 23 && m >= 0 && m <= 59) {
        time_t now = time(nullptr);
        struct tm* tmv = localtime(&now);
        long nowSec = (long)tmv->tm_hour * 3600 + (long)tmv->tm_min * 60 + tmv->tm_sec;
        long targetSec = (long)h * 3600 + (long)m * 60;
        long diff = targetSec - nowSec;
        if (diff <= 0) diff += 86400; // 已过则顺延明天
        return DoSchedule((int)diff, L"指定时刻");
    }

    int minutes = _wtoi(buf);
    if (minutes > 0 && minutes <= 60 * 24 * 7) {
        return DoSchedule(minutes * 60, L"相对时间");
    }

    MessageBoxW(g_hWnd, L"时间格式：\n  23:30  —— 指定今天时刻\n  90     —— 90 分钟后",
                L"格式错误", MB_ICONWARNING);
    return false;
}

static void DoCancel() {
    if (powerctl::Cancel()) {
        g_sched.active = false;
        AddLog(L"[成功] 已取消定时任务");
    } else {
        AddLog(L"[失败] 取消失败（可能没有进行中的计划）");
    }
    RefreshStatus();
}

static void DoNow() {
    bool reboot = (SendMessageW(g_radioRs, BM_GETCHECK, 0, 0) == BST_CHECKED);
    if (MessageBoxW(g_hWnd, reboot ? L"确定立即重启吗？" : L"确定立即关机吗？",
                    L"确认", MB_YESNO | MB_ICONWARNING) == IDYES) {
        g_sched.active = true;
        g_sched.reboot = reboot;
        g_sched.target = time(nullptr) + 2;
        g_sched.totalSec = 2;
        g_sched.fired = false;
        AddLog(reboot ? L"手动执行：立即重启" : L"手动执行：立即关机");
        powerctl::Schedule(2, reboot);
        RefreshStatus();
    }
}

// ============================================================
// 界面创建
// ============================================================

static HFONT MakeFont(int height, int weight) {
    return CreateFontW(height, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei");
}

static void CreateControls(HWND hWnd) {
    g_fontBig   = MakeFont(64, FW_BOLD);
    g_fontMed   = MakeFont(30, FW_SEMIBOLD);
    g_fontSmall = MakeFont(20, FW_NORMAL);

    auto MkStatic = [&](int id, int x, int y, int w, int h, HFONT f) {
        HWND hw = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT,
                                x, y, w, h, hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
        SendMessageW(hw, WM_SETFONT, (WPARAM)f, TRUE);
        return hw;
    };
    auto MkButton = [&](int id, const wchar_t* text, int x, int y, int w, int h) {
        HWND hw = CreateWindowW(L"BUTTON", text,
                                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                x, y, w, h, hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
        SendMessageW(hw, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);
        return hw;
    };

    // —— 状态区 ——
    g_stStatus = MkStatic(IDC_ST_STATUS, 30, 18, 400, 44, g_fontMed);
    g_stTarget = MkStatic(IDC_ST_TARGET, 30, 66, 400, 30, g_fontSmall);

    // 大字倒计时
    g_stRemain = MkStatic(IDC_ST_REMAIN, 30, 100, 420, 96, g_fontBig);

    // —— 进度条区（WM_PAINT 自绘，区域: 30,205 - 530,229）——

    // —— 设置区 ——
    CreateWindowW(L"STATIC", L"时间:", WS_CHILD | WS_VISIBLE, 30, 250, 50, 26,
                  hWnd, nullptr, g_hInst, nullptr);
    SendMessageW(GetWindow(hWnd, GW_CHILD), WM_SETFONT, (WPARAM)g_fontSmall, TRUE);

    g_editTime = CreateWindowW(L"EDIT", L"23:30",
                               WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                               82, 248, 110, 30, hWnd, (HMENU)(INT_PTR)IDC_EDIT_TIME,
                               g_hInst, nullptr);
    SendMessageW(g_editTime, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);

    g_radioSd = CreateWindowW(L"BUTTON", L"关机",
                              WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | WS_GROUP,
                              210, 249, 70, 28, hWnd, (HMENU)(INT_PTR)IDC_RADIO_SD,
                              g_hInst, nullptr);
    g_radioRs = CreateWindowW(L"BUTTON", L"重启",
                              WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
                              282, 249, 70, 28, hWnd, (HMENU)(INT_PTR)IDC_RADIO_RS,
                              g_hInst, nullptr);
    SendMessageW(g_radioSd, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);
    SendMessageW(g_radioRs, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);
    SendMessageW(g_radioSd, BM_SETCHECK, BST_CHECKED, 0);

    // 快捷按钮
    MkButton(IDC_BTN_P30, L"+30分", 30, 292, 90, 34);
    MkButton(IDC_BTN_H1,  L"+1小时", 126, 292, 90, 34);
    MkButton(IDC_BTN_H2,  L"+2小时", 222, 292, 90, 34);

    // 主操作
    g_btnSet    = MkButton(IDC_BTN_SET,    L"设置定时", 30, 340, 130, 44);
    g_btnCancel = MkButton(IDC_BTN_CANCEL, L"取消定时", 168, 340, 130, 44);
    g_btnNow    = MkButton(IDC_BTN_NOW,    L"立即执行", 306, 340, 130, 44);
    EnableWindow(g_btnCancel, FALSE);

    // —— 日志区 ——
    HWND stLabel = CreateWindowW(L"STATIC", L"事件日志",
                                 WS_CHILD | WS_VISIBLE, 30, 396, 200, 26,
                                 hWnd, nullptr, g_hInst, nullptr);
    SendMessageW(stLabel, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);

    g_listLog = CreateWindowW(L"LISTBOX", nullptr,
                              WS_CHILD | WS_VISIBLE | WS_BORDER |
                              WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
                              30, 424, 500, 150, hWnd,
                              (HMENU)(INT_PTR)IDC_LIST_LOG, g_hInst, nullptr);
    SendMessageW(g_listLog, WM_SETFONT, (WPARAM)g_fontSmall, TRUE);
}

// ============================================================
// 窗口过程
// ============================================================

static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        CreateControls(hWnd);
        SetTimer(hWnd, IDC_TIMER_TICK, 1000, nullptr);
        AddLog(L"看板已启动");
        return 0;

    case WM_TIMER:
        if (wParam == IDC_TIMER_TICK) RefreshStatus();
        return 0;

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        int code = HIWORD(wParam);
        switch (id) {
        case IDC_BTN_SET:
            if (code == BN_CLICKED) ScheduleFromEdit();
            return 0;
        case IDC_BTN_CANCEL:
            if (code == BN_CLICKED) DoCancel();
            return 0;
        case IDC_BTN_NOW:
            if (code == BN_CLICKED) DoNow();
            return 0;
        case IDC_BTN_P30:
            if (code == BN_CLICKED) DoSchedule(30 * 60, L"快捷 +30分");
            return 0;
        case IDC_BTN_H1:
            if (code == BN_CLICKED) DoSchedule(3600, L"快捷 +1小时");
            return 0;
        case IDC_BTN_H2:
            if (code == BN_CLICKED) DoSchedule(2 * 3600, L"快捷 +2小时");
            return 0;
        }
        break;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hWnd, &ps);

        // 背景整体填充（控件区域会被控件覆盖）
        FillRect(hdc, &ps.rcPaint, g_brBg);

        // 进度条
        RECT rcBar = {30, 205, 530, 229};
        FillRect(hdc, &rcBar, g_brBarBg);

        if (g_sched.active && g_sched.totalSec > 0) {
            int remain = RemainingSeconds();
            double frac = (double)(g_sched.totalSec - remain) / g_sched.totalSec;
            if (frac < 0) frac = 0;
            if (frac > 1) frac = 1;
            rcBar.right = rcBar.left + (int)((rcBar.right - rcBar.left) * frac);
            HBRUSH br = CreateSolidBrush(remain <= 60 ? CLR_RED : CLR_GREEN);
            FillRect(hdc, &rcBar, br);
            DeleteObject(br);
        }

        // 百分比文字
        if (g_sched.active && g_sched.totalSec > 0) {
            int remain = RemainingSeconds();
            double frac = (double)(g_sched.totalSec - remain) / g_sched.totalSec;
            if (frac < 0) frac = 0;
            if (frac > 1) frac = 1;
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, CLR_DIM);
            wchar_t buf[32];
            swprintf(buf, 32, L"%d%%", (int)(frac * 100));
            TextOutW(hdc, 536, 208, buf, (int)wcslen(buf));
        }

        // 分隔线
        HPEN pen = CreatePen(PS_SOLID, 1, CLR_PANEL);
        HPEN old = (HPEN)SelectObject(hdc, pen);
        MoveToEx(hdc, 30, 388, nullptr);
        LineTo(hdc, 530, 388);
        SelectObject(hdc, old);
        DeleteObject(pen);

        EndPaint(hWnd, &ps);
        return 0;
    }

    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wParam;
        HWND hCtl = (HWND)lParam;
        SetBkColor(hdc, CLR_BG);
        SetBkMode(hdc, TRANSPARENT);
        if (hCtl == g_stStatus) {
            SetTextColor(hdc, g_sched.active ? CLR_GREEN : CLR_DIM);
        } else if (hCtl == g_stRemain) {
            int remain = RemainingSeconds();
            if (!g_sched.active)          SetTextColor(hdc, CLR_DIM);
            else if (remain <= 60)        SetTextColor(hdc, CLR_RED);
            else if (remain <= 300)       SetTextColor(hdc, CLR_YELLOW);
            else                          SetTextColor(hdc, CLR_TEXT);
        } else {
            SetTextColor(hdc, CLR_DIM);
        }
        return (LRESULT)g_brBg;
    }

    case WM_CTLCOLORLISTBOX: {
        HDC hdc = (HDC)wParam;
        SetBkColor(hdc, CLR_PANEL);
        SetTextColor(hdc, CLR_TEXT);
        return (LRESULT)g_brPanel;
    }

    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT: {
        HDC hdc = (HDC)wParam;
        SetBkColor(hdc, CLR_PANEL);
        SetTextColor(hdc, CLR_TEXT);
        return (LRESULT)g_brPanel;
    }

    case WM_ERASEBKGND:
        return 1; // WM_PAINT 统一绘制，避免闪烁

    case WM_DESTROY:
        KillTimer(hWnd, IDC_TIMER_TICK);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

// ============================================================
// 入口
// ============================================================

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    g_brBg     = CreateSolidBrush(CLR_BG);
    g_brPanel  = CreateSolidBrush(CLR_PANEL);
    g_brBarBg  = CreateSolidBrush(CLR_BAR_BG);

    WNDCLASSEXW wcex = {};
    wcex.cbSize = sizeof(wcex);
    wcex.lpfnWndProc = WndProc;
    wcex.hInstance = hInst;
    wcex.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcex.hbrBackground = g_brBg;
    wcex.lpszClassName = WINDOW_CLASS;
    RegisterClassExW(&wcex);

    g_hWnd = CreateWindowExW(0, WINDOW_CLASS, L"定时关机监控看板",
                             WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX &
                                 ~WS_THICKFRAME,
                             CW_USEDEFAULT, CW_USEDEFAULT, 586, 680,
                             nullptr, nullptr, hInst, nullptr);
    if (!g_hWnd) return 1;

    ShowWindow(g_hWnd, nCmdShow);
    UpdateWindow(g_hWnd);
    RefreshStatus();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
