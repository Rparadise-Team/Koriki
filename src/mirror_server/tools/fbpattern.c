/* fb test pattern: every frame a new solid colour on the next page, then pan to it (like a
   triple-buffered game). Restores the original pan at the end. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
int main(int c, char **v)
{
    int fb = open("/dev/fb0", O_RDWR), secs = c > 1 ? atoi(v[1]) : 10, i, k;
    struct fb_var_screeninfo vi, v0; struct fb_fix_screeninfo fi;
    ioctl(fb, FBIOGET_VSCREENINFO, &vi); ioctl(fb, FBIOGET_FSCREENINFO, &fi); v0 = vi;
    uint32_t *m = mmap(0, fi.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    static const uint32_t col[] = { 0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffff00, 0xff00ffff, 0xffff00ff };
    int n = secs * 60, pg = 0;
    for (i = 0; i < n; i++) {
        pg = (pg + 1) % 3;
        uint32_t *p = m + (size_t)pg * 480 * (fi.line_length / 4), cc = col[i % 6];
        for (k = 0; k < 480 * (int)(fi.line_length / 4); k++) p[k] = cc;
        vi.yoffset = pg * 480;
        ioctl(fb, FBIOPAN_DISPLAY, &vi);
        usleep(16000);
    }
    ioctl(fb, FBIOPAN_DISPLAY, &v0);
    return 0;
}
