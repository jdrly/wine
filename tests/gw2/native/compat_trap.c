/* gw2 (jdrly/gw2-on-mac#463): print the Mach trap number of macOS's
 * thread_set_x86_64_compat(uint32_t enable) by checking the libsystem_kernel
 * stub (movn x16, #imm; svc #0x80; ret), the same way FEX's FEXUnixLib does.
 * tests/gw2/arm64/apflg.c runs inside Mach9's entitled wine.app and issues
 * this trap directly so hardware AF (NZCV bit 27) and PF (bit 26) are active. */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>

int main( void )
{
    void *sym = dlsym( RTLD_DEFAULT, "thread_set_x86_64_compat" );
    const uint32_t *code;
    int64_t trap;

    if (!sym)
    {
        fprintf( stderr, "compat_trap: thread_set_x86_64_compat not found\n" );
        return 1;
    }
    code = (const uint32_t *)sym;
    if ((code[0] & 0xffe0001fu) != 0x92800010u || code[1] != 0xd4001001u || code[2] != 0xd65f03c0u)
    {
        fprintf( stderr, "compat_trap: unexpected stub %08x %08x %08x\n", code[0], code[1], code[2] );
        return 1;
    }
    trap = ~(int64_t)((code[0] >> 5) & 0xffffu);
    printf( "%lld\n", (long long)trap );
    return 0;
}
