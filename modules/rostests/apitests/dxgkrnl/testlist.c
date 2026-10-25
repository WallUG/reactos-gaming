#define STANDALONE
#include <apitest.h>

extern void func_StartDxgKrnl(void);

const struct test winetest_testlist[] =
{
    { "StartDxgKrnl", func_StartDxgKrnl },
    { 0, 0 }
};
