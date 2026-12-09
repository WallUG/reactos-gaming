/* i386 test program for WoW64: the 32-bit view of the registry (Wow6432Node). */
#include <windows.h>
#include <stdio.h>

#ifndef KEY_WOW64_64KEY
#define KEY_WOW64_64KEY 0x0100
#endif
#ifndef KEY_WOW64_32KEY
#define KEY_WOW64_32KEY 0x0200
#endif

static int failures;

#define CHECK(cond, ...) do { \
    if (cond) printf("ok   " __VA_ARGS__); \
    else { printf("FAIL " __VA_ARGS__); failures++; } \
    printf("\n"); fflush(stdout); } while (0)

static LONG query(HKEY root, const char *path, REGSAM extra, const char *value, char *buf, DWORD size)
{
    HKEY key;
    DWORD type;
    LONG r = RegOpenKeyExA(root, path, 0, KEY_READ | extra, &key);
    if (r) return r;
    buf[0] = 0;
    r = RegQueryValueExA(key, value, NULL, &type, (BYTE *)buf, &size);
    RegCloseKey(key);
    return r;
}

int main(void)
{
    char buf[256], name[256];
    DWORD len;
    HKEY key;
    LONG r;

    printf("wow64reg: start\n"); fflush(stdout);

    /* The 32-bit view of Windows NT\CurrentVersion (Wow6432Node: hivewow64.inf and the kernel) */
    r = query(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows NT\\CurrentVersion", 0, "ProductName", buf, sizeof(buf));
    CHECK(!r && buf[0], "32-bit view ProductName '%s' (%ld)", buf, r);
    r = query(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows NT\\CurrentVersion", 0, "CurrentBuildNumber", buf, sizeof(buf));
    CHECK(!r && buf[0], "32-bit view CurrentBuildNumber '%s' (%ld)", buf, r);
    r = query(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows NT\\CurrentVersion", 0, "SystemRoot", buf, sizeof(buf));
    CHECK(!r && buf[0], "32-bit view SystemRoot '%s' (%ld)", buf, r);
    r = query(HKEY_LOCAL_MACHINE, "Software\\Wow6432Node\\Microsoft\\Windows NT\\CurrentVersion", KEY_WOW64_64KEY,
              "ProductName", buf, sizeof(buf));
    CHECK(!r && buf[0], "the same seen from the 64-bit view in Wow6432Node '%s' (%ld)", buf, r);

    /* Shared keys: links to the 64-bit ones */
    r = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones", 0, KEY_READ, &key);
    if (!r)
    {
        len = sizeof(name);
        r = RegEnumKeyExA(key, 0, name, &len, NULL, NULL, NULL, NULL);
        RegCloseKey(key);
    }
    CHECK(!r, "shared Time Zones, first zone '%s' (%ld)", r ? "" : name, r);
    r = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows NT\\CurrentVersion\\Fonts", 0, KEY_READ, &key);
    if (!r) RegCloseKey(key);
    CHECK(!r, "shared Fonts (%ld)", r);

    /* A key made by 32-bit code goes to the 32-bit view */
    r = RegCreateKeyExA(HKEY_LOCAL_MACHINE, "Software\\Wow64RegTest", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &key, NULL);
    CHECK(!r, "RegCreateKeyEx HKLM\\Software\\Wow64RegTest (%ld)", r);
    if (!r)
    {
        DWORD value = 32;
        RegSetValueExA(key, "Bits", 0, REG_DWORD, (BYTE *)&value, sizeof(value));
        RegCloseKey(key);
        r = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\Wow6432Node\\Wow64RegTest", 0, KEY_READ | KEY_WOW64_64KEY, &key);
        if (!r) RegCloseKey(key);
        CHECK(!r, "it is Software\\Wow6432Node\\Wow64RegTest in the 64-bit view (%ld)", r);
        r = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\Wow64RegTest", 0, KEY_READ | KEY_WOW64_64KEY, &key);
        if (!r) RegCloseKey(key);
        CHECK(r == ERROR_FILE_NOT_FOUND, "and not Software\\Wow64RegTest of the 64-bit view (%ld)", r);
        r = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\Wow64RegTest", 0, KEY_READ | KEY_WOW64_32KEY, &key);
        if (!r) RegCloseKey(key);
        CHECK(!r, "KEY_WOW64_32KEY finds it (%ld)", r);
        r = RegDeleteKeyA(HKEY_LOCAL_MACHINE, "Software\\Wow64RegTest");
        CHECK(!r, "RegDeleteKey (%ld)", r);
    }

    /* The 64-bit view on request */
    r = query(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows NT\\CurrentVersion", KEY_WOW64_64KEY,
              "ProductName", buf, sizeof(buf));
    CHECK(!r && buf[0], "KEY_WOW64_64KEY ProductName '%s' (%ld)", buf, r);

    /* 32-bit classes fall back to the shared ones */
    r = RegOpenKeyExA(HKEY_CLASSES_ROOT, "CLSID", 0, KEY_READ, &key);
    if (!r) RegCloseKey(key);
    CHECK(!r, "HKCR\\CLSID (%ld)", r);
    r = query(HKEY_CLASSES_ROOT, "txtfile\\shell\\open\\command", 0, "", buf, sizeof(buf));
    CHECK(!r, "HKCR txtfile open command '%s' (%ld)", buf, r);

    printf("wow64reg: done, %d failure(s)\n", failures);
    fflush(stdout);
    return failures;
}
