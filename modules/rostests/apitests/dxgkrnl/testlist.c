#define STANDALONE
#include <apitest.h>

extern void func_StartDxgKrnl(void);
extern void func_StartWddmDod(void);

const struct test winetest_testlist[] =
{
    { "StartDxgKrnl", func_StartDxgKrnl },
    { "StartWddmDod", func_StartWddmDod },
    { 0, 0 }
};
