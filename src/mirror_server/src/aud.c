/*
 * aud.c - capture of the Miyoo Mini Plus audio output at mi_ao level.
 *
 * Every app ends up in the kernel mi_ao driver (directly through libmi_ao, through the
 * audioserver "audiofix", or through mi_alsa). mhal copies each period into the
 * hardware playback DMA ring and only then the codec applies the volume, so the
 * ring holds the samples exactly as the app produced them (verified verbatim against
 * the app's own buffer). This module reads that ring:
 *
 *   - ring address/size: BACH bank 0x1502, DMA1 reader registers 0x41/0x42/0x43
 *     (HalAudDmaSetPhyAddr: addr bits 3..14 in 0x41, bits 15..29 in 0x42, size/8 in 0x43),
 *     MIU address + 0x20000000 = CPU physical address;
 *   - write position: mhal's runtime struct used by DrvAudWritePcm
 *     (+0x14 dma id, +0x1c ring MIU addr, +0x20 ring bytes, +0x24 ring frames,
 *      +0x2c write position in frames, +0x30 spinlock magic 0x55aa5aa5). It is kmalloc'd,
 *     so it is found by scanning RAM for the (MIU addr, size) pair and validated often.
 *
 * Nothing is written to the hardware; the only side effect is silencing the console
 * speaker while somebody listens to the stream. MI_AO mute cannot be used for that: it
 * zeroes the samples before they reach the DMA ring (verified), so the stream would be
 * silent too. The output volume is applied after the ring, so the console is silenced by
 * setting it to the minimum (-60 dB, same ioctl keymon uses) and restored afterwards.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include "aud.h"

#define RIU_PAGE      0x1F2A0000UL        /* page holding bank 0x1502 */
#define BANK_OFF      0x400               /* 0x1502 * 0x200 - page */
#define MIU_TO_PHYS   0x20000000UL
#define SPIN_MAGIC    0x55aa5aa5U
#define MI_AO_SETVOLUME 0x4008690b
#define MI_AO_GETVOLUME 0xc008690c
#define VOL_SILENT    (-60)

struct aud g_aud = { .mx = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER };

static volatile int *g_run_flag;
static int fd_sync = -1;
static volatile uint32_t *riu;          /* bank 0x1502, 16-bit regs at 4-byte stride */
static volatile uint32_t *st;           /* mhal runtime struct (uncached view) */
static void *st_map;
static unsigned long st_pa;
static volatile uint8_t *ring;
static unsigned long ring_pa, ring_len;
static int silenced, vol_before;

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

/* ---- console speaker volume (same ioctls as keymon) ---- */
static int ao_vol(int set, int val, int *out)
{
    int fd = open("/dev/mi_ao", O_RDWR), r;
    if (fd < 0) return -1;
    int b2[2] = { 0, val };
    uint64_t b1[2] = { sizeof b2, (uintptr_t)b2 };
    r = ioctl(fd, set ? MI_AO_SETVOLUME : MI_AO_GETVOLUME, b1);
    close(fd);
    if (!r && out) *out = b2[1];
    return r;
}

/* The console volume to give back when nobody listens any more. It is kept in a file
   so that a service restart while silenced does not take -60 dB for the user's volume.
   Last resort: the level keymon saved (dB = level * 3 - 60, as keymon computes it). */
#define VOL_FILE "/tmp/mjpgd_vol"
static void save_vol(int v)
{
    FILE *f = fopen(VOL_FILE, "w");
    if (f) { fprintf(f, "%d\n", v); fclose(f); }
}

static int user_vol(void)
{
    FILE *f = fopen(VOL_FILE, "r");
    int v, lvl = -1;
    if (f) {
        int ok = fscanf(f, "%d", &v) == 1;
        fclose(f);
        if (ok && v > VOL_SILENT && v <= 30) return v;
    }
    if ((f = fopen("/appconfigs/system.json", "r"))) {
        char l[256], *p;
        while (fgets(l, sizeof l, f))
            if ((p = strstr(l, "\"vol\"")) && (p = strchr(p, ':'))) { lvl = atoi(p + 1); break; }
        fclose(f);
    }
    if (lvl >= 0 && lvl <= 30) return lvl * 3 - 60;
    return -24;
}

