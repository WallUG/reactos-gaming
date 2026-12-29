#define STANDALONE
#include <apitest.h>

extern void func_Nt6SmpParallelism(void);
extern void func_Nt6SmpKdContention(void);
extern void func_Nt6SmpIphlpapi(void);
extern void func_Nt6SmpTlbCoherency(void);
extern void func_Nt6DevMgmtUninstall(void);
extern void func_Nt6PnpDeleteAndRetry(void);
extern void func_Nt6RealtekNetInf(void);
extern void func_Nt6RealtekHdaInf(void);
extern void func_Nt6Ndis6Pnp(void);

const struct test winetest_testlist[] =
{
    { "Nt6SmpParallelism", func_Nt6SmpParallelism },
    { "Nt6SmpKdContention", func_Nt6SmpKdContention },
    { "Nt6SmpIphlpapi", func_Nt6SmpIphlpapi },
    { "Nt6SmpTlbCoherency", func_Nt6SmpTlbCoherency },
    { "Nt6DevMgmtUninstall", func_Nt6DevMgmtUninstall },
    { "Nt6PnpDeleteAndRetry", func_Nt6PnpDeleteAndRetry },
    { "Nt6RealtekNetInf", func_Nt6RealtekNetInf },
    { "Nt6RealtekHdaInf", func_Nt6RealtekHdaInf },
    { "Nt6Ndis6Pnp", func_Nt6Ndis6Pnp },
    { 0, 0 }
};
