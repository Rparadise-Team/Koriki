/* dump RIU banks (16-bit registers, 4-byte stride) */
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
int main(int c, char **v)
{
    int fd = open("/dev/mem", O_RDONLY | O_SYNC), i, k;
    for (k = 1; k < c; k++) {
        unsigned long bank = strtoul(v[k], 0, 16), pa = 0x1F000000UL + bank * 0x200;
        volatile unsigned *m = mmap(0, 0x1000, PROT_READ, MAP_SHARED, fd, pa & ~0xfffUL);
        if (m == MAP_FAILED) { perror("mmap"); continue; }
        volatile unsigned *r = (volatile unsigned *)((char *)m + (pa & 0xfff));
        printf("bank %04lx:\n", bank);
        for (i = 0; i < 128; i++) printf("%04x%s", r[i] & 0xffff, (i & 15) == 15 ? "\n" : " ");
        munmap((void *)m, 0x1000);
    }
    return 0;
}
