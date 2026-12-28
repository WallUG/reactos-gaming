/* Raw input: the list of devices, their registration and WM_INPUT, in an i386
   program (WoW64) and in an amd64 one, which is the native reference. The input
   comes from SendInput; the last group waits for the mouse and the keyboard of
   the machine, which the test bench moves (see "hardware" below). */
#include <windows.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#ifndef RI_MOUSE_HWHEEL
#define RI_MOUSE_HWHEEL 0x0800
#endif

static int failures;
static HWND window;
static jmp_buf next_group;

/* What the window procedure and the loop have seen since the last reset */
static struct
{
    int inputs, sinks, moves, buttons, wheels, hwheels, keys, changes, removals;
    RAWINPUT last;
    WPARAM wparam;
    HRAWINPUT handle;
} seen;

static void check(int ok, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    printf(ok ? "ok   " : "FAIL ");
    vprintf(format, args);
    printf("\n");
    va_end(args);
    if (!ok) failures++;
}

/* A service without its thunk raises an exception that nobody continues: count
   it as one failure and go on with the next group */
static LONG CALLBACK veh(EXCEPTION_POINTERS *ep)
{
    if (!(ep->ExceptionRecord->ExceptionCode & 0x80000000)) return EXCEPTION_CONTINUE_SEARCH;
    check(0, "exception %08lx", ep->ExceptionRecord->ExceptionCode);
    longjmp(next_group, 1);
}

