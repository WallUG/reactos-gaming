#define STANDALONE
#include <apitest.h>

extern void func_ApiSet(void);

const struct test winetest_testlist[] =
{
    { "ApiSet", func_ApiSet },
    { 0, 0 }
};
