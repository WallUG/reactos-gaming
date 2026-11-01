#define STANDALONE
#include <apitest.h>

extern void func_Nt6ActCtx(void);

const struct test winetest_testlist[] =
{
    { "Nt6ActCtx", func_Nt6ActCtx },
    { 0, 0 }
};
