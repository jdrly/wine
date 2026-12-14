/* GW2 on Mac: I serialize Mach port transfers to the prefix's wineserver
 * (jdrly/gw2-on-mac#513). */
#ifndef __NTDLL_UNIX_HEATMACH_H
#define __NTDLL_UNIX_HEATMACH_H

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <sys/file.h>
#include <unistd.h>

extern __thread int heat_mach_fd __attribute__((visibility("hidden")));

static inline void heat_mach_lock( const char *dir )
{
    char path[PATH_MAX];
    int fd, len;

    if (!dir) return;
    len = snprintf( path, sizeof(path), "%s/mach-port.lock", dir );
    if (len < 0 || (size_t)len >= sizeof(path)) return;
    do fd = open( path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600 );
    while (fd == -1 && errno == EINTR);
    if (fd == -1) return;
    while (flock( fd, LOCK_EX ) == -1)
    {
        if (errno == EINTR) continue;
        close( fd );
        return;
    }
    heat_mach_fd = fd;
}

static inline void heat_mach_unlock(void)
{
    if (heat_mach_fd == -1) return;
    close( heat_mach_fd );
    heat_mach_fd = -1;
}

#endif
