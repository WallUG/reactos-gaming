/*
 * PROJECT:         ReactOS kernel-mode tests
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Kernel-Mode Test Suite PsGetVersion/KSE version lie test
 * PROGRAMMER:      Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>

//#define NDEBUG
#include <debug.h>

/*
 * The version lie shim tells the drivers that are listed as exempt that the
 * system is Windows NT 5.2. This test registers the test driver itself and
 * checks that the version reported to it changes accordingly, while a caller
 * that is not exempt keeps seeing the real version.
 */

static const UNICODE_STRING KmtKmtestDriverName = RTL_CONSTANT_STRING(L"kmtest_drv.sys");

static
VOID
TestVersionLie(VOID)
{
    ULONG MajorVersion;
    ULONG MinorVersion;
    ULONG BuildNumber;
    RTL_OSVERSIONINFOW VersionInfo;
    NTSTATUS Status;

    /* A caller that is not exempt gets the real version */
    MajorVersion = MinorVersion = BuildNumber = 0xFFFFFFFF;
    PsGetVersion(&MajorVersion, &MinorVersion, &BuildNumber, NULL);
    ok(MajorVersion != 0xFFFFFFFF, "PsGetVersion did not report a version\n");

    RtlZeroMemory(&VersionInfo, sizeof(VersionInfo));
    VersionInfo.dwOSVersionInfoSize = sizeof(VersionInfo);
    Status = RtlGetVersion(&VersionInfo);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok_eq_ulong(VersionInfo.dwMajorVersion, MajorVersion);
    ok_eq_ulong(VersionInfo.dwMinorVersion, MinorVersion);

    /* Register this driver as version lie exempt */
    Status = KseAddVersionLieDriver(&KmtKmtestDriverName);
    ok_eq_hex(Status, STATUS_SUCCESS);

    /* From now on this driver is told that the system is Windows NT 5.2 */
    MajorVersion = MinorVersion = BuildNumber = 0xFFFFFFFF;
    PsGetVersion(&MajorVersion, &MinorVersion, &BuildNumber, NULL);
    ok_eq_ulong(MajorVersion, 5);
    ok_eq_ulong(MinorVersion, 2);
    ok_eq_ulong(BuildNumber, 3790);

    RtlZeroMemory(&VersionInfo, sizeof(VersionInfo));
    VersionInfo.dwOSVersionInfoSize = sizeof(VersionInfo);
    Status = RtlGetVersion(&VersionInfo);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok_eq_ulong(VersionInfo.dwMajorVersion, 5);
    ok_eq_ulong(VersionInfo.dwMinorVersion, 2);
    ok_eq_ulong(VersionInfo.dwBuildNumber, 3790);

    /* An invalid name has to be rejected */
    {
        UNICODE_STRING Empty = RTL_CONSTANT_STRING(L"");
        Status = KseAddVersionLieDriver(&Empty);
        ok_eq_hex(Status, STATUS_INVALID_PARAMETER);
    }
}

START_TEST(PsGetVersion)
{
    TestVersionLie();
}
