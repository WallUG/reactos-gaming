#define STANDALONE
#include <apitest.h>

extern void func_Nt6SmpParallelism(void);
extern void func_Nt6SmpKdContention(void);
extern void func_Nt6SmpIphlpapi(void);
extern void func_Nt6SmpTlbCoherency(void);

const struct test winetest_testlist[] =
{
    { "Nt6SmpParallelism", func_Nt6SmpParallelism },
    { "Nt6SmpKdContention", func_Nt6SmpKdContention },
    { "Nt6SmpIphlpapi", func_Nt6SmpIphlpapi },
    { "Nt6SmpTlbCoherency", func_Nt6SmpTlbCoherency },
    { 0, 0 }
};