static BOOL is_wow64(void)
{
    BOOL wow = FALSE;
    return IsWow64Process(GetCurrentProcess(), &wow) && wow;
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_INPUT:
    {
        UINT size = sizeof(seen.last);

        seen.inputs++;
        if (GET_RAWINPUT_CODE_WPARAM(wp) == RIM_INPUTSINK) seen.sinks++;
        seen.wparam = wp;
        seen.handle = (HRAWINPUT)lp;
        memset(&seen.last, 0xcc, sizeof(seen.last));
        GetRawInputData((HRAWINPUT)lp, RID_INPUT, &seen.last, &size, sizeof(RAWINPUTHEADER));
        break;
    }
    case WM_INPUT_DEVICE_CHANGE:
        if (wp == GIDC_ARRIVAL) seen.changes++;
        if (wp == GIDC_REMOVAL) seen.removals++;
        break;
    case WM_MOUSEMOVE: seen.moves++; break;
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP: seen.buttons++; break;
    case WM_MOUSEWHEEL: seen.wheels++; break;
    case WM_MOUSEHWHEEL: seen.hwheels++; break;
    case WM_KEYDOWN: case WM_KEYUP: seen.keys++; break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void pump(DWORD ms)
{
    DWORD end = GetTickCount() + ms;
    MSG msg;

    do
    {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(5);
    } while ((int)(end - GetTickCount()) > 0);
}

static void send_mouse(DWORD flags, LONG dx, LONG dy, DWORD data)
{
    INPUT input;

    memset(&input, 0, sizeof(input));
    input.type = INPUT_MOUSE;
    input.mi.dx = dx;
    input.mi.dy = dy;
    input.mi.mouseData = data;
    input.mi.dwFlags = flags;
    input.mi.dwExtraInfo = 0x1234;
    SendInput(1, &input, sizeof(input));
}

static void send_key(WORD vk, WORD scan, DWORD flags)
{
    INPUT input;

    memset(&input, 0, sizeof(input));
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = vk;
    input.ki.wScan = scan;
    input.ki.dwFlags = flags;
    SendInput(1, &input, sizeof(input));
}

static BOOL reg(USHORT usage, DWORD flags, HWND target)
{
    RAWINPUTDEVICE device;

    device.usUsagePage = 1;
    device.usUsage = usage;
    device.dwFlags = flags;
    device.hwndTarget = target;
    return RegisterRawInputDevices(&device, 1, sizeof(device));
}

static void test_devices(void)
{
    RAWINPUTDEVICELIST list[32];
    UINT count = 0, i, mice = 0, keyboards = 0, others = 0, ret, size;
    DWORD error;

    ret = GetRawInputDeviceList(NULL, &count, sizeof(list[0]));
    check(ret == 0 && count >= 2 && count <= 32, "GetRawInputDeviceList count %u ret %d", count, (int)ret);

    memset(list, 0xcc, sizeof(list));
    count = 32;
    ret = GetRawInputDeviceList(list, &count, sizeof(list[0]));
    for (i = 0; ret != ~0u && i < ret; i++)
    {
        if (list[i].dwType == RIM_TYPEMOUSE) mice++;
        else if (list[i].dwType == RIM_TYPEKEYBOARD) keyboards++;
        else others++;
    }
    check(ret >= 2 && ret <= 32 && mice && keyboards, "%d devices: %u mice, %u keyboards, %u others", (int)ret, mice, keyboards, others);
    if (ret == ~0u || ret > 32) return;
    count = ret;

    size = 0;
    SetLastError(0xdeadbeef);
    ret = GetRawInputDeviceList(list, &size, sizeof(list[0]));
    error = GetLastError();
    check(ret == ~0u && error == ERROR_INSUFFICIENT_BUFFER && size == count, "no room for the list: %d error %lu size %u", (int)ret, error, size);
    size = 32;
    SetLastError(0xdeadbeef);
    ret = GetRawInputDeviceList(list, &size, sizeof(list[0]) - 1);
    error = GetLastError();
    check(ret == ~0u && error == ERROR_INVALID_PARAMETER, "wrong size of the entry: %d error %lu", (int)ret, error);

    for (i = 0; i < count; i++)
    {
        WCHAR name[260];
        char name_a[260];
        RID_DEVICE_INFO info;
        UINT length = 0, length_a = 260;

        ret = GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, NULL, &length);
        check(ret == 0 && length > 4 && length < 260, "device %u: name of %u characters", i, length);
        size = 260;
        name[0] = 0;
        ret = GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, name, &size);
        check(ret == length && lstrlenW(name) + 1 == (int)length && !wcsncmp(name, L"\\\\?\\", 4), "'%ls'", name);
        name_a[0] = 0;
        ret = GetRawInputDeviceInfoA(list[i].hDevice, RIDI_DEVICENAME, name_a, &length_a);
        check(ret == length && strlen(name_a) + 1 == length && name_a[5] == (char)name[5], "ANSI name of %d characters", (int)ret);

        memset(&info, 0, sizeof(info));
        info.cbSize = size = sizeof(info);
        ret = GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &info, &size);
        check(ret == sizeof(info) && info.cbSize == sizeof(info) && info.dwType == list[i].dwType, "information of type %lu: %lu %lu %lu",
              info.dwType, info.mouse.dwId, info.mouse.dwNumberOfButtons, info.mouse.dwSampleRate);
        if (info.dwType == RIM_TYPEKEYBOARD)
            check(info.keyboard.dwNumberOfKeysTotal > 80 && info.keyboard.dwNumberOfIndicators == 3, "keyboard with %lu keys, %lu function keys and %lu indicators",
                  info.keyboard.dwNumberOfKeysTotal, info.keyboard.dwNumberOfFunctionKeys, info.keyboard.dwNumberOfIndicators);
        size = 4;
        SetLastError(0xdeadbeef);
        ret = GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &info, &size);
        error = GetLastError();
        check(ret == ~0u && error == ERROR_INSUFFICIENT_BUFFER && size == sizeof(info), "no room for the information: %d error %lu size %u", (int)ret, error, size);
    }

    size = sizeof(RID_DEVICE_INFO);
    SetLastError(0xdeadbeef);
    ret = GetRawInputDeviceInfoW((HANDLE)(ULONG_PTR)0xdeadbeef, RIDI_DEVICEINFO, NULL, &size);
    error = GetLastError();
    check(ret == ~0u && error == ERROR_INVALID_HANDLE, "device that does not exist: %d error %lu", (int)ret, error);
}

