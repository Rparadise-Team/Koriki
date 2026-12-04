#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/mman.h>
static double ms(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
int main(int c, char **v)
{
    unsigned long pa = strtoul(v[1], 0, 16);
    int fd = open("/dev/mem", O_RDONLY | O_SYNC), i;
    volatile unsigned *m = mmap(0, 0x1000, PROT_READ, MAP_SHARED, fd, pa & ~0xfffUL);
    volatile unsigned *s = (volatile unsigned *)((char *)m + (pa & 0xfff));
    double t0 = ms(); unsigned p0 = s[0x2c / 4], prev = p0; long tot = 0;
    for (i = 0; i < 20; i++) {
        usleep(50000);
        unsigned p = s[0x2c / 4];
        long d = (long)p - (long)prev; if (d < 0) d += s[0x24 / 4];
        tot += d; prev = p;
        printf("%6.0f ms pos %5u (+%ld)\n", ms() - t0, p, d);
    }
    printf("rate %.0f frames/s\n", tot * 1000.0 / (ms() - t0));
    return 0;
}
