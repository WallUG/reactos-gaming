#define STANDALONE
#include <apitest.h>

extern void func_Nt6SmpParallelism(void);

const struct test winetest_testlist[] =
{
    { "Nt6SmpParallelism", func_Nt6SmpParallelism },
    { 0, 0 }
};
