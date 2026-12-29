#define STANDALONE
#include <apitest.h>

extern void func_WddmVulkan(void);

const struct test winetest_testlist[] =
{
    { "WddmVulkan", func_WddmVulkan },
    { 0, 0 }
};
