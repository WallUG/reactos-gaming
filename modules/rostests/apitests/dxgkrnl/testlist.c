#define STANDALONE
#include <apitest.h>

extern void func_D3dkmtOpenAdapter(void);
extern void func_DxgkrnlAlloc(void);
extern void func_DxgkrnlCompositor(void);
extern void func_DxgkrnlOwnership(void);
extern void func_DxgkrnlPresentSurface(void);
extern void func_DxgkrnlSched(void);
extern void func_DxgkrnlSync(void);
extern void func_DxgkrnlVidPn(void);
extern void func_StartDxgKrnl(void);
extern void func_StartWddmDod(void);
extern void func_WddmNvAdapter(void);

const struct test winetest_testlist[] =
{
    { "D3dkmtOpenAdapter", func_D3dkmtOpenAdapter },
    { "DxgkrnlAlloc", func_DxgkrnlAlloc },
    { "DxgkrnlCompositor", func_DxgkrnlCompositor },
    { "DxgkrnlOwnership", func_DxgkrnlOwnership },
    { "DxgkrnlPresentSurface", func_DxgkrnlPresentSurface },
    { "DxgkrnlSched", func_DxgkrnlSched },
    { "DxgkrnlSync", func_DxgkrnlSync },
    { "DxgkrnlVidPn", func_DxgkrnlVidPn },
    { "StartDxgKrnl", func_StartDxgKrnl },
    { "StartWddmDod", func_StartWddmDod },
    { "WddmNvAdapter", func_WddmNvAdapter },
    { 0, 0 }
};