static void test_register(void)
{
    RAWINPUTDEVICE devices[4];
    UINT count;
    DWORD error;
    BOOL ok;

    SetLastError(0xdeadbeef);
    ok = reg(2, RIDEV_INPUTSINK, NULL);
    error = GetLastError();
    check(!ok && error == ERROR_INVALID_PARAMETER, "RIDEV_INPUTSINK without a window: %d error %lu", ok, error);
    SetLastError(0xdeadbeef);
    ok = reg(2, RIDEV_REMOVE, window);
    error = GetLastError();
    check(!ok && error == ERROR_INVALID_PARAMETER, "RIDEV_REMOVE with a window: %d error %lu", ok, error);

    count = 4;
    check(GetRegisteredRawInputDevices(devices, &count, sizeof(devices[0])) == 0, "nothing registered yet");

    memset(devices, 0, sizeof(devices));
    devices[0].usUsagePage = devices[1].usUsagePage = 1;
    devices[0].usUsage = 6;
    devices[1].usUsage = 2;
    devices[1].hwndTarget = window;
    devices[1].dwFlags = RIDEV_INPUTSINK;
    ok = RegisterRawInputDevices(devices, 2, sizeof(devices[0]));
    check(ok, "RegisterRawInputDevices mouse and keyboard %d error %lu", ok, GetLastError());
    count = 0;
    check(GetRegisteredRawInputDevices(NULL, &count, sizeof(devices[0])) == 0 && count == 2, "%u registered", count);
    memset(devices, 0xcc, sizeof(devices));
    count = 4;
    count = GetRegisteredRawInputDevices(devices, &count, sizeof(devices[0]));
    check(count == 2 && devices[0].usUsage == 2 && devices[0].hwndTarget == window && devices[0].dwFlags == RIDEV_INPUTSINK &&
          devices[1].usUsage == 6 && !devices[1].hwndTarget && !devices[1].dwFlags && devices[2].dwFlags == 0xcccccccc,
          "GetRegisteredRawInputDevices %d: usage %u window %p flags %lx, usage %u window %p", (int)count,
          devices[0].usUsage, devices[0].hwndTarget, devices[0].dwFlags, devices[1].usUsage, devices[1].hwndTarget);

    memset(&seen, 0, sizeof(seen));
    ok = reg(2, RIDEV_DEVNOTIFY, window);
    pump(100);
    check(ok && seen.changes >= 1, "RIDEV_DEVNOTIFY reports %d device(s) already there", seen.changes);

    ok = reg(2, RIDEV_REMOVE, NULL) && reg(6, RIDEV_REMOVE, NULL);
    count = 4;
    check(ok && GetRegisteredRawInputDevices(devices, &count, sizeof(devices[0])) == 0, "RIDEV_REMOVE");
}

