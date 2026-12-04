/*
 * mjpgd - Miyoo Mini Plus screen mirror test.
 * Captures /dev/fb0, encodes with the hardware JPEG encoder (MI_VENC) and
 * serves it as MJPEG over HTTP so any browser can show it.
 *
 *   mjpgd [port] [fps] [quality] [rotate180]
 *
 * NOTE: the mi_venc reject_cmdq fix must already be applied (see start.sh),
 * otherwise the first encoded frame freezes the console.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <errno.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <sys/file.h>
#include <sys/time.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <linux/sockios.h>
#include <linux/fb.h>
#include <arm_neon.h>
#include "mi_sys.h"
#include "mi_venc.h"
#include "mi_gfx.h"
#include "aud.h"

#define MAXJPG (512 * 1024)

static volatile int g_run = 1;
static int g_fps = 30, g_q = 60, g_rot = 1, g_port = 8080, g_gfx = 1, g_audio = 1;
static volatile int g_fps_eff = 30;     /* current frame rate, lowered while the game is short of CPU */
/* Priority of the video threads (capture + senders). 19 by default, 0 while the game's
   audio is being watched (restarts are the alarm) and it stays quiet; see capture_thread.
   The audio cuts were not a CPU share problem: the video path (GFX, encoder, DMA, wifi)
   competes with the game for memory. RetroArch keeps the CPU at 1200 MHz or more while
   /tmp/mirror exists (start.sh / stop.sh) (measured, Golden Sun TLA gpSP: 800 MHz nice 19 ->
   41 cuts / 36 s, latency 36/74 ms; 1200 MHz nice 0 -> 4-10 cuts, 26/31 ms). Standalone
   emulators: nice 0 gave 60 fps instead of 45 with no restart. MJPGD_NICE fixes it (tests). */
static volatile int g_nice = 19;
static int g_nice_fixed = -1;
static int g_gfx_err;

/* latest encoded frame, shared with the HTTP threads */
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static unsigned char g_jpg[MAXJPG];
static int g_len;
static unsigned g_seq;
static double g_tcap;      /* when the latest frame was captured (now_ms), for the page's latency meter */
static int g_clients;

/* stream clients, so the web page can ask whether its own stream is still being fed */
#define MAXCL 16
static struct {
    unsigned id, sent;
    unsigned skip_q, skip_r;  /* frames left out: socket still full / client asked for fewer fps */
    int outq;                 /* bytes still queued in the socket at the last frame */
    volatile int fps;         /* frame rate asked for by the page (0 = all frames) */
} g_cl[MAXCL];
static int g_err_buf, g_err_enc;

/* stats */
static double g_conv_ms, g_enc_ms, g_real_fps;
static int g_w, g_h;

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

/* nice is per thread on Linux: each video thread follows g_nice itself */
static void follow_nice(int *mine)
{
    int n = g_nice;
    if (*mine != n) { setpriority(PRIO_PROCESS, syscall(SYS_gettid), n); *mine = n; }
}

static void on_sig(int s) { (void)s; g_run = 0; }

/* ARGB8888 (B,G,R,A in memory) -> YUYV, optional 180 degree rotation */
static void conv(const uint8_t *src, int sstride, uint8_t *dst, int dstride, int w, int h, int rot)
{
    int x, y;
    for (y = 0; y < h; y++) {
        const uint8_t *s = src + (rot ? (h - 1 - y) : y) * sstride;
        uint8_t *d = dst + y * dstride;
        if (rot) s += (w - 1) * 4;
        for (x = 0; x < w; x += 2) {
            int b0 = s[0], g0 = s[1], r0 = s[2];
            const uint8_t *s1 = rot ? s - 4 : s + 4;
            int b1 = s1[0], g1 = s1[1], r1 = s1[2];
            int rr = r0 + r1, gg = g0 + g1, bb = b0 + b1;
            d[0] = (77 * r0 + 150 * g0 + 29 * b0) >> 8;
            d[1] = ((-43 * rr - 85 * gg + 128 * bb) >> 9) + 128;
            d[2] = (77 * r1 + 150 * g1 + 29 * b1) >> 8;
            d[3] = ((128 * rr - 107 * gg - 21 * bb) >> 9) + 128;
            d += 4;
            s = rot ? s - 8 : s + 8;
        }
    }
}

static int g_retries;
static double g_swap_ms;

/* visible framebuffer line (y offset of the shown page), or -1 */
static int read_pan(int fd)
{
    char pb[32];
    int n, x, y;
    if (fd < 0) return -1;
    n = pread(fd, pb, sizeof pb - 1, 0);
    if (n <= 0) return -1;
    pb[n] = 0;
    return sscanf(pb, "%d,%d", &x, &y) == 2 ? y : -1;
}

/* Fix up the GFX output in place, one pass over the frame:
   - with a correctly declared ARGB8888 source the GFX engine writes Y V Y U, but the
     JPEG encoder only accepts Y U Y V: swap the two chroma bytes of every pixel pair;
   - the GFX engine produces limited range (Y 16..235, C 16..240) while JPEG decoders
     take full range, which looks washed out: expand it. */
