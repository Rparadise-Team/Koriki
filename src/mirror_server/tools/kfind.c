/* find kernel copies of the audio DMA parameters: word pair (ring MIU address, ring size) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
int main(int c, char **v)
{
    unsigned w1 = strtoul(v[1], 0, 16), w2 = strtoul(v[2], 0, 16);
    unsigned long ranges[][2] = { { 0x20000000, 0x26700000 }, { 0x27c00000, 0x27f00000 } }, a, CH = 0x100000;
    int fd = open("/dev/mem", O_RDONLY | O_SYNC), r, k;
    for (r = 0; r < 2; r++)
        for (a = ranges[r][0]; a < ranges[r][1]; a += CH) {
            unsigned *m = mmap(0, CH, PROT_READ, MAP_SHARED, fd, a), i;
            if (m == MAP_FAILED) continue;
            for (i = 1; i + 1 < CH / 4; i++)
                if (m[i] == w1 && m[i + 1] == w2) {
                    printf("%08lx:", a + i * 4);
                    for (k = -4; k < 12; k++) if (i + k < CH / 4) printf(" %08x", m[i + k]);
                    printf("\n");
                }
            munmap(m, CH);
        }
    return 0;
}
