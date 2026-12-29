
#define STANDALONE
#include <apitest.h>

extern void func_PnpDevProps(void);

const struct test winetest_testlist[] =
{
    { "PnpDevProps", func_PnpDevProps },
    { 0, 0 }
};
