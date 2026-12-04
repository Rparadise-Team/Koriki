/*
 * kp - prepare the Miyoo Mini Plus (stock kernel 4.9.84, firmware 202306282128)
 * hardware JPEG encoder for use. Two fixes in the loaded mi_venc module, RAM only
 * (lost on reboot, nothing is written to flash or SD):
 *   1. make the JPEG device register with reject_cmdq=1 (the CMDQ service does not
 *      work on this SoC and the unfixed path crashes the mi_sys worker thread)
 *   2. name the encoder output ring "daemon-vencrg%d" so that the Miyoo SDL/RetroArch
 *      "freemma" cleanup, which spares names starting with "daemon", leaves it alone
 *   3. in mi_sys, make freeing an MMA chunk that is still in use return an error
 *      instead of hitting a kernel BUG (freemma tries to free in-flight encoder
 *      input buffers when an app starts or exits)
 * Usage: kp          report only
 *        kp patch    apply (safe to run again)
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include "pat.h"
#include "pat2.h"

#define MAXH 16
static unsigned long hc[MAXH], hs[MAXH], hm[MAXH];
static int nc, ns, nm;

static void add(unsigned long *h, int *n, unsigned long a)
{
    int k;
    for (k = 0; k < *n; k++) if (h[k] == a) return;
    if (*n < MAXH) h[(*n)++] = a;
}

int main(int argc, char **argv)
{
    int dop = argc > 1 && !strcmp(argv[1], "patch");
    int fd = open("/dev/mem", dop ? O_RDWR | O_SYNC : O_RDONLY | O_SYNC);
    if (fd < 0) { perror("/dev/mem"); return 1; }

    /* code pattern, original and already-fixed variants */
    unsigned char c0[sizeof PAT], c1[sizeof PAT];
    memcpy(c0, PAT, sizeof PAT);
    memcpy(c1, PAT, sizeof PAT);
    c1[PATCH_OFF] = 0xc4;
    /* ring name: built at run time so this binary does not match itself */
    char s0[16] = "venc", s1[16] = "daemon";
    strcat(s0, "-ring-mem%d");
    strcat(s1, "-vencrg%d");

    unsigned long ranges[][2] = { { 0x20000000, 0x26700000 }, { 0x27c00000, 0x27f00000 } };
    const unsigned long CH = 0x100000, OV = 0x1000;
    int r, code_done = 0, name_done = 0, free_done = 0;
    for (r = 0; r < 2; r++) {
        unsigned long a;
        for (a = ranges[r][0]; a < ranges[r][1]; a += CH) {
            unsigned long len = CH + OV;
            if (a + len > ranges[r][1]) len = ranges[r][1] - a;
            unsigned char *m = mmap(0, len, PROT_READ, MAP_SHARED, fd, a), *p;
            if (m == MAP_FAILED) continue;
            for (p = m; (p = memmem(p, m + len - p, c0, sizeof c0)); p++)
                if (((a + (p - m)) & 0xfff) == 0x170) add(hc, &nc, a + (p - m));
            for (p = m; (p = memmem(p, m + len - p, c1, sizeof c1)); p++)
                if (((a + (p - m)) & 0xfff) == 0x170) code_done = 1;
            for (p = m; (p = memmem(p, m + len - p, SB, sizeof SB)); p++) {
                unsigned long pa = a + (p - m) - S_GAP;
                if ((pa & 0xfff) != S_PAGEOFF || p - m < S_GAP) continue;
                const unsigned char *q = p - S_GAP;
                if (memcmp(q, SA, S_FIX) || memcmp(q + S_FIX + 2, SA + S_FIX + 2, sizeof SA - S_FIX - 2)) continue;
                if (q[S_FIX] == SA[S_FIX] && q[S_FIX + 1] == SA[S_FIX + 1]) add(hm, &nm, pa);
                else if (q[S_FIX] == 0x1c && q[S_FIX + 1] == 0xe0) free_done = 1;
            }
            for (p = m; (p = memmem(p, m + len - p, s0, 16)); p++) add(hs, &ns, a + (p - m));
            for (p = m; (p = memmem(p, m + len - p, s1, 16)); p++) name_done = 1;
            munmap(m, len);
        }
    }
    printf("code: %d to fix, already fixed %d\nname: %d to fix, already fixed %d\nfree: %d to fix, already fixed %d\n",
           nc, code_done, ns, name_done, nm, free_done);
    if (!dop) return 0;
    if (nc > 1 || (nc == 0 && !code_done)) { printf("code location not unique/not found, abort\n"); return 2; }
    if (nm > 1 || (nm == 0 && !free_done)) { printf("free location not unique/not found, abort\n"); return 6; }

    int i;
    for (i = 0; i < nc; i++) {
        unsigned long pa = hc[i] + PATCH_OFF, pg = pa & ~0xfffUL;
        unsigned char *m = mmap(0, 0x1000, PROT_READ | PROT_WRITE, MAP_SHARED, fd, pg);
        if (m == MAP_FAILED) { perror("mmap"); return 3; }
        if (m[pa - pg] != 0xd4 || m[pa - pg + 1] != 0xf8) { printf("unexpected code bytes, abort\n"); return 4; }
        m[pa - pg] = 0xc4;
        msync(m, 0x1000, MS_SYNC);
        munmap(m, 0x1000);
        printf("code fixed at %lx\n", pa);
    }
    for (i = 0; i < nm; i++) {
        /* in-use chunk: branch to the existing "return error" exit instead of the BUG path */
        unsigned long pa = hm[i] + S_FIX, pg = pa & ~0xfffUL;
        unsigned char *m = mmap(0, 0x1000, PROT_READ | PROT_WRITE, MAP_SHARED, fd, pg);
        if (m == MAP_FAILED) { perror("mmap"); return 3; }
        if (m[pa - pg] != SA[S_FIX] || m[pa - pg + 1] != SA[S_FIX + 1]) { printf("unexpected free bytes, abort\n"); return 4; }
        m[pa - pg] = 0x1c; m[pa - pg + 1] = 0xe0;
        msync(m, 0x1000, MS_SYNC);
        munmap(m, 0x1000);
        printf("free fixed at %lx\n", pa);
    }
    for (i = 0; i < ns; i++) {
        unsigned long pg = hs[i] & ~0xfffUL, off = hs[i] - pg;
        unsigned char *m = mmap(0, 0x2000, PROT_READ | PROT_WRITE, MAP_SHARED, fd, pg);
        if (m == MAP_FAILED) { perror("mmap"); return 3; }
        if (!memcmp(m + off, s0, 16)) { memcpy(m + off, s1, 15); msync(m, 0x2000, MS_SYNC); printf("name fixed at %lx\n", hs[i]); }
        munmap(m, 0x2000);
    }
    if (ns == 0 && !name_done) { printf("ring name not found\n"); return 5; }
    return 0;
}
