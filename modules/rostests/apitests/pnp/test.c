/*
 * PROJECT:     ReactOS API Tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Tests for the device property contract (DEVPKEY)
 * COPYRIGHT:   Copyright 2026 ReactOS NT6 work
 */

#include <apitest.h>

#include <stdio.h>
#include <windef.h>
#include <winbase.h>
#include <winuser.h>
#include <winreg.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <devpropdef.h>

/*
 * The property keys of the devices, with the format id of Windows:
 * {a45c254e-df1c-4efd-8020-67d146a850e0}
 */
static const DEVPROPKEY DevPropKey_DeviceDesc =
    { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 2 };
static const DEVPROPKEY DevPropKey_FriendlyName =
    { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };
static const DEVPROPKEY DevPropKey_UpperFilters =
    { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 19 };
static const DEVPROPKEY DevPropKey_Unknown =
    { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 0x7FFF };

#define TEST_BUFFER_SIZE 1024

typedef struct
{
    HDEVINFO DeviceInfoSet;
    SP_DEVINFO_DATA DeviceInfoData;
    WCHAR InstanceId[MAX_DEVICE_ID_LEN + 1];
} TEST_DEVICE;

/*
 * Opens the registry key of the instance of a device, which is where the
 * properties of the device live.
 */
static HKEY OpenInstanceKey(const TEST_DEVICE *Device, REGSAM DesiredAccess)
{
    HKEY EnumKey;
    HKEY InstanceKey = INVALID_HANDLE_VALUE;
    LPCWSTR Separator;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                      L"SYSTEM\\CurrentControlSet\\Enum",
                      0,
                      KEY_READ,
                      &EnumKey) != ERROR_SUCCESS)
    {
        return INVALID_HANDLE_VALUE;
    }

    Separator = wcschr(Device->InstanceId, L'\\');
    if (Separator == NULL)
    {
        RegCloseKey(EnumKey);
        return INVALID_HANDLE_VALUE;
    }

    if (RegOpenKeyExW(EnumKey,
                      Device->InstanceId,
                      0,
                      DesiredAccess,
                      &InstanceKey) == ERROR_SUCCESS)
    {
        RegCloseKey(EnumKey);
        return InstanceKey;
    }

    RegCloseKey(EnumKey);
    return INVALID_HANDLE_VALUE;
}

/*
 * Looks for a device that has the given property, which the kernel reads
 * from the registry of the instance of the device.
 */