static void test_mouse(void)
{
    RAWINPUTHEADER header;
    RAWINPUT raw;
    UINT size, ret;
    DWORD error;

    check(reg(2, 0, NULL), "register the mouse, error %lu", GetLastError());

    memset(&seen, 0, sizeof(seen));
    send_mouse(MOUSEEVENTF_MOVE, 5, -3, 0);
    pump(100);
    check(seen.inputs == 1 && seen.wparam == RIM_INPUT, "%d WM_INPUT, wParam %d", seen.inputs, (int)seen.wparam);
    check(seen.last.header.dwType == RIM_TYPEMOUSE && seen.last.header.dwSize == sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE) &&
          !seen.last.header.hDevice && seen.last.header.wParam == RIM_INPUT, "header: type %lu size %lu device %p wParam %d",
          seen.last.header.dwType, seen.last.header.dwSize, seen.last.header.hDevice, (int)seen.last.header.wParam);
    check(seen.last.data.mouse.lLastX == 5 && seen.last.data.mouse.lLastY == -3 && seen.last.data.mouse.usFlags == MOUSE_MOVE_RELATIVE &&
          !seen.last.data.mouse.usButtonFlags && seen.last.data.mouse.ulExtraInformation == 0x1234,
          "motion %ld,%ld flags %x buttons %x extra %lx", seen.last.data.mouse.lLastX, seen.last.data.mouse.lLastY,
          seen.last.data.mouse.usFlags, seen.last.data.mouse.usButtonFlags, seen.last.data.mouse.ulExtraInformation);
    check(seen.moves >= 1, "%d WM_MOUSEMOVE too", seen.moves);

    /* The data of the last message can still be read */
    size = 0;
    ret = GetRawInputData(seen.handle, RID_INPUT, NULL, &size, sizeof(header));
    check(ret == 0 && size == sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE), "RID_INPUT needs %u", size);
    size = 0;
    ret = GetRawInputData(seen.handle, RID_HEADER, NULL, &size, sizeof(header));
    check(ret == 0 && size == sizeof(RAWINPUTHEADER), "RID_HEADER needs %u", size);
    memset(&header, 0xcc, sizeof(header));
    size = sizeof(header);
    ret = GetRawInputData(seen.handle, RID_HEADER, &header, &size, sizeof(header));
    check(ret == sizeof(header) && header.dwType == RIM_TYPEMOUSE && header.dwSize == sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE) && !header.hDevice,
          "RID_HEADER %d: type %lu size %lu", (int)ret, header.dwType, header.dwSize);
    size = sizeof(RAWINPUTHEADER);
    SetLastError(0xdeadbeef);
    ret = GetRawInputData(seen.handle, RID_INPUT, &raw, &size, sizeof(header));
    error = GetLastError();
    check(ret == ~0u && error == ERROR_INSUFFICIENT_BUFFER, "no room: %d error %lu", (int)ret, error);
    size = sizeof(raw);
    SetLastError(0xdeadbeef);
    ret = GetRawInputData(seen.handle, RID_INPUT, &raw, &size, sizeof(header) + 1);
    error = GetLastError();
    check(ret == ~0u && error == ERROR_INVALID_PARAMETER, "wrong size of the header: %d error %lu", (int)ret, error);
    size = sizeof(raw);
    SetLastError(0xdeadbeef);
    ret = GetRawInputData(NULL, RID_INPUT, &raw, &size, sizeof(header));
    error = GetLastError();
    check(ret == ~0u && error == ERROR_INVALID_HANDLE, "no handle: %d error %lu", (int)ret, error);

    memset(&seen, 0, sizeof(seen));
    send_mouse(MOUSEEVENTF_LEFTDOWN, 0, 0, 0);
    pump(60);
    check(seen.inputs == 1 && seen.last.data.mouse.usButtonFlags == RI_MOUSE_LEFT_BUTTON_DOWN, "left button down: %d, %x", seen.inputs, seen.last.data.mouse.usButtonFlags);
    send_mouse(MOUSEEVENTF_LEFTUP, 0, 0, 0);
    pump(60);
    check(seen.inputs == 2 && seen.last.data.mouse.usButtonFlags == RI_MOUSE_LEFT_BUTTON_UP, "left button up: %d, %x", seen.inputs, seen.last.data.mouse.usButtonFlags);
    check(seen.buttons == 2, "%d button messages too", seen.buttons);

    memset(&seen, 0, sizeof(seen));
    send_mouse(MOUSEEVENTF_WHEEL, 0, 0, (DWORD)-WHEEL_DELTA);
    pump(60);
    check(seen.inputs == 1 && seen.last.data.mouse.usButtonFlags == RI_MOUSE_WHEEL && (short)seen.last.data.mouse.usButtonData == -WHEEL_DELTA && seen.wheels == 1,
          "wheel: %x %d, %d WM_MOUSEWHEEL", seen.last.data.mouse.usButtonFlags, (short)seen.last.data.mouse.usButtonData, seen.wheels);
    memset(&seen, 0, sizeof(seen));
    send_mouse(MOUSEEVENTF_HWHEEL, 0, 0, WHEEL_DELTA);
    pump(60);
    check(seen.inputs == 1 && seen.last.data.mouse.usButtonFlags == RI_MOUSE_HWHEEL && seen.last.data.mouse.usButtonData == WHEEL_DELTA && seen.hwheels == 1,
          "horizontal wheel: %x %d, %d WM_MOUSEHWHEEL", seen.last.data.mouse.usButtonFlags, (short)seen.last.data.mouse.usButtonData, seen.hwheels);
    memset(&seen, 0, sizeof(seen));
    send_mouse(MOUSEEVENTF_XDOWN, 0, 0, XBUTTON2);
    pump(60);
    check(seen.inputs == 1 && seen.last.data.mouse.usButtonFlags == RI_MOUSE_BUTTON_5_DOWN, "fifth button: %x", seen.last.data.mouse.usButtonFlags);
    send_mouse(MOUSEEVENTF_XUP, 0, 0, XBUTTON2);
    pump(60);

    check(reg(2, RIDEV_NOLEGACY, NULL), "register the mouse with RIDEV_NOLEGACY");
    memset(&seen, 0, sizeof(seen));
    send_mouse(MOUSEEVENTF_MOVE, -5, 3, 0);
    send_mouse(MOUSEEVENTF_LEFTDOWN, 0, 0, 0);
    send_mouse(MOUSEEVENTF_LEFTUP, 0, 0, 0);
    pump(100);
    check(seen.inputs == 3 && !seen.moves && !seen.buttons, "RIDEV_NOLEGACY: %d WM_INPUT, %d WM_MOUSEMOVE, %d button messages", seen.inputs, seen.moves, seen.buttons);

    check(reg(2, RIDEV_REMOVE, NULL), "remove the mouse");
    memset(&seen, 0, sizeof(seen));
    send_mouse(MOUSEEVENTF_MOVE, 5, -3, 0);
    pump(100);
    check(!seen.inputs && seen.moves >= 1, "after RIDEV_REMOVE: %d WM_INPUT, %d WM_MOUSEMOVE", seen.inputs, seen.moves);
}