static void silence_update(int want)
{
    int v;
    if (want) {
        if (ao_vol(0, 0, &v)) return;
        if (v != VOL_SILENT) { vol_before = v; save_vol(v); }   /* user's volume (or changed with the keys) */
        else if (!silenced) vol_before = user_vol();
        if (!silenced) fprintf(stderr, "audio: silencing console (volume was %d, will restore %d)\n", v, vol_before);
        silenced = 1;
        if (v != VOL_SILENT) ao_vol(1, VOL_SILENT, 0);
    } else if (silenced) {
        int r = ao_vol(1, vol_before, 0), now = 0;
        ao_vol(0, 0, &now);
        fprintf(stderr, "audio: restoring console volume %d (ioctl %d, now %d)\n", vol_before, r, now);
        unlink(VOL_FILE);
        silenced = 0;
    }
}

/* ---- ring / struct discovery ---- */
/* Playback DMA ring of DMA `id` (HalAudDmaSetPhyAddr: DMA 1 at regs 0x41-0x43, DMA 0
   at 0x49-0x4b; address bits 3..14 and 15..29, size / 8) */
static int read_ring_regs_id(int id, unsigned long *miu, unsigned long *len)
{
    int b = id ? 0x41 : 0x49;
    uint32_t lo = riu[b] & 0xffff, hi = riu[b + 1] & 0xffff, sz = riu[b + 2] & 0xffff;
    g_aud.regs[id][0] = lo; g_aud.regs[id][1] = hi; g_aud.regs[id][2] = sz;
    *miu = ((unsigned long)(hi & 0x7fff) << 15) | ((unsigned long)(lo & 0xfff) << 3);
    *len = (unsigned long)sz << 3;
    return *len >= 0x1000 && *len <= 0x80000 && *miu;
}

static int cur_dma = 1;
static int read_ring_regs(unsigned long *miu, unsigned long *len)
{
    return read_ring_regs_id(cur_dma, miu, len);
}

static int struct_ok(volatile uint32_t *s, unsigned long miu, unsigned long len)
{
    return s[0x14 / 4] == (unsigned)cur_dma && s[0x1c / 4] == miu && s[0x20 / 4] == len && s[0x24 / 4] &&
           len % s[0x24 / 4] == 0 && s[0x2c / 4] < s[0x24 / 4] && s[0x30 / 4] == SPIN_MAGIC;
}

static void unmap_struct(void)
{
    if (st_map) munmap(st_map, 0x2000);
    st_map = 0; st = 0; st_pa = 0;
}

static int map_struct(unsigned long pa, unsigned long miu, unsigned long len)
{
    unmap_struct();
    void *m = mmap(0, 0x2000, PROT_READ, MAP_SHARED, fd_sync, pa & ~0xfffUL);
    if (m == MAP_FAILED) return 0;
    volatile uint32_t *s = (volatile uint32_t *)((char *)m + (pa & 0xfff));
    if (!struct_ok(s, miu, len)) { munmap(m, 0x2000); return 0; }
    st_map = m; st = s; st_pa = pa;
    return 1;
}

/* All structs that look right, live or not: when an app closes the audio device and
   another opens it (standalone emulators kill the audiofix audioserver), mhal allocates
   a new struct and the freed old one still holds the same values. The live one is the
   one whose write position moves. */
#define MAXC 16
static int scan_candidates(unsigned long miu, unsigned long len, unsigned long *out)
{
    static const unsigned long rg[][2] = { { 0x20000000, 0x26700000 }, { 0x27c00000, 0x27f00000 } };
    int fd = open("/dev/mem", O_RDONLY), r, n = 0;      /* cached view, for speed */
    unsigned long a, CH = 0x100000;
    if (fd < 0) return 0;
    for (r = 0; r < 2 && *g_run_flag; r++)
        for (a = rg[r][0]; a < rg[r][1] && *g_run_flag; a += CH) {
            uint32_t *m = mmap(0, CH, PROT_READ, MAP_SHARED, fd, a);
            unsigned i;
            if (m == MAP_FAILED) continue;
            for (i = 8; i + 8 < CH / 4 && n < MAXC; i++)
                if (m[i] == miu && m[i + 1] == len && m[i - 2] == (unsigned)cur_dma && m[i + 5] == SPIN_MAGIC)
                    out[n++] = a + i * 4 - 0x1c;
            munmap(m, CH);
        }
    close(fd);
    return n;
}

/* map the candidate whose write position advances within ~80 ms */
static unsigned long pick_live(unsigned long *c, int n, unsigned long miu, unsigned long len)
{
    unsigned pos[MAXC];
    int i, k;
    for (k = 0; k < 2; k++) {
        for (i = 0; i < n; i++) pos[i] = map_struct(c[i], miu, len) ? st[0x2c / 4] : ~0u;
        usleep(80000);
        for (i = 0; i < n; i++)
            if (pos[i] != ~0u && map_struct(c[i], miu, len) && st[0x2c / 4] != pos[i]) return c[i];
    }
    unmap_struct();
    return 0;
}