static BOOL FindDeviceWithProperty(TEST_DEVICE *Device, const DEVPROPKEY *PropertyKey)
{
    SP_DEVINFO_DATA DeviceInfoData;
    DWORD DeviceIndex;
    BOOL Found = FALSE;

    Device->DeviceInfoSet = SetupDiGetClassDevsW(NULL,
                                                 NULL,
                                                 NULL,
                                                 DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (Device->DeviceInfoSet == INVALID_HANDLE_VALUE)
    {
        return FALSE;
    }

    DeviceInfoData.cbSize = sizeof(SP_DEVINFO_DATA);

    for (DeviceIndex = 0; !Found; DeviceIndex++)
    {
        DEVPROPTYPE PropertyType;
        DWORD RequiredSize;
        WCHAR Buffer[TEST_BUFFER_SIZE];

        if (!SetupDiEnumDeviceInfo(Device->DeviceInfoSet, DeviceIndex, &DeviceInfoData))
        {
            break;
        }

        if (!SetupDiGetDeviceInstanceIdW(Device->DeviceInfoSet,
                                         &DeviceInfoData,
                                         Device->InstanceId,
                                         sizeof(Device->InstanceId) / sizeof(WCHAR),
                                         NULL))
        {
            continue;
        }

        PropertyType = DEVPROP_TYPE_EMPTY;
        RequiredSize = 0;
        if (!SetupDiGetDevicePropertyW(Device->DeviceInfoSet,
                                       &DeviceInfoData,
                                       PropertyKey,
                                       &PropertyType,
                                       (PBYTE)Buffer,
                                       sizeof(Buffer),
                                       &RequiredSize,
                                       0))
        {
            continue;
        }

        Device->DeviceInfoData = DeviceInfoData;
        Found = TRUE;
    }

    if (!Found)
    {
        /* The set of devices is not needed anymore */
        SetupDiDestroyDeviceInfoList(Device->DeviceInfoSet);
        Device->DeviceInfoSet = INVALID_HANDLE_VALUE;
    }

    return Found;
}

/*
 * The reading of the properties of a device.
 */
static void test_ReadProperties(void)
{
    TEST_DEVICE Device;
    DEVPROPTYPE PropertyType;
    DWORD RequiredSize;
    DWORD DescSize;
    DWORD SmallRequiredSize;
    WCHAR Buffer[TEST_BUFFER_SIZE];
    WCHAR SmallBuffer[2];
    HKEY InstanceKey;
    WCHAR RegistryValue[TEST_BUFFER_SIZE];
    DWORD RegistryType;
    DWORD RegistrySize;

    memset(&Device, 0, sizeof(Device));

    if (!FindDeviceWithProperty(&Device, &DevPropKey_DeviceDesc))
    {
        ok(FALSE, "No device with a description was found\n");
        return;
    }

    /* The description of the device has to be a string */
    PropertyType = DEVPROP_TYPE_EMPTY;
    RequiredSize = 0;
    ok(SetupDiGetDevicePropertyW(Device.DeviceInfoSet,
                                 &Device.DeviceInfoData,
                                 &DevPropKey_DeviceDesc,
                                 &PropertyType,
                                 (PBYTE)Buffer,
                                 sizeof(Buffer),
                                 &RequiredSize,
                                 0),
       "SetupDiGetDevicePropertyW(DeviceDesc) failed, error %lu\n",
       GetLastError());
    ok(PropertyType == DEVPROP_TYPE_STRING,
       "Expected the type %lx, got %lx\n",
       (DWORD)DEVPROP_TYPE_STRING, (DWORD)PropertyType);
    ok(RequiredSize > sizeof(WCHAR),
       "Expected a description, got %lu bytes\n", RequiredSize);
    ok(Buffer[0] != L'\0', "The description is empty\n");

    /* The size of the description is kept apart, because the calls that fail
       below set the size that they report to zero */
    DescSize = RequiredSize;

    /* The description is the value of the instance key */
    InstanceKey = OpenInstanceKey(&Device, KEY_READ);
    if (InstanceKey != INVALID_HANDLE_VALUE)
    {
        RegistryType = 0;
        RegistrySize = sizeof(RegistryValue);
        if (RegQueryValueExW(InstanceKey,
                             L"DeviceDesc",
                             NULL,
                             &RegistryType,
                             (LPBYTE)RegistryValue,
                             &RegistrySize) == ERROR_SUCCESS)
        {
            ok(RegistryType == REG_SZ,
               "Expected the registry type %lx, got %lx\n",
               (DWORD)REG_SZ, RegistryType);
            ok(wcscmp(RegistryValue, Buffer) == 0,
               "Expected '%ls', got '%ls'\n", RegistryValue, Buffer);
        }
        RegCloseKey(InstanceKey);
    }

    /* A buffer that is too small has to say how much data is needed */
    SmallRequiredSize = 0;
    SetLastError(0xdeadbeef);
    ok(!SetupDiGetDevicePropertyW(Device.DeviceInfoSet,
                                  &Device.DeviceInfoData,
                                  &DevPropKey_DeviceDesc,
                                  &PropertyType,
                                  (PBYTE)SmallBuffer,
                                  sizeof(SmallBuffer),
                                  &SmallRequiredSize,
                                  0),
       "SetupDiGetDevicePropertyW() with a small buffer should fail\n");
    ok(GetLastError() == ERROR_INSUFFICIENT_BUFFER,
       "Expected the error %lu, got %lu\n",
       (DWORD)ERROR_INSUFFICIENT_BUFFER, GetLastError());
    ok(SmallRequiredSize == DescSize,
       "Expected the size %lu, got %lu\n", DescSize, SmallRequiredSize);

    /* A property that the kernel does not know has to be an error */
    SetLastError(0xdeadbeef);
    ok(!SetupDiGetDevicePropertyW(Device.DeviceInfoSet,
                                  &Device.DeviceInfoData,
                                  &DevPropKey_UpperFilters,
                                  &PropertyType,
                                  (PBYTE)Buffer,
                                  sizeof(Buffer),
                                  &RequiredSize,
                                  0),
       "SetupDiGetDevicePropertyW(UpperFilters) should fail\n");
    ok(GetLastError() == ERROR_NOT_FOUND,
       "Expected the error %lu, got %lu\n",
       (DWORD)ERROR_NOT_FOUND, GetLastError());

    /* The same goes for a property that does not exist at all */
    SetLastError(0xdeadbeef);
    ok(!SetupDiGetDevicePropertyW(Device.DeviceInfoSet,
                                  &Device.DeviceInfoData,
                                  &DevPropKey_Unknown,
                                  &PropertyType,
                                  (PBYTE)Buffer,
                                  sizeof(Buffer),
                                  &RequiredSize,
                                  0),
       "SetupDiGetDevicePropertyW(unknown) should fail\n");
    ok(GetLastError() == ERROR_NOT_FOUND,
       "Expected the error %lu, got %lu\n",
       (DWORD)ERROR_NOT_FOUND, GetLastError());

    /* The manager of the device has to give the same value. The functions of
       the manager are taken from cfgmgr32.dll, which only forwards them to
       setupapi.dll. */
    {
        typedef CONFIGRET (WINAPI *PCM_GET_DEVNODE_PROPERTY)(DEVINST,
                                                              const DEVPROPKEY *,
                                                              DEVPROPTYPE,
                                                              PBYTE,
                                                              DWORD,
                                                              PDWORD,
                                                              PDWORD);
        HMODULE CfgMgr32;
        PCM_GET_DEVNODE_PROPERTY CMGetDevNodeProperty;
        DEVINST DevNode;
        CONFIGRET Cr;
        DWORD CfgRequiredSize;

        CfgMgr32 = LoadLibraryW(L"cfgmgr32.dll");
        ok(CfgMgr32 != NULL, "LoadLibrary(cfgmgr32.dll) failed\n");

        CMGetDevNodeProperty = NULL;
        if (CfgMgr32 != NULL)
        {
            CMGetDevNodeProperty = (PCM_GET_DEVNODE_PROPERTY)
                GetProcAddress(CfgMgr32, "CM_Get_DevNode_PropertyW");
            ok(CMGetDevNodeProperty != NULL,
               "CM_Get_DevNode_PropertyW() is not in cfgmgr32.dll\n");
        }

        if ((CfgMgr32 != NULL) && (CMGetDevNodeProperty != NULL) &&
            (CM_Locate_DevNodeW(&DevNode, Device.InstanceId, CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS))
        {
            PropertyType = DEVPROP_TYPE_EMPTY;
            CfgRequiredSize = 0;
            Cr = CMGetDevNodeProperty(DevNode,
                                      &DevPropKey_DeviceDesc,
                                      DEVPROP_TYPE_EMPTY,
                                      (PBYTE)Buffer,
                                      sizeof(Buffer),
                                      &CfgRequiredSize,
                                      NULL);
            ok(Cr == CR_SUCCESS,
               "CM_Get_DevNode_PropertyW() failed with %lx\n", Cr);
            ok(CfgRequiredSize == DescSize,
               "Expected the size %lu, got %lu\n", DescSize, CfgRequiredSize);
        }

        if (CfgMgr32 != NULL)
        {
            FreeLibrary(CfgMgr32);
        }
    }

    SetupDiDestroyDeviceInfoList(Device.DeviceInfoSet);
}

/*
 * The writing of the properties of a device.
 */
static void test_WriteProperties(void)
{
    TEST_DEVICE Device;
    DEVPROPTYPE PropertyType;
    DWORD RequiredSize;
    WCHAR NewName[] = L"PnpDevProps test";
    WCHAR Buffer[TEST_BUFFER_SIZE];
    WCHAR OriginalName[TEST_BUFFER_SIZE];
    DWORD OriginalType;
    DWORD OriginalSize;
    HKEY InstanceKey;
    BOOL HadFriendlyName;

    memset(&Device, 0, sizeof(Device));

    if (!FindDeviceWithProperty(&Device, &DevPropKey_DeviceDesc))
    {
        ok(FALSE, "No device with a description was found\n");
        return;
    }

    /* The properties live in the registry of the instance of the device, so
       the test needs to write there to be able to restore the value that it
       changes */
    InstanceKey = OpenInstanceKey(&Device, KEY_READ | KEY_WRITE);
    if (InstanceKey == INVALID_HANDLE_VALUE)
    {
        ok(TRUE, "The registry of the instance cannot be opened for writing, "
                 "the writing of the properties cannot be tested\n");
        SetupDiDestroyDeviceInfoList(Device.DeviceInfoSet);
        return;
    }

    /* The original value is kept to be able to restore it at the end */
    HadFriendlyName = FALSE;
    OriginalType = REG_SZ;
    OriginalSize = sizeof(OriginalName);
    if (RegQueryValueExW(InstanceKey,
                         L"FriendlyName",
                         NULL,
                         &OriginalType,
                         (LPBYTE)OriginalName,
                         &OriginalSize) == ERROR_SUCCESS)
    {
        if (OriginalType != REG_SZ)
        {
            /* The kernel only gives the values that are strings */
            ok(TRUE, "The friendly name is not a string, the writing of the "
                     "properties cannot be tested\n");
            RegCloseKey(InstanceKey);
            SetupDiDestroyDeviceInfoList(Device.DeviceInfoSet);
            return;
        }
        HadFriendlyName = TRUE;
    }
    else
    {
        /* The property is created, so that the writing can be tested */
        if (RegSetValueExW(InstanceKey,
                           L"FriendlyName",
                           0,
                           REG_SZ,
                           (PBYTE)L"PnpDevProps original",
                           sizeof(L"PnpDevProps original")) != ERROR_SUCCESS)
        {
            ok(TRUE, "The friendly name cannot be created, the writing of "
                     "the properties cannot be tested\n");
            RegCloseKey(InstanceKey);
            SetupDiDestroyDeviceInfoList(Device.DeviceInfoSet);
            return;
        }
    }

    /* The property that was created has to be read back */
    PropertyType = DEVPROP_TYPE_EMPTY;
    RequiredSize = 0;
    ok(SetupDiGetDevicePropertyW(Device.DeviceInfoSet,
                                 &Device.DeviceInfoData,
                                 &DevPropKey_FriendlyName,
                                 &PropertyType,
                                 (PBYTE)Buffer,
                                 sizeof(Buffer),
                                 &RequiredSize,
                                 0),
       "SetupDiGetDevicePropertyW(FriendlyName) failed, error %lu\n",
       GetLastError());
    ok(PropertyType == DEVPROP_TYPE_STRING,
       "Expected the type %lx, got %lx\n",
       (DWORD)DEVPROP_TYPE_STRING, (DWORD)PropertyType);

    /* The new name has to be written */
    ok(SetupDiSetDevicePropertyW(Device.DeviceInfoSet,
                                 &Device.DeviceInfoData,
                                 &DevPropKey_FriendlyName,
                                 DEVPROP_TYPE_STRING,
                                 (PBYTE)NewName,
                                 (DWORD)((wcslen(NewName) + 1) * sizeof(WCHAR)),
                                 0),
       "SetupDiSetDevicePropertyW() failed, error %lu\n", GetLastError());

    /* And it has to be read back */
    memset(Buffer, 0, sizeof(Buffer));
    PropertyType = DEVPROP_TYPE_EMPTY;
    RequiredSize = 0;
    ok(SetupDiGetDevicePropertyW(Device.DeviceInfoSet,
                                 &Device.DeviceInfoData,
                                 &DevPropKey_FriendlyName,
                                 &PropertyType,
                                 (PBYTE)Buffer,
                                 sizeof(Buffer),
                                 &RequiredSize,
                                 0),
       "SetupDiGetDevicePropertyW(FriendlyName) failed, error %lu\n",
       GetLastError());
    ok(wcscmp(Buffer, NewName) == 0,
       "Expected '%ls', got '%ls'\n", NewName, Buffer);

    /* The old value is put back, no matter what happened before */
    if (HadFriendlyName)
    {
        RegSetValueExW(InstanceKey,
                       L"FriendlyName",
                       0,
                       OriginalType,
                       (PBYTE)OriginalName,
                       OriginalSize);
    }
    else
    {
        RegDeleteValueW(InstanceKey, L"FriendlyName");
    }

    RegCloseKey(InstanceKey);
    SetupDiDestroyDeviceInfoList(Device.DeviceInfoSet);
}

START_TEST(PnpDevProps)
{
    test_ReadProperties();
    test_WriteProperties();
}