static void test_keyboard(void)
{
    check(reg(6, 0, NULL), "register the keyboard, error %lu", GetLastError());
    memset(&seen, 0, sizeof(seen));
    send_key('A', 0x1e, 0);
    pump(60);
    check(seen.inputs == 1 && seen.last.header.dwType == RIM_TYPEKEYBOARD && seen.last.header.dwSize == sizeof(RAWINPUTHEADER) + sizeof(RAWKEYBOARD),
          "%d WM_INPUT of type %lu and %lu bytes", seen.inputs, seen.last.header.dwType, seen.last.header.dwSize);
    check(seen.last.data.keyboard.VKey == 'A' && seen.last.data.keyboard.MakeCode == 0x1e && seen.last.data.keyboard.Flags == RI_KEY_MAKE &&
          seen.last.data.keyboard.Message == WM_KEYDOWN, "key %x code %x flags %x message %x", seen.last.data.keyboard.VKey,
          seen.last.data.keyboard.MakeCode, seen.last.data.keyboard.Flags, seen.last.data.keyboard.Message);
    send_key('A', 0x1e, KEYEVENTF_KEYUP);
    pump(60);
    check(seen.inputs == 2 && seen.last.data.keyboard.Flags == RI_KEY_BREAK && seen.last.data.keyboard.Message == WM_KEYUP && seen.keys == 2,
          "released: flags %x message %x, %d WM_KEYDOWN and WM_KEYUP too", seen.last.data.keyboard.Flags, seen.last.data.keyboard.Message, seen.keys);
    memset(&seen, 0, sizeof(seen));
    send_key(VK_RIGHT, 0x4d, KEYEVENTF_EXTENDEDKEY);
    send_key(VK_RIGHT, 0x4d, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP);
    pump(60);
    check(seen.inputs == 2 && seen.last.data.keyboard.Flags == (RI_KEY_BREAK | RI_KEY_E0) && seen.last.data.keyboard.VKey == VK_RIGHT,
          "extended key: flags %x key %x", seen.last.data.keyboard.Flags, seen.last.data.keyboard.VKey);

    check(reg(6, RIDEV_NOLEGACY, NULL), "register the keyboard with RIDEV_NOLEGACY");
    memset(&seen, 0, sizeof(seen));
    send_key('B', 0x30, 0);
    send_key('B', 0x30, KEYEVENTF_KEYUP);
    pump(100);
    check(seen.inputs == 2 && !seen.keys, "RIDEV_NOLEGACY: %d WM_INPUT, %d WM_KEYDOWN and WM_KEYUP", seen.inputs, seen.keys);
    check(reg(6, RIDEV_REMOVE, NULL), "remove the keyboard");
}

/* The 32-bit structure is not converted: an i386 program under WoW64 gets the 64-bit one */
typedef struct
{
    DWORD type, size;
    ULONGLONG device, wparam;
    RAWMOUSE mouse;
} RAWMOUSE64;