static int attach_dma(void);
static int attach(void)
{
    /* DMA 1 is the playback DMA on the Plus; try DMA 0 as well (other boards) */
    unsigned long miu, len;
    int ids[2] = { 1, 0 }, k;
    for (k = 0; k < 2; k++) {
        cur_dma = ids[k];
        if (read_ring_regs(&miu, &len) && attach_dma()) { g_aud.dma = cur_dma; return 1; }
    }
    cur_dma = 1;
    g_aud.dma = -1;
    return 0;
}

static int attach_dma(void)
{
    unsigned long miu, len, pa = 0, c[MAXC];
    int n = 0;
    FILE *f;
    if (!read_ring_regs(&miu, &len)) return 0;
    /* address found earlier in this boot */
    if ((f = fopen("/tmp/mjpgd_aud", "r"))) {
        if (fscanf(f, "%lx", &c[0]) == 1) n = 1;
        fclose(f);
        if (n) pa = pick_live(c, 1, miu, len);
    }
    if (!pa) {
        double t0 = now_ms();
        /* the scan reads ~100 MB: do it at the lowest priority so the game does not
           run short of CPU meanwhile */
        setpriority(PRIO_PROCESS, syscall(SYS_gettid), 19);
        n = scan_candidates(miu, len, c);
        g_aud.cands = n;
        setpriority(PRIO_PROCESS, syscall(SYS_gettid), 0);
        pa = n ? pick_live(c, n, miu, len) : 0;
        fprintf(stderr, "audio: DMA %d ring %lx+%lx, scan %.0f ms, %d candidate(s), %s\n", cur_dma, miu, len,
                now_ms() - t0, n, pa ? "live one found" : "none playing");
        if (!pa) return 0;
        if ((f = fopen("/tmp/mjpgd_aud", "w"))) { fprintf(f, "%lx\n", pa); fclose(f); }
    }
    if (ring && (ring_pa != miu + MIU_TO_PHYS || ring_len != len)) { munmap((void *)ring, ring_len); ring = 0; }
    if (!ring) {
        void *m = mmap(0, len, PROT_READ, MAP_SHARED, fd_sync, miu + MIU_TO_PHYS);
        if (m == MAP_FAILED) { unmap_struct(); return 0; }
        ring = m; ring_pa = miu + MIU_TO_PHYS; ring_len = len;
    }
    g_aud.ring_pa = ring_pa; g_aud.ring_len = ring_len; g_aud.st_pa = st_pa;
    return 1;
}

/* sample rate and channel count as mi_ao reports them */
static void read_format(void)
{
    FILE *f = fopen("/proc/mi_modules/mi_ao/mi_ao0", "r");
    char l[256], mode[32];
    int next = 0, rate;
    if (!f) return;
    while (fgets(l, sizeof l, f)) {
        if (next) {
            if (sscanf(l, "%*s %d %*s %31s", &rate, mode) == 2 && rate >= 8000 && rate <= 96000) {
                g_aud.rate = rate;
                g_aud.ch = strstr(mode, "mono") ? 1 : 2;
            }
            break;
        }
        if (strstr(l, "SampR") && strstr(l, "SondMod")) next = 1;
    }
    fclose(f);
}

static void push(const uint8_t *p, unsigned n)
{
    pthread_mutex_lock(&g_aud.mx);
    while (n) {
        unsigned o = (unsigned)(g_aud.wr % AUD_Q), k = AUD_Q - o;
        if (k > n) k = n;
        memcpy(g_aud.q + o, p, k);
        g_aud.wr += k; p += k; n -= k;
    }
    pthread_cond_broadcast(&g_aud.cv);
    pthread_mutex_unlock(&g_aud.mx);
}