static inline uint8x16_t yfull(uint8x16_t y)
{
    uint8x16_t d = vqsubq_u8(y, vdupq_n_u8(16));
    uint16x8_t lo = vmull_u8(vget_low_u8(d), vdup_n_u8(149));   /* 255/219 = 149/128 */
    uint16x8_t hi = vmull_u8(vget_high_u8(d), vdup_n_u8(149));
    return vcombine_u8(vqrshrn_n_u16(lo, 7), vqrshrn_n_u16(hi, 7));
}

static inline uint8x16_t cfull(uint8x16_t c)
{
    int16x8_t lo = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(vget_low_u8(c))), vdupq_n_s16(128));
    int16x8_t hi = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(vget_high_u8(c))), vdupq_n_s16(128));
    lo = vaddq_s16(vrshrq_n_s16(vmulq_n_s16(lo, 146), 7), vdupq_n_s16(128));   /* 255/224 = 146/128 */
    hi = vaddq_s16(vrshrq_n_s16(vmulq_n_s16(hi, 146), 7), vdupq_n_s16(128));
    return vcombine_u8(vqmovun_s16(lo), vqmovun_s16(hi));
}

static inline int ys(int y) { y = ((y - 16) * 149 + 64) >> 7; return y < 0 ? 0 : y > 255 ? 255 : y; }
static inline int cs(int c) { c = (((c - 128) * 146 + 64) >> 7) + 128; return c < 0 ? 0 : c > 255 ? 255 : c; }

static void fix_yuv(uint8_t *p, int stride, int w, int h)
{
    int y, x;
    for (y = 0; y < h; y++) {
        uint8_t *q = p + (size_t)y * stride;
        for (x = 0; x + 32 <= w; x += 32, q += 64) {
            uint8x16x4_t v = vld4q_u8(q), o;
            o.val[0] = yfull(v.val[0]);
            o.val[1] = cfull(v.val[3]);
            o.val[2] = yfull(v.val[2]);
            o.val[3] = cfull(v.val[1]);
            vst4q_u8(q, o);
        }
        for (; x + 2 <= w; x += 2, q += 4) {
            int u = q[3], v = q[1];
            q[0] = ys(q[0]); q[2] = ys(q[2]); q[1] = cs(u); q[3] = cs(v);
        }
    }
}

static void dump_file(const char *path, const void *p, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(p, 1, n, f); fclose(f); }
}

/* Framebuffer geometry. /dev/fb0 is only opened for the two ioctls: the Miyoo
   SDL/RetroArch video init reconfigures the framebuffer and stalls for a long time while
   another process holds it open. */
static int fb_geometry(struct fb_var_screeninfo *vi, struct fb_fix_screeninfo *fi)
{
    int fb = open("/dev/fb0", O_RDONLY), r = -1;
    if (fb < 0) return -1;
    if (!ioctl(fb, FBIOGET_VSCREENINFO, vi) && !ioctl(fb, FBIOGET_FSCREENINFO, fi)) r = 0;
    close(fb);
    return r;
}

/* cheap change detector from sysfs: apps that switch resolution (RetroArch at 752x560 on
   the Flip and the V4) change the virtual size and the stride */
static void fb_signature(char *sig, int n)
{
    static const char *f[] = { "virtual_size", "stride", "bits_per_pixel" };
    int k, o = 0;
    for (k = 0; k < 3; k++) {
        char p[64], b[32];
        snprintf(p, sizeof p, "/sys/class/graphics/fb0/%s", f[k]);
        int fd = open(p, O_RDONLY), m = fd < 0 ? 0 : read(fd, b, sizeof b - 1);
        if (fd >= 0) close(fd);
        if (m < 0) m = 0;
        b[m] = 0;
        o += snprintf(sig + o, n - o, "%s;", b);
    }
}

static void enc_close(void)
{
    MI_VENC_StopRecvPic(0);
    MI_VENC_DestroyChn(0);
}

static int enc_open(int w, int h, MI_U32 *dev)
{
    MI_VENC_ChnAttr_t a;
    memset(&a, 0, sizeof a);
    a.stVeAttr.eType = E_MI_VENC_MODTYPE_JPEGE;
    a.stVeAttr.stAttrJpeg.u32MaxPicWidth = w;
    a.stVeAttr.stAttrJpeg.u32MaxPicHeight = h;
    a.stVeAttr.stAttrJpeg.u32PicWidth = w;
    a.stVeAttr.stAttrJpeg.u32PicHeight = h;
    a.stVeAttr.stAttrJpeg.bByFrame = 1;
    a.stRcAttr.eRcMode = E_MI_VENC_RC_MODE_MJPEGFIXQP;
    a.stRcAttr.stAttrMjpegFixQp.u32SrcFrmRateNum = g_fps;
    a.stRcAttr.stAttrMjpegFixQp.u32SrcFrmRateDen = 1;
    a.stRcAttr.stAttrMjpegFixQp.u32Qfactor = g_q;
    MI_S32 r = MI_VENC_CreateChn(0, &a);
    if (r) { fprintf(stderr, "CreateChn %dx%d: %x\n", w, h, r); return -1; }
    MI_VENC_GetChnDevid(0, dev);
    MI_VENC_SetMaxStreamCnt(0, 2);
    r = MI_VENC_StartRecvPic(0);
    if (r) { fprintf(stderr, "StartRecvPic %x\n", r); MI_VENC_DestroyChn(0); return -1; }
    return 0;
}