static void test_buffer(void)
{
    BYTE buffer[1024];
    UINT header = (sizeof(void *) == 8 || is_wow64()) ? 24 : 16, item = header + sizeof(RAWMOUSE), size, i, good = 0;
    UINT ret;
    MSG msg;

    check(reg(2, 0, NULL), "register the mouse");
    pump(60);
    for (i = 0; i < 4; i++) send_mouse(MOUSEEVENTF_MOVE, 10 + i, i & 1 ? 1 : -1, 0);
    size = 0;
    ret = GetRawInputBuffer(NULL, &size, sizeof(RAWINPUTHEADER));
    check(ret == 0 && size == item, "GetRawInputBuffer needs %u, %u expected", size, item);

    memset(buffer, 0xcc, sizeof(buffer));
    size = sizeof(buffer);
    ret = GetRawInputBuffer((RAWINPUT *)buffer, &size, sizeof(RAWINPUTHEADER));
    for (i = 0; i < 4 && i < ret; i++)
    {
        const BYTE *p = buffer + i * ((item + 7) & ~7);
        const RAWMOUSE *mouse = (const RAWMOUSE *)(p + header);

        if (((const DWORD *)p)[0] == RIM_TYPEMOUSE && ((const DWORD *)p)[1] == item && mouse->lLastX == (LONG)(10 + i) && mouse->lLastY == (i & 1 ? 1 : -1)) good++;
    }
    check(ret == 4 && good == 4, "GetRawInputBuffer %d entries, %u good", (int)ret, good);
    check(!PeekMessageW(&msg, NULL, WM_INPUT, WM_INPUT, PM_REMOVE), "no WM_INPUT left");
    size = sizeof(buffer);
    ret = GetRawInputBuffer((RAWINPUT *)buffer, &size, sizeof(RAWINPUTHEADER));
    check(ret == 0 && size == 0, "nothing else: %d size %u", (int)ret, size);
    size = sizeof(buffer);
    SetLastError(0xdeadbeef);
    ret = GetRawInputBuffer((RAWINPUT *)buffer, &size, sizeof(RAWINPUTHEADER) + 1);
    check(ret == ~0u && GetLastError() == ERROR_INVALID_PARAMETER, "wrong size of the header: %d error %lu", (int)ret, GetLastError());

    send_mouse(MOUSEEVENTF_MOVE, 2, 2, 0);
    check(MsgWaitForMultipleObjects(0, NULL, FALSE, 1000, QS_RAWINPUT) == WAIT_OBJECT_0, "MsgWaitForMultipleObjects of QS_RAWINPUT");
    check((GetQueueStatus(QS_RAWINPUT) & (QS_RAWINPUT << 16)) != 0, "QS_RAWINPUT is on");
    if (PeekMessageW(&msg, NULL, WM_INPUT, WM_INPUT, PM_NOREMOVE))
        check(GetMessageW(&msg, NULL, WM_INPUT, WM_INPUT) && msg.message == WM_INPUT, "GetMessage of WM_INPUT");
    else
        check(0, "PeekMessage of WM_INPUT");
    check((GetQueueStatus(QS_RAWINPUT) & (QS_RAWINPUT << 16)) == 0, "QS_RAWINPUT is off");
    pump(60);
    reg(2, RIDEV_REMOVE, NULL);
}

/* Another process takes the foreground: only RIDEV_INPUTSINK still gets the input */
static void test_sink(void)
{
    WCHAR command[MAX_PATH + 16];
    PROCESS_INFORMATION process;
    STARTUPINFOW startup;
    HANDLE ready;

    ready = CreateEventW(NULL, TRUE, FALSE, L"wow64raw ready");
    command[0] = '"';
    GetModuleFileNameW(NULL, command + 1, MAX_PATH);
    lstrcatW(command, L"\" front");
    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    if (!CreateProcessW(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process))
    {
        check(0, "CreateProcessW error %lu", GetLastError());
        return;
    }
    check(WaitForSingleObject(ready, 10000) == WAIT_OBJECT_0, "the other process is in the foreground");
    pump(200);

    reg(2, 0, window);
    memset(&seen, 0, sizeof(seen));
    send_mouse(MOUSEEVENTF_MOVE, 1, 1, 0);
    pump(100);
    check(!seen.inputs, "in the background: %d WM_INPUT", seen.inputs);
    check(reg(2, RIDEV_INPUTSINK, window), "register the mouse with RIDEV_INPUTSINK");
    memset(&seen, 0, sizeof(seen));
    send_mouse(MOUSEEVENTF_MOVE, 1, 1, 0);
    pump(100);
    check(seen.inputs == 1 && seen.sinks == 1 && seen.last.header.wParam == RIM_INPUTSINK, "RIDEV_INPUTSINK: %d WM_INPUT, %d with RIM_INPUTSINK", seen.inputs, seen.sinks);
    reg(2, RIDEV_REMOVE, NULL);
    reg(2, RIDEV_EXINPUTSINK, window);
    memset(&seen, 0, sizeof(seen));
    send_mouse(MOUSEEVENTF_MOVE, 1, 1, 0);
    pump(100);
    check(seen.inputs == 1, "RIDEV_EXINPUTSINK, with a foreground process that asks for nothing: %d WM_INPUT", seen.inputs);
    reg(2, RIDEV_REMOVE, NULL);

    PostThreadMessageW(process.dwThreadId, WM_QUIT, 0, 0);
    WaitForSingleObject(process.hProcess, 5000);
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
    CloseHandle(ready);
    SetForegroundWindow(window);
    pump(200);
}