static void *aud_thread(void *arg)
{
    (void)arg;
    int fd = open("/dev/mem", O_RDONLY | O_SYNC);
    void *rm = fd < 0 ? MAP_FAILED : mmap(0, 0x1000, PROT_READ, MAP_SHARED, fd, RIU_PAGE);
    if (rm == MAP_FAILED) { fprintf(stderr, "audio: no /dev/mem\n"); return 0; }
    fd_sync = fd;
    /* the rest of mjpgd runs at the lowest priority so the game keeps its CPU; this
       thread is tiny and must read the ring on time, so it gets normal priority back */
    setpriority(PRIO_PROCESS, syscall(SYS_gettid), 0);
    riu = (volatile uint32_t *)((char *)rm + BANK_OFF);
    static uint8_t tmp[0x80000];
    unsigned prev = 0, seen = 0;
    int have = 0;
    double t_mute = 0, t_retry = 0, t_moved = 0, backoff = 1000;
    int was_listening = 0;

    while (*g_run_flag) {
        usleep(10000);
        double t = now_ms();
        int listening = g_aud.clients > 0;
        /* each ioctl on /dev/mi_ao takes the same driver lock the game's audio needs, so
           only check the volume every 3 s (and at once when a listener comes or goes) */
        if (listening != was_listening || t - t_mute > 3000) {
            silence_update(listening); t_mute = t; was_listening = listening;
        }
        if (!listening) { have = 0; continue; }

        unsigned long miu, len;
        /* a struct that stops moving may have been freed (device reopened by another app) */
        int stale = st && t - t_moved > 1500;
        if (!st || stale || !read_ring_regs(&miu, &len) || !struct_ok(st, miu, len)) {
            have = 0;
            g_aud.attached = 0;
            if (t - t_retry < backoff) continue;
            t_retry = t;
            if (!attach()) {
                /* nothing is playing (app paused or no audio): look again, less often */
                backoff = backoff < 4000 ? backoff * 2 : 4000;
                continue;
            }
            backoff = 1000;
            read_format();          /* the format only changes when the device is reopened */
            t_moved = now_ms();
            g_aud.attached = 1;
            fprintf(stderr, "audio: attached at %lx, %d Hz, %d ch\n", st_pa, g_aud.rate, g_aud.ch);
        }

        unsigned frames = st[0x24 / 4], bpf = ring_len / frames, wp = st[0x2c / 4];
        if (wp != seen || !have) t_moved = t;
        if (!have) { prev = seen = wp; have = 1; continue; }
        /* copy up to the position seen on the previous tick, so the period behind it is
           certainly complete */
        unsigned upto = seen;
        seen = wp;
        unsigned d = (upto + frames - prev) % frames;
        if (!d) continue;
        if (d > frames / 2) {
            /* position went back: the DMA ran dry and mhal restarted it from the start
               of the ring (the app could not keep up), the new data is at 0..upto */
            g_aud.restarts++;
            if (upto < prev && upto < frames / 2) { prev = 0; d = upto; }
            else { prev = upto; continue; }                  /* lost track: resync */
            if (!d) continue;
        }
        unsigned n = 0, p = prev;
        while (d) {
            unsigned k = frames - p;
            if (k > d) k = d;
            memcpy(tmp + n, (const void *)(ring + (size_t)p * bpf), (size_t)k * bpf);
            n += k * bpf; d -= k; p = (p + k) % frames;
        }
        prev = upto;
        g_aud.bpf = bpf;
        push(tmp, n);
    }
    silence_update(0);
    return 0;
}

void aud_start(volatile int *run_flag)
{
    pthread_t th;
    g_run_flag = run_flag;
    g_aud.rate = 44100;
    g_aud.ch = 2;
    g_aud.bpf = 4;
    g_aud.enabled = 1;
    g_aud.dma = -1;
    pthread_create(&th, 0, aud_thread, 0);
    pthread_detach(th);
}

/* text for /diag */
int aud_diag(char *b, int n)
{
    int k, o = 0;
    o += snprintf(b + o, n - o, "audio dma %d ring %lx+%lx struct %lx candidates %d attached %d rate %d ch %d\n",
                  g_aud.dma, g_aud.ring_pa, g_aud.ring_len, g_aud.st_pa, g_aud.cands, g_aud.attached, g_aud.rate, g_aud.ch);
    if (riu)
        for (k = 0; k < 2; k++) {
            unsigned long miu, len;
            int ok = read_ring_regs_id(k, &miu, &len);
            o += snprintf(b + o, n - o, "dma%d regs %04x %04x %04x -> miu %lx len %lx %s\n", k,
                          g_aud.regs[k][0], g_aud.regs[k][1], g_aud.regs[k][2], miu, len, ok ? "(valid)" : "");
        }
    if (st)
        o += snprintf(b + o, n - o, "struct id %u frames %u pos %u magic %08x\n",
                      st[0x14 / 4], st[0x24 / 4], st[0x2c / 4], st[0x30 / 4]);
    return o;
}

void aud_stop(void)
{
    /* the thread restores the volume when the run flag drops; make sure even if it is
       stuck in a scan */
    if (silenced) { ao_vol(1, vol_before, 0); unlink(VOL_FILE); }
    silenced = 0;
}
