/* Native platform services: output and a clock. */
#include "plat.h"
#include <stdio.h>
#include <time.h>

void ms_write(int fd, const char *s, size_t n) {
    if (fd == 2) fflush(stdout);
    fwrite(s, 1, n, fd == 2 ? stderr : stdout);
}

double ms_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}
