#define STANDALONE
#include <apitest.h>

extern void func_Nt6AudioWave(void);
extern void func_Nt6AudioFfmpeg(void);
extern void func_Nt6AudioMMDevice(void);
extern void func_Nt6AudioClient(void);

const struct test winetest_testlist[] =
{
    { "Nt6AudioWave", func_Nt6AudioWave },
    { "Nt6AudioFfmpeg", func_Nt6AudioFfmpeg },
    { "Nt6AudioMMDevice", func_Nt6AudioMMDevice },
    { "Nt6AudioClient", func_Nt6AudioClient },
    { 0, 0 }
};
