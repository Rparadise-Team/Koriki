#ifndef AUD_H
#define AUD_H
#include <pthread.h>

#define AUD_Q (1 << 18)        /* captured PCM history, bytes (~1.5 s at 44.1 kHz stereo) */

struct aud {
    pthread_mutex_t mx;
    pthread_cond_t cv;
    unsigned char q[AUD_Q];
    unsigned long long wr;     /* total bytes captured; q holds the last AUD_Q of them */
    int rate, ch, bpf;         /* sample rate, channels, bytes per frame */
    int clients;               /* /audio listeners (console is muted while > 0) */
    int attached, enabled;
    unsigned restarts;         /* DMA restarts seen = the app ran short of audio (CPU starved) */
    /* diagnostics (/diag) */
    int dma;                   /* playback DMA in use (0 or 1), -1 none */
    unsigned long ring_pa, ring_len, st_pa;
    int cands;                 /* candidates found by the last scan */
    unsigned regs[2][3];       /* raw address/size registers of DMA 0 and 1 */
};

extern struct aud g_aud;

void aud_start(volatile int *run_flag);
void aud_stop(void);
int aud_diag(char *buf, int len);

#endif