static int front(void)
{
    HANDLE ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"wow64raw ready");
    DWORD end = GetTickCount() + 20000;
    HWND hwnd = CreateWindowExW(WS_EX_TOPMOST, L"wow64raw", L"front", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 300, 200, NULL, NULL, NULL, NULL);
    MSG msg;

    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    while ((int)(end - GetTickCount()) > 0)
    {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT) return 0;
            DispatchMessageW(&msg);
        }
        if (GetForegroundWindow() == hwnd) SetEvent(ready);
        Sleep(10);
    }
    return 1;
}

/* The bench moves the mouse by 7,3 and presses F9 between the two debug messages:
   with QEMU, "mouse_move 7 3" and "sendkey f9" in its monitor */
static void test_hardware(DWORD seconds)
{
    DWORD end = GetTickCount() + seconds * 1000;
    int mouse = 0, keyboard = 0, exact = 0, named = 0;
    MSG msg;

    if (!seconds) return;
    reg(2, 0, NULL);
    reg(6, 0, NULL);
    memset(&seen, 0, sizeof(seen));
    OutputDebugStringA("wow64raw: waiting for the hardware\n");
    while ((int)(end - GetTickCount()) > 0 && !(mouse >= 3 && keyboard >= 2))
    {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
        {
            DispatchMessageW(&msg);
            if (msg.message != WM_INPUT) continue;
            if (seen.last.header.hDevice)
            {
                UINT size = 0;
                if (!GetRawInputDeviceInfoW(seen.last.header.hDevice, RIDI_DEVICENAME, NULL, &size) && size > 4) named++;
            }
            if (seen.last.header.dwType == RIM_TYPEMOUSE)
            {
                mouse++;
                if (seen.last.data.mouse.lLastX == 7 && seen.last.data.mouse.lLastY == 3) exact++;
            }
            else if (seen.last.data.keyboard.VKey == VK_F9) keyboard++;
        }
        Sleep(5);
    }
    OutputDebugStringA("wow64raw: end of the hardware\n");
    check(mouse && exact && keyboard && named == mouse + keyboard, "hardware: %d mouse events (%d of 7,3), %d keyboard events, %d with a device",
          mouse, exact, keyboard, named);
    reg(2, RIDEV_REMOVE, NULL);
    reg(6, RIDEV_REMOVE, NULL);
}

int main(int argc, char **argv)
{
    WNDCLASSW wc = { 0 };
    POINT cursor;

    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"wow64raw";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassW(&wc);
    if (argc > 1 && !strcmp(argv[1], "front")) return front();

    setvbuf(stdout, NULL, _IONBF, 0);
    printf("wow64raw: start (sizeof(void*)=%u, RAWINPUT %u)\n", (unsigned)sizeof(void *), (unsigned)sizeof(RAWINPUT));
    AddVectoredExceptionHandler(1, veh);

    window = CreateWindowExW(WS_EX_TOPMOST, L"wow64raw", L"wow64raw", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 400, 300, NULL, NULL, wc.hInstance, NULL);
    SetForegroundWindow(window);
    SetFocus(window);
    SetCursorPos(150, 150);
    pump(500);
    check(window && GetForegroundWindow() == window, "window %p in the foreground", window);
    GetCursorPos(&cursor);
    check(WindowFromPoint(cursor) == window, "cursor at %ld,%ld over the window %p", cursor.x, cursor.y, WindowFromPoint(cursor));

    if (!setjmp(next_group)) test_devices();
    if (!setjmp(next_group)) test_register();
    if (!setjmp(next_group)) test_mouse();
    if (!setjmp(next_group)) test_keyboard();
    if (!setjmp(next_group)) test_buffer();
    if (!setjmp(next_group)) test_sink();
    if (!setjmp(next_group)) test_hardware(argc > 1 ? atoi(argv[1]) : 0);

    DestroyWindow(window);
    printf("wow64raw: done, %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