static int g_bpp, g_line;

static void *capture_thread(void *arg)
{
    (void)arg;
    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    char sig[96] = "", sig2[96];
    int fb = -1;
    if (fb_geometry(&vi, &fi)) { perror("fb0"); g_run = 0; return 0; }
    fb_signature(sig, sizeof sig);
    int w = vi.xres & ~15, h = vi.yres & ~7;
    int panfd = open("/sys/class/graphics/fb0/pan", O_RDONLY);
    uint8_t *fbm = 0, *snap = 0;
    int done;
    g_w = w; g_h = h; g_bpp = vi.bits_per_pixel; g_line = fi.line_length;

    MI_U32 dev = 0;
    if (enc_open(w, h, &dev)) { g_run = 0; return 0; }
    MI_SYS_ChnPort_t port = { E_MI_MODULE_ID_VENC, dev, 0, 0 };
    fprintf(stderr, "capture %dx%d (%d bpp, line %d), %d fps, q%d, rot %d\n", w, h, vi.bits_per_pixel,
            fi.line_length, g_fps, g_q, g_rot);
    double t_geo = now_ms();

    double period = 1000.0 / g_fps, next = now_ms(), t_fps = now_ms(), t_lim = now_ms(), t_ok = now_ms();
    int n_fps = 0, ceil_fps = g_fps, hist[4] = { 0, 0, 0, 0 };
    unsigned hpos = 0;
    unsigned seen_restarts = g_aud.restarts;
    int my_nice = -1, quiet = 0;
    double t_boost_ok = 0, backoff = 60000;
    g_fps_eff = g_fps;
    while (g_run) {
        double t = now_ms();
        follow_nice(&my_nice);
        /* The game comes first. When its audio runs dry (DMA restarts) clearly more
           often than a heavy game does on its own (some already stutter alone, about
           one restart every 3 s), the video is taking too much CPU/wifi: halve the frame
           rate, never below 30 (or the chosen rate), and do not go back above the rate
           that caused trouble; retry 5 fps more after 30 s without trouble. */
        if (t - t_lim > 1000) {
            unsigned r = g_aud.restarts;
            hist[hpos++ % 4] = r - seen_restarts;           /* restarts per second, last 4 s */
            seen_restarts = r;
            int recent = hist[0] + hist[1] + hist[2] + hist[3];
            int floor_fps = g_fps < 30 ? g_fps : 30, unboost = 0;
            if (g_nice_fixed < 0) {
                quiet = hist[(hpos - 1) % 4] ? 0 : quiet + 1;     /* seconds without a restart */
                if (g_nice == 0 && (!g_audio || !g_aud.attached || recent >= 2)) {
                    /* back to the background at once; if the game itself complained,
                       wait longer before trying again (1, 2, 4, 8 min) */
                    g_nice = 19;
                    if (recent >= 2) {
                        t_boost_ok = t + backoff;
                        if (backoff < 480000) backoff *= 2;
                        memset(hist, 0, sizeof hist);
                        unboost = 1;                      /* that was the fix: keep the fps */
                    }
                    fprintf(stderr, "priority: background (%s)\n", recent >= 2 ? "game audio ran dry" : "no audio");
                } else if (g_nice != 0 && g_audio && g_aud.attached && quiet >= 5 && t >= t_boost_ok) {
                    g_nice = 0;
                    fprintf(stderr, "priority: normal (game audio quiet)\n");
                }
                follow_nice(&my_nice);
            }
            if (unboost) {
                /* nothing else this second */
            } else if (recent >= 3 && g_fps_eff > floor_fps) {
                ceil_fps = g_fps_eff - 5 < floor_fps ? floor_fps : g_fps_eff - 5;
                g_fps_eff = g_fps_eff / 2 < floor_fps ? floor_fps : g_fps_eff / 2;
                memset(hist, 0, sizeof hist);
                t_ok = t;
            } else if (recent < 3) {
                if (t - t_ok > 30000 && ceil_fps < g_fps) { ceil_fps += 5; t_ok = t; }
                if (ceil_fps > g_fps) ceil_fps = g_fps;
                if (g_fps_eff < ceil_fps) g_fps_eff = g_fps_eff + 5 > ceil_fps ? ceil_fps : g_fps_eff + 5;
            }
            t_lim = t;
            period = 1000.0 / g_fps_eff;
        }
        if (t < next) { usleep((useconds_t)((next - t) * 1000)); continue; }
        next += period;
        if (next < t - 200) next = t;
        if (!g_clients) { usleep(50000); next = now_ms(); continue; }

        /* the running app may have changed the screen mode: follow it */
        if (t - t_geo > 500) {
            t_geo = t;
            fb_signature(sig2, sizeof sig2);
            if (strcmp(sig, sig2)) {
                struct fb_var_screeninfo nv;
                struct fb_fix_screeninfo nf;
                strcpy(sig, sig2);
                if (!fb_geometry(&nv, &nf)) {
                    int nw = nv.xres & ~15, nh = nv.yres & ~7;
                    fprintf(stderr, "screen now %dx%d (%d bpp, line %d)\n", nv.xres, nv.yres, nv.bits_per_pixel, nf.line_length);
                    if (fbm) { munmap(fbm, fi.smem_len); fbm = 0; free(snap); snap = 0; if (fb >= 0) close(fb); fb = -1; }
                    if (nw != w || nh != h) {
                        enc_close();
                        if (enc_open(nw, nh, &dev)) { g_run = 0; break; }
                        port.u32DevId = dev;
                        w = nw; h = nh;
                    }
                    vi = nv; fi = nf;
                    g_w = w; g_h = h; g_bpp = vi.bits_per_pixel; g_line = fi.line_length;
                }
            }
        }
        if (vi.bits_per_pixel != 32) { usleep(100000); continue; }   /* only ARGB8888 screens */

        MI_SYS_BufConf_t c;
        MI_SYS_BufInfo_t b;
        MI_SYS_BUF_HANDLE hnd;
        memset(&c, 0, sizeof c);
        memset(&b, 0, sizeof b);
        c.eBufType = E_MI_SYS_BUFDATA_FRAME;
        c.stFrameCfg.u16Width = w;
        c.stFrameCfg.u16Height = h;
        c.stFrameCfg.eFrameScanMode = E_MI_SYS_FRAME_SCAN_MODE_PROGRESSIVE;
        c.stFrameCfg.eFormat = E_MI_SYS_PIXEL_FRAME_YUV422_YUYV;
        if (MI_SYS_ChnInputPortGetBuf(&port, &c, &b, &hnd, 100)) { g_err_buf++; continue; }

        /* Games page-flip and start drawing into the page that was just shown straight
           after the flip. A copy that overlaps a flip mixes two frames (a diagonal seam,
           because the copy is rotated), so the shown page is checked again after the
           copy and the copy is redone from the new page when it changed. */
        int pg = read_pan(panfd), tries;
        if (pg >= 0) vi.yoffset = pg;
        /* diagnostics: touch /tmp/mjpgd.dump to save one frame at every stage */
        int dump = !access("/tmp/mjpgd.dump", F_OK);
        uint8_t *dmap = 0;
        int dfd = -1;
        size_t dsz = (size_t)fi.line_length * h;
        if (dump) {
            dfd = open("/dev/fb0", O_RDONLY);
            dmap = dfd < 0 ? MAP_FAILED : mmap(0, fi.smem_len, PROT_READ, MAP_SHARED, dfd, 0);
            if (dmap == MAP_FAILED) dmap = 0;
            if (dmap) dump_file("/tmp/d_raw0.bin", dmap + (size_t)vi.yoffset * fi.line_length, dsz);
        }
        double t0 = now_ms();
        for (tries = 0; tries < 3; tries++) {
        done = 0;
        if (g_gfx) {
            /* hardware colour conversion + rotation straight from the framebuffer */
            MI_GFX_Surface_t ss, ds;
            MI_GFX_Rect_t sr = { 0, 0, w, h }, dr = { 0, 0, w, h };
            MI_GFX_Opt_t o;
            MI_U16 fence = 0;
            unsigned long base = fi.smem_start >= 0x20000000UL ? fi.smem_start - 0x20000000UL : fi.smem_start;
            memset(&o, 0, sizeof o);
            ss.phyAddr = base + (unsigned long)vi.yoffset * fi.line_length;
            ss.eColorFmt = E_MI_GFX_FMT_ARGB8888; /* fb is B,G,R,A in memory */
            ss.u32Width = w; ss.u32Height = h; ss.u32Stride = fi.line_length;
            ds.phyAddr = b.stFrameData.phyAddr[0];
            ds.eColorFmt = E_MI_GFX_FMT_YUV422;
            ds.u32Width = w; ds.u32Height = h; ds.u32Stride = b.stFrameData.u32Stride[0];
            o.stClipRect = dr;
            o.eSrcDfbBldOp = E_MI_GFX_DFB_BLD_ONE;
            o.eDstDfbBldOp = E_MI_GFX_DFB_BLD_ZERO;
            o.eRotate = g_rot ? E_MI_GFX_ROTATE_180 : E_MI_GFX_ROTATE_0;
            MI_S32 gr = MI_GFX_BitBlit(&ss, &sr, &ds, &dr, &o, &fence);
            if (!gr) {
                double ts = now_ms();
                MI_GFX_WaitAllDone(FALSE, fence);
                /* The buffer is mapped cached and both the GFX engine and the encoder use
                   it by DMA: drop any cached lines before reading what the GFX wrote, and
                   write ours back before the encoder reads it. Without this, lines of the
                   previous frame are written back over the new one and get fixed twice
                   (flickering colour bands). */
                MI_U32 ysz = b.stFrameData.u32Stride[0] * h;
                MI_SYS_FlushInvCache(b.stFrameData.pVirAddr[0], ysz);
                fix_yuv(b.stFrameData.pVirAddr[0], b.stFrameData.u32Stride[0], w, h);
                MI_SYS_FlushInvCache(b.stFrameData.pVirAddr[0], ysz);
                g_swap_ms = g_swap_ms * 0.9 + (now_ms() - ts) * 0.1;
                done = 1;
            }
            else { g_gfx_err = gr; g_gfx = 0; fprintf(stderr, "gfx blit failed %x, using software\n", gr); }
        }
        if (!done) {
            if (!fbm) {     /* software fallback only: needs the framebuffer mapped */
                fb = open("/dev/fb0", O_RDONLY);
                fbm = mmap(0, fi.smem_len, PROT_READ, MAP_SHARED, fb, 0);
                snap = malloc(fi.line_length * vi.yres);
                if (fb < 0 || fbm == MAP_FAILED || !snap) { fprintf(stderr, "fb map failed\n"); g_run = 0; break; }
            }
            /* copy first: reading the write-combined fb twice is slow and tears */
            memcpy(snap, fbm + vi.yoffset * fi.line_length, fi.line_length * vi.yres);
            conv(snap, fi.line_length, b.stFrameData.pVirAddr[0], b.stFrameData.u32Stride[0], w, h, g_rot);
            MI_SYS_FlushInvCache(b.stFrameData.pVirAddr[0], b.stFrameData.u32Stride[0] * h);
        }
        /* flipped while copying: the copy may be torn, take the new page again */
        int pe = read_pan(panfd);
        if (pe < 0 || pe == (int)vi.yoffset) break;
        vi.yoffset = pe;
        g_retries++;
        }
        double t1 = now_ms();
        if (dump) {
            if (dmap) dump_file("/tmp/d_raw1.bin", dmap + (size_t)vi.yoffset * fi.line_length, dsz);
            dump_file("/tmp/d_yuv.bin", b.stFrameData.pVirAddr[0], (size_t)b.stFrameData.u32Stride[0] * h);
            FILE *df = fopen("/tmp/d_info.txt", "w");
            if (df) { fprintf(df, "yoff %d line %d ystride %d w %d h %d\n", vi.yoffset, fi.line_length,
                              b.stFrameData.u32Stride[0], w, h); fclose(df); }
            if (dmap) munmap(dmap, fi.smem_len);
            if (dfd >= 0) close(dfd);
        }
        if (MI_SYS_ChnInputPortPutBuf(hnd, &b, 0)) { g_err_buf++; continue; }

        MI_VENC_Stream_t s;
        MI_VENC_Pack_t pk[2];
        memset(&s, 0, sizeof s);
        memset(pk, 0, sizeof pk);
        s.pstPack = pk;
        s.u32PackCount = 1;
        if (MI_VENC_GetStream(0, &s, 200)) { g_err_enc++; continue; }
        double t2 = now_ms();
        if (dump) { dump_file("/tmp/d_out.jpg", pk[0].pu8Addr, pk[0].u32Len); unlink("/tmp/mjpgd.dump"); }
        if (pk[0].u32Len > 0 && pk[0].u32Len <= MAXJPG) {
            pthread_mutex_lock(&g_mx);
            memcpy(g_jpg, pk[0].pu8Addr, pk[0].u32Len);
            g_len = pk[0].u32Len;
            g_tcap = t0;
            g_seq++;
            pthread_cond_broadcast(&g_cv);
            pthread_mutex_unlock(&g_mx);
        }
        MI_VENC_ReleaseStream(0, &s);
        g_conv_ms = g_conv_ms * 0.9 + (t1 - t0) * 0.1;
        g_enc_ms = g_enc_ms * 0.9 + (t2 - t1) * 0.1;
        if (++n_fps >= g_fps) {
            double tn = now_ms();
            g_real_fps = n_fps * 1000.0 / (tn - t_fps);
            t_fps = tn; n_fps = 0;
        }
    }
    MI_VENC_StopRecvPic(0);
    MI_VENC_DestroyChn(0);
    pthread_mutex_lock(&g_mx);
    pthread_cond_broadcast(&g_cv);
    pthread_mutex_unlock(&g_mx);
    return 0;
}

