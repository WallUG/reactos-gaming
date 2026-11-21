#define STANDALONE
#include <apitest.h>

extern void func_Nt6AppV6(void);

const struct test winetest_testlist[] =
{
    { "Nt6AppV6", func_Nt6AppV6 },
    { 0, 0 }
};
