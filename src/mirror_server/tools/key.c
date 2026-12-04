/* inject key presses into the console's input device: key <code> [code...]  (A=57 B=29 START=28 SELECT=97 UP=103 DOWN=108 LEFT=105 RIGHT=106 MENU=1) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/time.h>
#include <linux/input.h>
static void ev(int fd, int type, int code, int val)
{
    struct input_event e; memset(&e, 0, sizeof e);
    gettimeofday(&e.time, 0); e.type = type; e.code = code; e.value = val;
    if (write(fd, &e, sizeof e) != sizeof e) perror("write");
}
int main(int c, char **v)
{
    int fd = open("/dev/input/event0", O_WRONLY), i;
    if (fd < 0) { perror("event0"); return 1; }
    for (i = 1; i < c; i++) {
        int k = atoi(v[i]);
        ev(fd, EV_KEY, k, 1); ev(fd, EV_SYN, SYN_REPORT, 0); usleep(120000);
        ev(fd, EV_KEY, k, 0); ev(fd, EV_SYN, SYN_REPORT, 0); usleep(400000);
    }
    close(fd);
    return 0;
}