static int sendall(int fd, const void *p, int n)
{
    const char *c = p;
    while (n > 0) {
        int k = send(fd, c, n, MSG_NOSIGNAL);
        if (k <= 0) return -1;
        c += k; n -= k;
    }
    return 0;
}

#include "page.h"

/* wait for a frame newer than *seq; returns length copied into buf or -1 */
static int next_frame(unsigned *seq, unsigned char *buf, double *tcap)
{
    int n = -1;
    struct timespec ts;
    pthread_mutex_lock(&g_mx);
    while (g_run && g_seq == *seq) {
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += 2;
        if (pthread_cond_timedwait(&g_cv, &g_mx, &ts) == ETIMEDOUT) break;
    }
    if (g_run && g_seq != *seq) {
        memcpy(buf, g_jpg, g_len);
        n = g_len;
        *seq = g_seq;
        if (tcap) *tcap = g_tcap;
    }
    pthread_mutex_unlock(&g_mx);
    return n;
}

static void *client_thread(void *arg)
{
    int fd = (int)(intptr_t)arg, one = 1, n;
    char req[1024], hdr[256];
    /* never let a stuck or silent peer hold a thread for ever */
    struct timeval to = { 5, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof to);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof to);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    n = recv(fd, req, sizeof req - 1, 0);
    if (n <= 0) { close(fd); return 0; }
    req[n] = 0;
    if (!strncmp(req, "GET /stream", 11) || !strncmp(req, "GET /snap", 9)) {
        int snap = req[5] == 's' && req[6] == 'n';
        unsigned char *buf = malloc(MAXJPG);
        unsigned seq, id = 0;
        int slot = -1, k;
        const char *q = strstr(req, "?id=");
        const char *eol = strchr(req, '\n');
        if (q && (!eol || q < eol)) id = strtoul(q + 4, 0, 10);
        /* legacy=1: send every frame like the first version (page comparison only) */
        const char *lg = strstr(req, "legacy=1");
        int legacy = lg && (!eol || lg < eol);
        __sync_fetch_and_add(&g_clients, 1);
        pthread_mutex_lock(&g_mx);
        seq = g_seq;
        if (id && !snap)
            for (k = 0; k < MAXCL; k++)
                if (!g_cl[k].id) { memset(&g_cl[k], 0, sizeof g_cl[k]); g_cl[k].id = id; slot = k; break; }
        pthread_mutex_unlock(&g_mx);
        if (snap) {
            n = next_frame(&seq, buf, 0);
            if (n > 0) {
                int h = snprintf(hdr, sizeof hdr, "HTTP/1.0 200 OK\r\nContent-Type: image/jpeg\r\n"
                                 "Content-Length: %d\r\nCache-Control: no-store\r\n\r\n", n);
                if (!sendall(fd, hdr, h)) sendall(fd, buf, n);
            }
        } else {
            static const char H[] = "HTTP/1.0 200 OK\r\nCache-Control: no-store\r\nConnection: close\r\n"
                                    "Content-Type: multipart/x-mixed-replace; boundary=f\r\n\r\n";
            double t_last = 0, tcap = 0, t_sent = now_ms();
            int my_nice = -1;
            if (!sendall(fd, H, sizeof H - 1)) {
                while (g_run) {
                    follow_nice(&my_nice);
                    n = next_frame(&seq, buf, &tcap);
                    if (n < 0) {
                        char c;
                        if (!g_run) break;
                        /* no new frame: at least notice a viewer that has gone away */
                        if (recv(fd, &c, 1, MSG_DONTWAIT | MSG_PEEK) == 0) break;
                        continue;
                    }
                    /* Latency: a viewer that reads slower than we encode (weak TV box, busy
                       wifi) would otherwise let the socket fill with old frames, and the
                       picture ends up seconds behind the console. Only hand a frame to the
                       socket when what is still queued there is less than about one frame;
                       otherwise leave this one out, a newer one comes in a few ms. */
                    int outq = 0;
                    if (ioctl(fd, SIOCOUTQ, &outq)) outq = 0;
                    if (slot >= 0) g_cl[slot].outq = outq;
                    if (!legacy && outq > n + n / 2) {
                        if (slot >= 0) g_cl[slot].skip_q++;
                        /* a viewer that has taken nothing for 10 s while frames keep coming
                           (TV switched off, connection dead without a reset) is let go;
                           we never call send() for it, so the send timeout cannot catch it */
                        if (now_ms() - t_sent > 10000) break;
                        continue;
                    }
                    /* the page may ask for fewer frames when it cannot draw them all */
                    if (slot >= 0 && g_cl[slot].fps > 0) {
                        double t = now_ms();
                        if (t - t_last < 1000.0 / g_cl[slot].fps - 4) { g_cl[slot].skip_r++; continue; }
                        t_last = t;
                    }
                    /* X-T: capture time on the console clock (see /time) */
                    int h = snprintf(hdr, sizeof hdr, "--f\r\nContent-Type: image/jpeg\r\nContent-Length: %d\r\nX-T: %.1f\r\n\r\n",
                                     n, tcap);
                    if (sendall(fd, hdr, h) || sendall(fd, buf, n) || sendall(fd, "\r\n", 2)) break;
                    if (slot >= 0) g_cl[slot].sent++;
                    t_sent = now_ms();
                }
            }
        }
        if (slot >= 0) {
            pthread_mutex_lock(&g_mx);
            g_cl[slot].id = 0;
            pthread_mutex_unlock(&g_mx);
        }
        __sync_fetch_and_sub(&g_clients, 1);
        free(buf);
    } else if (!strncmp(req, "GET /time", 9)) {
        /* console clock in ms (monotonic): the page lines its own clock up with it to
           turn X-T into capture-to-screen latency */
        char body[32];
        int bl = snprintf(body, sizeof body, "%.1f", now_ms());
        int h = snprintf(hdr, sizeof hdr, "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\nContent-Length: %d\r\n"
                         "Cache-Control: no-store\r\n\r\n", bl);
        if (!sendall(fd, hdr, h)) sendall(fd, body, bl);
    } else if (!strncmp(req, "GET /rate?id=", 13)) {
        /* "/rate?id=N&fps=F": frame rate the page of stream N can draw (0 = everything) */
        unsigned id = strtoul(req + 13, 0, 10);
        const char *f = strstr(req, "&fps=");
        int fps = f ? atoi(f + 5) : 0, k;
        if (fps < 0 || fps > 60) fps = 0;
        pthread_mutex_lock(&g_mx);
        for (k = 0; k < MAXCL; k++)
            if (id && g_cl[k].id == id) g_cl[k].fps = fps;
        pthread_mutex_unlock(&g_mx);
        static const char H[] = "HTTP/1.0 204 No Content\r\nCache-Control: no-store\r\n\r\n";
        sendall(fd, H, sizeof H - 1);
    } else if (!strncmp(req, "GET /alive?id=", 14)) {
        /* "<1 if that stream is connected> <frames sent to it>" */
        unsigned id = strtoul(req + 14, 0, 10), sent = 0;
        int k, on = 0;
        char body[48];
        pthread_mutex_lock(&g_mx);
        for (k = 0; k < MAXCL; k++)
            if (id && g_cl[k].id == id) { on = 1; sent = g_cl[k].sent; }
        pthread_mutex_unlock(&g_mx);
        int bl = snprintf(body, sizeof body, "%d %u", on, sent);
        int h = snprintf(hdr, sizeof hdr, "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\nContent-Length: %d\r\n"
                         "Cache-Control: no-store\r\n\r\n", bl);
        if (!sendall(fd, hdr, h)) sendall(fd, body, bl);
    } else if (!strncmp(req, "GET /audio", 10)) {
        /* raw PCM in packets: "AUD1", rate u32, channels u16, bytes/frame u16, length u32, data */
        if (!g_audio) {
            static const char H[] = "HTTP/1.0 404 Not Found\r\nContent-Length: 0\r\n\r\n";
            sendall(fd, H, sizeof H - 1);
        } else {
            static const char H[] = "HTTP/1.0 200 OK\r\nCache-Control: no-store\r\nConnection: close\r\n"
                                    "Content-Type: application/octet-stream\r\n\r\n";
            unsigned char *pk = malloc(16 + AUD_Q / 4);
            unsigned long long rd;
            __sync_fetch_and_add(&g_aud.clients, 1);
            pthread_mutex_lock(&g_aud.mx);
            rd = g_aud.wr;
            pthread_mutex_unlock(&g_aud.mx);
            if (pk && !sendall(fd, H, sizeof H - 1)) {
                while (g_run) {
                    struct timespec ts;
                    unsigned n = 0;
                    pthread_mutex_lock(&g_aud.mx);
                    clock_gettime(CLOCK_REALTIME, &ts);
                    ts.tv_sec += 1;
                    while (g_run && g_aud.wr == rd)
                        if (pthread_cond_timedwait(&g_aud.cv, &g_aud.mx, &ts) == ETIMEDOUT) break;
                    if (g_aud.wr - rd > AUD_Q / 2) rd = g_aud.wr - AUD_Q / 8;   /* fell behind */
                    n = (unsigned)(g_aud.wr - rd);
                    if (n > AUD_Q / 4) n = AUD_Q / 4;
                    n -= n % (g_aud.bpf ? g_aud.bpf : 4);
                    unsigned k;
                    for (k = 0; k < n; k++) pk[16 + k] = g_aud.q[(rd + k) % AUD_Q];
                    rd += n;
                    uint32_t rate = g_aud.rate; uint16_t ch = g_aud.ch, bpf = g_aud.bpf;
                    pthread_mutex_unlock(&g_aud.mx);
                    if (!n) {
                        /* nothing playing: peek so a viewer that has gone away is noticed */
                        char c;
                        if (recv(fd, &c, 1, MSG_DONTWAIT | MSG_PEEK) == 0) break;
                        continue;
                    }
                    memcpy(pk, "AUD1", 4); memcpy(pk + 4, &rate, 4); memcpy(pk + 8, &ch, 2);
                    memcpy(pk + 10, &bpf, 2); memcpy(pk + 12, &n, 4);
                    if (sendall(fd, pk, 16 + n)) break;
                }
            }
            __sync_fetch_and_sub(&g_aud.clients, 1);
            free(pk);
        }
    } else if (!strncmp(req, "GET /diag", 9)) {
        /* state for remote diagnosis: screen, audio, end of the log */
        char *body = malloc(8192);
        int bl = 0;
        if (body) {
            bl += snprintf(body + bl, 8192 - bl, "screen %dx%d bpp %d line %d gfx %d fps %.1f limit %d\n",
                           g_w, g_h, g_bpp, g_line, g_gfx, g_real_fps, g_fps_eff);
            if (g_audio) bl += aud_diag(body + bl, 8192 - bl);
            int lf = open("/tmp/mjpgd.log", O_RDONLY);
            if (lf >= 0) {
                off_t end = lseek(lf, 0, SEEK_END), from = end > 3000 ? end - 3000 : 0;
                lseek(lf, from, SEEK_SET);
                bl += snprintf(body + bl, 8192 - bl, "--- log ---\n");
                int m = read(lf, body + bl, 8192 - bl - 1);
                if (m > 0) bl += m;
                close(lf);
            }
            int h = snprintf(hdr, sizeof hdr, "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\nContent-Length: %d\r\n"
                             "Cache-Control: no-store\r\n\r\n", bl);
            if (!sendall(fd, hdr, h)) sendall(fd, body, bl);
            free(body);
        }
    } else if (!strncmp(req, "GET /stats", 10)) {
        char body[2048];
        int bl = snprintf(body, sizeof body, "size %dx%d\nclients %d\nfps %.1f (target %d)\nconvert_ms %.2f\n"
                          "encode_ms %.2f\njpeg_bytes %d\nquality %d\ngfx %d (err %x)\nerrors buf %d enc %d\nflip_retries %d\nswap_ms %.2f\n"
                          "audio %d attached %d rate %d ch %d listeners %d captured %llu\naudio_restarts %u fps_limit %d\nnice %d%s\n",
                          g_w, g_h, g_clients, g_real_fps, g_fps, g_conv_ms, g_enc_ms, g_len, g_q, g_gfx, g_gfx_err,
                          g_err_buf, g_err_enc, g_retries, g_swap_ms,
                          g_audio, g_aud.attached, g_aud.rate, g_aud.ch, g_aud.clients, g_aud.wr,
                          g_aud.restarts, g_fps_eff, g_nice, g_nice_fixed >= 0 ? " (fixed)" : "");
        int k;
        pthread_mutex_lock(&g_mx);
        for (k = 0; k < MAXCL && bl < (int)sizeof body - 100; k++)
            if (g_cl[k].id)
                bl += snprintf(body + bl, sizeof body - bl, "stream %u sent %u skip_queue %u skip_rate %u outq %d fps %d\n",
                               g_cl[k].id, g_cl[k].sent, g_cl[k].skip_q, g_cl[k].skip_r, g_cl[k].outq, g_cl[k].fps);
        pthread_mutex_unlock(&g_mx);
        int h = snprintf(hdr, sizeof hdr, "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\nContent-Length: %d\r\n\r\n", bl);
        if (!sendall(fd, hdr, h)) sendall(fd, body, bl);
    } else {
        int h = snprintf(hdr, sizeof hdr, "HTTP/1.0 200 OK\r\nContent-Type: text/html\r\nContent-Length: %d\r\n"
                         "Cache-Control: no-store\r\n\r\n", (int)sizeof PAGE - 1);
        if (!sendall(fd, hdr, h)) sendall(fd, PAGE, sizeof PAGE - 1);
    }
    close(fd);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1) g_port = atoi(argv[1]);
    if (argc > 2) g_fps = atoi(argv[2]);
    if (argc > 3) g_q = atoi(argv[3]);
    if (argc > 4) g_rot = atoi(argv[4]);
    if (argc > 5) g_gfx = atoi(argv[5]);
    if (argc > 6) g_audio = atoi(argv[6]);
    if (g_fps < 1 || g_fps > 60) g_fps = 30;
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGPIPE, SIG_IGN);

    /* Only one instance may use the encoder. A new instance that creates its channel
       while the previous one is still tearing its own down ends up with a channel on a
       device that mi_venc then unregisters: no frames, and a kernel oops when it is
       destroyed. Wait here until the previous instance has really exited. */
    int lk = open("/tmp/mjpgd.lock", O_CREAT | O_RDWR, 0644), tries;
    for (tries = 0; lk >= 0 && flock(lk, LOCK_EX | LOCK_NB); tries++) {
        if (tries >= 100) { fprintf(stderr, "another mjpgd is still running\n"); return 1; }
        usleep(100000);
    }

    int ls = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(g_port);
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(ls, (struct sockaddr *)&sa, sizeof sa) || listen(ls, 8)) { perror("listen"); return 1; }

    if (MI_SYS_Init()) { fprintf(stderr, "MI_SYS_Init failed\n"); return 1; }
    if (g_gfx && MI_GFX_Open()) { fprintf(stderr, "MI_GFX_Open failed, using software\n"); g_gfx = 0; }
    pthread_t cap;
    /* lowest priority for everything (threads inherit it): the game must not stutter
       because of the mirror */
    if (getenv("MJPGD_NICE")) g_nice = g_nice_fixed = atoi(getenv("MJPGD_NICE"));
    setpriority(PRIO_PROCESS, 0, 19);
    pthread_create(&cap, 0, capture_thread, 0);
    if (g_audio) aud_start(&g_run);
    fprintf(stderr, "listening on port %d\n", g_port);

    while (g_run) {
        struct timeval tv = { 0, 300000 };
        fd_set rf;
        FD_ZERO(&rf);
        FD_SET(ls, &rf);
        if (select(ls + 1, &rf, 0, 0, &tv) <= 0) continue;
        int fd = accept(ls, 0, 0);
        if (fd < 0) continue;
        pthread_t th;
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        pthread_attr_setstacksize(&at, 64 * 1024);
        if (pthread_create(&th, &at, client_thread, (void *)(intptr_t)fd)) close(fd);
    }
    close(ls);
    pthread_join(cap, 0);
    if (g_audio) aud_stop();
    usleep(300000);
    MI_GFX_Close();
    MI_SYS_Exit();
    return 0;
}
