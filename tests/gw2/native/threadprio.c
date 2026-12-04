/* gw2 (jdrly/gw2-on-mac#453): reads Mach base priorities (pth_priority = task_base + importance)
 * of named threads in the parent Wine process via proc_pidinfo, so gameprio.exe can observe the
 * kernel's precedence whether WINE_HEAT_GAME_PRIO and WINE_HEAT_COUNT are on or off.
 *
 *   threadprio <out-file> <name1> [name2 ...]
 *
 * Writes one space-separated line of pth_priority values in argument order to <out-file> and exits
 * 0, or prints an error to stderr and exits 1. */
#include <libproc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_NAMES 8
#define MAX_THREADS 512

int main( int argc, char *argv[] )
{
    pid_t pid = getppid();
    uint64_t tids[MAX_THREADS];
    int prios[MAX_NAMES], found[MAX_NAMES];
    int nnames, nbytes, count, i, j;
    FILE *f;

    if (argc < 3 || argc - 2 > MAX_NAMES)
    {
        fprintf( stderr, "usage: threadprio <out-file> <name1> [name2 ...]\n" );
        return 1;
    }
    nnames = argc - 2;
    for (j = 0; j < nnames; j++)
    {
        prios[j] = 0;
        found[j] = 0;
    }

    nbytes = proc_pidinfo( pid, PROC_PIDLISTTHREADS, 0, tids, (int)sizeof(tids) );
    if (nbytes <= 0)
    {
        fprintf( stderr, "threadprio: PROC_PIDLISTTHREADS(%d) returned %d\n", (int)pid, nbytes );
        return 1;
    }
    count = nbytes / (int)sizeof(tids[0]);

    for (i = 0; i < count; i++)
    {
        struct proc_threadinfo pti;
        if (proc_pidinfo( pid, PROC_PIDTHREADINFO, tids[i], &pti, (int)sizeof(pti) ) != (int)sizeof(pti))
            continue;
        pti.pth_name[sizeof(pti.pth_name) - 1] = 0;
        for (j = 0; j < nnames; j++)
        {
            if (strcmp( pti.pth_name, argv[2 + j] )) continue;
            if (found[j])
            {
                fprintf( stderr, "threadprio: duplicate thread name %s\n", argv[2 + j] );
                return 1;
            }
            prios[j] = pti.pth_priority;
            found[j] = 1;
        }
    }

    for (j = 0; j < nnames; j++)
    {
        if (!found[j])
        {
            fprintf( stderr, "threadprio: thread %s not found in pid %d (%d threads)\n",
                     argv[2 + j], (int)pid, count );
            return 1;
        }
    }

    if (!(f = fopen( argv[1], "w" )))
    {
        fprintf( stderr, "threadprio: cannot open %s\n", argv[1] );
        return 1;
    }
    for (j = 0; j < nnames; j++)
        fprintf( f, "%s%d", j ? " " : "", prios[j] );
    fprintf( f, "\n" );
    if (fclose( f ))
    {
        fprintf( stderr, "threadprio: write failed for %s\n", argv[1] );
        return 1;
    }
    return 0;
}
