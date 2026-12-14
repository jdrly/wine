# I hide AVX at prefix boot

Decided 2026-12-14. Status: accepted. Amends ADR 0004 for one prefix-wide switch.

Mach9 0.7.0 advertises AVX in the shared page even when FEX hides it in CPUID.
With `WINE_HEAT_NO_AVX=1` I stop after SSE4.2 in the Arm port's x86 feature list.
That leaves XSAVE, AVX, AVX2 and x86 XState zero as in Mach9 0.4.0. With any other
value or none I keep Wine 12's feature list.

I set the variable in the Unix environment before I start the prefix. In
`init_startup_info()`, the process that creates the wineboot event calls
`virtual_init_user_shared_data()` through `build_initial_params()` and `run_wineboot()`.
I read it there in `init_shared_data_cpuinfo()`, before `load_compatdb()` and
`heat_init()`. Every process on that server sees the same page. A per-exe rule
or `WINE_HEAT_EXE` would come too late. I restart the prefix to change it.

I keep the shared mapping. A write to a `MAP_PRIVATE` copy would detach the page
from the updates wineserver makes in `server/fd.c`, freezing `SystemTime`,
`InterruptTime` and `TickCount` in that process.

I check the page, the three clocks and `GetEnabledXStateFeatures()` in block 2
of the matrix (jdrly/gw2-on-mac#509, jdrly/FEX#49).
