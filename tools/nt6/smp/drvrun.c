/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Loads a test driver, prints the text file that it leaves and unloads it
 *
 * usage: drvrun <driver.sys> <result.txt>
 */
#include <windows.h>
#include <stdio.h>

int main(int argc, char **argv)
{
    char path[MAX_PATH], line[256];
    SC_HANDLE manager, service;
    SERVICE_STATUS status;
    int failed = 1;
    FILE *file;

    if (argc < 3 || !GetFullPathNameA(argv[1], MAX_PATH, path, NULL)) return 2;
    DeleteFileA(argv[2]);
    manager = OpenSCManagerA(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    if (!manager) return printf("FALLO: OpenSCManager %lu\n", GetLastError()), 1;
    service = CreateServiceA(manager, "nt6drvrun", NULL, SERVICE_ALL_ACCESS, SERVICE_KERNEL_DRIVER,
                             SERVICE_DEMAND_START, SERVICE_ERROR_NORMAL, path, NULL, NULL, NULL, NULL, NULL);
    if (!service) return printf("FALLO: CreateService %lu\n", GetLastError()), 1;
    if (!StartServiceA(service, 0, NULL)) printf("FALLO: StartService %lu\n", GetLastError());
    else ControlService(service, SERVICE_CONTROL_STOP, &status);
    DeleteService(service);
    file = fopen(argv[2], "r");
    if (file)
    {
        while (fgets(line, sizeof(line), file))
        {
            fputs(line, stdout);
            if (strstr(line, " 0 fallos")) failed = 0;
        }
        fclose(file);
    }
    return failed;
}
