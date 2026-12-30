/* File-descriptor leak test for SANE backends.
 *
 * Repeats sane_init / sane_get_devices / sane_exit (plus sane_open /
 * sane_close on the first device found, if any) and prints the number of
 * open pipes, sockets and other descriptors after each step. A backend
 * that releases everything returns to the starting counts after every
 * sane_exit; one that leaks grows by the same amount each cycle.
 *
 * This is how AirSane's "Too many open files" was traced to the stock
 * SANE USB backends rather than to this port. See PORTING.md.
 *
 * Build:
 *   cc -W -Wall -Werror $(pkg-config --cflags sane-backends) \
 *      -o test-fd-leak test-fd-leak.c $(pkg-config --libs sane-backends)
 *
 * Run against the installed backend list:
 *   ./test-fd-leak [cycles]
 *
 * Run against a chosen list (SANE reads dll.conf from SANE_CONFIG_DIR):
 *   mkdir conf && echo airscan > conf/dll.conf
 *   SANE_CONFIG_DIR=$PWD/conf ./test-fd-leak
 *
 * test-fd-leak.sh runs this once per backend to find the leaking ones.
 *
 * Exit status: 0 if every sane_exit returned to the starting counts,
 * 1 if descriptors leaked, 2 on usage error.
 */

#include <sane/sane.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/stat.h>

struct fdcount {
    int pipes, sockets, other;
};

static struct fdcount
count_fds (void)
{
    struct fdcount c = {0, 0, 0};
    struct rlimit  rl;
    struct stat    st;
    int            fd, max = 4096;

    if (getrlimit(RLIMIT_NOFILE, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY &&
        rl.rlim_cur < (rlim_t) max) {
        max = (int) rl.rlim_cur;
    }

    for (fd = 0; fd < max; fd++) {
        if (fstat(fd, &st) != 0) {
            continue;
        }
        if (S_ISFIFO(st.st_mode)) {
            c.pipes++;
        } else if (S_ISSOCK(st.st_mode)) {
            c.sockets++;
        } else {
            c.other++;
        }
    }

    return c;
}

static void
report (const char *what, int cycle, struct fdcount c)
{
    printf("%-22s #%-3d pipes=%-4d sockets=%-4d other=%-4d\n",
           what, cycle, c.pipes, c.sockets, c.other);
    fflush(stdout);
}

int
main (int argc, char **argv)
{
    const SANE_Device **devices;
    SANE_Handle         handle;
    struct fdcount      start, now;
    int                 cycles = 3, cycle, leaked = 0;

    if (argc > 2 || (argc == 2 && (cycles = atoi(argv[1])) < 1)) {
        fprintf(stderr, "usage: %s [cycles]\n", argv[0]);
        return 2;
    }

    start = count_fds();
    report("start", 0, start);

    for (cycle = 1; cycle <= cycles; cycle++) {
        if (sane_init(NULL, NULL) != SANE_STATUS_GOOD) {
            fprintf(stderr, "sane_init failed\n");
            return 2;
        }

        if (sane_get_devices(&devices, SANE_FALSE) != SANE_STATUS_GOOD) {
            devices = NULL;
        }
        report("init+get_devices", cycle, count_fds());

        /* Only open a device that exists: several backends crash in
         * sane_open when given a name they did not enumerate. */
        if (devices != NULL && devices[0] != NULL) {
            if (sane_open(devices[0]->name, &handle) == SANE_STATUS_GOOD) {
                sane_close(handle);
            }
            report("open+close", cycle, count_fds());
        }

        sane_exit();
        now = count_fds();
        report("after sane_exit", cycle, now);

        if (now.pipes != start.pipes || now.sockets != start.sockets) {
            leaked = 1;
        }
    }

    printf("%s\n", leaked ? "LEAK" : "OK");
    return leaked;
}

/* vim:ts=8:sw=4:et
 */
