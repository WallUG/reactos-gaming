#define STANDALONE
#include <apitest.h>

extern void func_Nt6SmpParallelism(void);
extern void func_Nt6SmpKdContention(void);

const struct test winetest_testlist[] =
{
    { "Nt6SmpParallelism", func_Nt6SmpParallelism },
    { "Nt6SmpKdContention", func_Nt6SmpKdContention },
    { 0, 0 }
};
