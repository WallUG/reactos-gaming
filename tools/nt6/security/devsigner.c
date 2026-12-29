/*
 * PROJECT:     ReactOS NT6 regression tools
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Lo que dice el administrador de dispositivos de los ficheros de un driver
 *
 * devsigner.exe <principio del identificador de un dispositivo>...
 *
 * Abre las propiedades de cada dispositivo, pasa por sus paginas hasta la del
 * driver, pulsa "Detalles" y lee proveedor, version y firmante de cada fichero.
 *
 * Compilar: x86_64-w64-mingw32-gcc -O2 -Wall devsigner.c -o devsigner64.exe -lcomctl32 -lsetupapi
 */
#define _WIN32_WINNT 0x0600
#include <windows.h>
#include <commctrl.h>
#include <prsht.h>
#include <setupapi.h>
#include <stdio.h>

/* dll/win32/devmgr/resource.h */
#define IDC_DIGITALSIGNER 0x590
#define IDC_DRIVERDETAILS 0x591
#define IDC_DRIVERFILES   0x592
#define IDC_FILEPROVIDER  0x593
#define IDC_FILEVERSION   0x594

static INT_PTR (WINAPI *pDevicePropertiesW)(HWND, LPCWSTR, LPCWSTR, BOOL);

typedef struct { int Id; HWND Control; } SEARCH;

static BOOL CALLBACK FindChild(HWND Window, LPARAM Parameter)
{
    SEARCH *Search = (SEARCH *)Parameter;
    if (GetDlgCtrlID(Window) != Search->Id || !IsWindowVisible(Window)) return TRUE;
    Search->Control = Window;
    return FALSE;
}

static BOOL CALLBACK FindTop(HWND Window, LPARAM Parameter)
{
    SEARCH *Search = (SEARCH *)Parameter;
    DWORD Process;
    GetWindowThreadProcessId(Window, &Process);
    if (Process != GetCurrentProcessId() || !IsWindowVisible(Window)) return TRUE;
    if (!Search->Id)
    {
        /* La hoja de propiedades es la que tiene pestanas */
        if (SendMessageW(Window, PSM_GETTABCONTROL, 0, 0)) Search->Control = Window;
    }
    else
        EnumChildWindows(Window, FindChild, Parameter);
    return !Search->Control;
}

static HWND Wait(int Id, DWORD Milliseconds)
{
    SEARCH Search = { Id, NULL };
    DWORD Start = GetTickCount();
    do
    {
        EnumWindows(FindTop, (LPARAM)&Search);
        if (Search.Control) break;
        Sleep(50);
    } while (GetTickCount() - Start < Milliseconds);
    return Search.Control;
}

/* El primer dispositivo presente cuyo identificador empieza asi */
static BOOL Device(const char *Prefix, WCHAR *Id, DWORD Size)
{
    WCHAR Wide[MAX_PATH];
    SP_DEVINFO_DATA Data = { sizeof(Data) };
    HDEVINFO Set = SetupDiGetClassDevsW(NULL, NULL, NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    BOOL Found = FALSE;
    DWORD i;

    MultiByteToWideChar(CP_ACP, 0, Prefix, -1, Wide, MAX_PATH);
    for (i = 0; !Found && SetupDiEnumDeviceInfo(Set, i, &Data); i++)
        Found = SetupDiGetDeviceInstanceIdW(Set, &Data, Id, Size, NULL) && !_wcsnicmp(Id, Wide, wcslen(Wide));
    SetupDiDestroyDeviceInfoList(Set);
    return Found;
}

static DWORD WINAPI Properties(PVOID Id)
{
    return pDevicePropertiesW(NULL, NULL, Id, FALSE) < 0;
}

static void Text(HWND Dialog, int Id, char *Buffer, int Size)
{
    WCHAR Wide[256] = L"";
    GetDlgItemTextW(Dialog, Id, Wide, 256);
    WideCharToMultiByte(CP_ACP, 0, Wide, -1, Buffer, Size, NULL, NULL);
}

int main(int argc, char **argv)
{
    HMODULE Devmgr = LoadLibraryA("devmgr.dll");
    int i, Page, Item, Files, Total = 0;

    pDevicePropertiesW = Devmgr ? (void *)GetProcAddress(Devmgr, (LPCSTR)8) : NULL;
    if (!pDevicePropertiesW) { printf("FALLO: devmgr.dll %lu\n", GetLastError()); return 1; }

    for (i = 1; i < argc; i++)
    {
        WCHAR Id[MAX_PATH];
        HWND Sheet, Button = NULL, List, Dialog;
        HANDLE Thread;

        if (!Device(argv[i], Id, MAX_PATH)) { printf("%s\n  FALLO: no esta\n", argv[i]); continue; }
        printf("%ls\n", Id);
        Thread = CreateThread(NULL, 0, Properties, Id, 0, NULL);
        Sheet = Wait(0, 20000);
        if (!Sheet) { printf("  FALLO: no se abre\n"); continue; }
        for (Page = 0; Page < 10 && !Button; Page++)
        {
            SendMessageW(Sheet, PSM_SETCURSEL, Page, 0);
            Button = Wait(IDC_DRIVERDETAILS, 300);
        }
        if (Button)
        {
            PostMessageW(GetParent(Button), WM_COMMAND, MAKEWPARAM(IDC_DRIVERDETAILS, BN_CLICKED), (LPARAM)Button);
            List = Wait(IDC_DRIVERFILES, 20000);
            if (List)
            {
                Dialog = GetParent(List);
                Files = ListView_GetItemCount(List);
                for (Item = 0; Item < Files; Item++)
                {
                    char Name[MAX_PATH], Provider[256], Version[256], Signer[256];
                    LVITEMA Entry = { 0 };
                    Entry.pszText = Name;
                    Entry.cchTextMax = MAX_PATH;
                    SendMessageA(List, LVM_GETITEMTEXTA, Item, (LPARAM)&Entry);
                    ListView_SetItemState(List, Item, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                    Text(Dialog, IDC_FILEPROVIDER, Provider, 256);
                    Text(Dialog, IDC_FILEVERSION, Version, 256);
                    Text(Dialog, IDC_DIGITALSIGNER, Signer, 256);
                    printf("  %s | %s | %s | %s\n", Name, Provider, Version, Signer);
                    Total++;
                }
                PostMessageW(Dialog, WM_COMMAND, IDCANCEL, 0);
            }
            else
                printf("  FALLO: sin detalles\n");
        }
        else
            printf("  FALLO: sin pagina del driver\n");
        Sleep(300);
        PostMessageW(Sheet, PSM_PRESSBUTTON, PSBTN_CANCEL, 0);
        if (WaitForSingleObject(Thread, 10000)) printf("  FALLO: no se cierra\n");
        CloseHandle(Thread);
    }
    printf("firmantes: %d ficheros\n", Total);
    return !Total;
}
