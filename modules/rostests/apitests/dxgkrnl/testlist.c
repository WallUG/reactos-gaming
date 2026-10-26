#define STANDALONE
#include <apitest.h>

extern void func_D3dkmtOpenAdapter(void);
extern void func_StartDxgKrnl(void);
extern void func_StartWddmDod(void);

const struct test winetest_testlist[] =
{
    { "D3dkmtOpenAdapter", func_D3dkmtOpenAdapter },
    { "StartDxgKrnl", func_StartDxgKrnl },
    { "StartWddmDod", func_StartWddmDod },
    { 0, 0 }
};
