#define STANDALONE
#include <apitest.h>

extern void func_Nt6AudioWave(void);
extern void func_Nt6AudioFfmpeg(void);

const struct test winetest_testlist[] =
{
    { "Nt6AudioWave", func_Nt6AudioWave },
    { "Nt6AudioFfmpeg", func_Nt6AudioFfmpeg },
    { 0, 0 }
};
