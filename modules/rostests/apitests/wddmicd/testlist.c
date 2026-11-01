#define STANDALONE
#include <apitest.h>

extern void func_WddmIcd(void);

const struct test winetest_testlist[] =
{
    { "WddmIcd", func_WddmIcd },
    { 0, 0 }
};
