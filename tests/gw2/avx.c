/* gw2 (jdrly/gw2-on-mac#509): I read KUSER_SHARED_DATA directly at the offsets in include/ddk/wdm.h. */
#define _WIN32_WINNT 0x0a00
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

int main(void)
{
    const volatile BYTE *page = (const volatile BYTE *)0x7ffe0000;
    const volatile BYTE *pf = page + 0x274;
    const volatile XSTATE_CONFIGURATION *xs = (const volatile XSTATE_CONFIGURATION *)(page + 0x3d8);
    const volatile DWORD *interrupt = (const volatile DWORD *)(page + 0x008);
    const volatile DWORD *system_time = (const volatile DWORD *)(page + 0x014);
    const volatile DWORD *tick = (const volatile DWORD *)(page + 0x320);
    const char *mode = getenv( "GW2_TEST_AVX" );
    DWORD64 enabled = GetEnabledXStateFeatures();
    DWORD start_tick, start_time, start_interrupt;
    BOOL visible;

    if (!mode || (strcmp( mode, "hidden" ) && strcmp( mode, "visible" ))) return 1;
    visible = !strcmp( mode, "visible" );
    printf( "gw2 test avx: expected %s, XSAVE %u AVX %u AVX2 %u XState %#llx volatile %#llx API %#llx\n",
            mode, pf[PF_XSAVE_ENABLED], pf[PF_AVX_INSTRUCTIONS_AVAILABLE], pf[PF_AVX2_INSTRUCTIONS_AVAILABLE],
            xs->EnabledFeatures, xs->EnabledVolatileFeatures, enabled );
    if (pf[PF_XSAVE_ENABLED] != visible || pf[PF_AVX_INSTRUCTIONS_AVAILABLE] != visible ||
        pf[PF_AVX2_INSTRUCTIONS_AVAILABLE] != visible || !pf[PF_SSE4_2_INSTRUCTIONS_AVAILABLE] ||
        !pf[PF_COMPARE_EXCHANGE128] || !pf[PF_RDTSCP_INSTRUCTION_AVAILABLE]) return 1;
    if (xs->EnabledFeatures != (visible ? XSTATE_MASK_LEGACY | XSTATE_MASK_AVX : 0) ||
        xs->EnabledVolatileFeatures != xs->EnabledFeatures || enabled != xs->EnabledFeatures ||
        (xs->Features[XSTATE_AVX].Offset != 0) != visible || (xs->Features[XSTATE_AVX].Size != 0) != visible) return 1;

    start_tick = *tick;
    start_time = *system_time;
    start_interrupt = *interrupt;
    for (int i = 0; i < 50; i++)
    {
        Sleep( 20 );
        if ((LONG)(*tick - start_tick) > 0 && (LONG)(*system_time - start_time) > 0 &&
            (LONG)(*interrupt - start_interrupt) > 0)
        {
            puts( "gw2 test avx: passed" );
            return 0;
        }
    }
    puts( "gw2 test avx: shared clocks stalled" );
    return 1;
}
