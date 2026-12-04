#!/usr/bin/env python
# -*- coding: utf-8 -*-
#
# Screen Mirror control panel for Koriki (Miyoo Mini Plus).
# Starts/stops the mjpgd service (hardware MJPEG stream of the screen)
# and shows the address to open in a browser. Python 2.7 + pygame.

import os, sys, time, subprocess
import pygame
from pygame.locals import *

APPDIR = os.path.dirname(os.path.abspath(__file__))
CONF = os.path.join(APPDIR, "settings.txt")
FONT = "/mnt/SDCARD/Koriki/fonts/DejaVuSans.ttf"
PORT = 8080
FPS_OPTS = [15, 20, 30, 60]
Q_OPTS = [30, 40, 50, 60, 70, 80, 90]

BG = (18, 20, 24)
PANEL = (34, 38, 46)
SEL = (232, 132, 20)
TXT = (235, 235, 235)
DIM = (140, 146, 156)
OK = (70, 200, 110)
OFF = (210, 80, 70)

DEVNULL = open(os.devnull, "w")


def load_conf():
    fps, q, audio, fill = 30, 60, 1, 0
    try:
        for line in open(CONF):
            k, _, v = line.strip().partition("=")
            if k == "fps" and int(v) in FPS_OPTS:
                fps = int(v)
            elif k == "quality" and int(v) in Q_OPTS:
                q = int(v)
            elif k == "audio" and v in ("0", "1"):
                audio = int(v)
            elif k == "fill" and v in ("0", "1"):
                fill = int(v)
    except Exception:
        pass
    return fps, q, audio, fill


def save_conf(fps, q, audio, fill):
    try:
        f = open(CONF, "w")
        f.write("fps=%d\nquality=%d\naudio=%d\nfill=%d\n" % (fps, q, audio, fill))
        f.close()
        os.system("sync")
    except Exception:
        pass


def running():
    return subprocess.call(["pidof", "mjpgd"], stdout=DEVNULL, stderr=DEVNULL) == 0


def get_ip():
    try:
        out = subprocess.Popen(["ifconfig", "wlan0"], stdout=subprocess.PIPE, stderr=DEVNULL).communicate()[0]
        i = out.find("inet addr:")
        if i >= 0:
            return out[i + 10:].split()[0]
    except Exception:
        pass
    return None


def start(fps, q, audio):
    # own session, so the service keeps running after this panel exits
    p = subprocess.Popen(["sh", os.path.join(APPDIR, "start.sh"), str(PORT), str(fps), str(q), "1", "1", str(audio)],
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, preexec_fn=os.setsid, close_fds=True)
    out = p.communicate()[0]
    return p.returncode == 0, out.strip()


def stop():
    subprocess.call(["sh", os.path.join(APPDIR, "stop.sh")], stdout=DEVNULL, stderr=DEVNULL)
    time.sleep(0.3)


def get_stats():
    try:
        import urllib2
        d = urllib2.urlopen("http://127.0.0.1:%d/stats" % PORT, timeout=1).read()
        st = {}
        for line in d.splitlines():
            k, _, v = line.partition(" ")
            st[k] = v
        return st
    except Exception:
        return None


def main():
    pygame.display.init()
    pygame.font.init()
    screen = pygame.display.set_mode((640, 480))
    scr = pygame.Surface((640, 480))      # draw off-screen, show once per frame
    pygame.mouse.set_visible(False)
    f_title = pygame.font.Font(FONT, 34)
    f_item = pygame.font.Font(FONT, 26)
    f_small = pygame.font.Font(FONT, 19)
    f_url = pygame.font.Font(FONT, 30)

    fps, q, audio, fill = load_conf()
    sel = 0
    msg = u""
    is_run = running()
    ip = get_ip()
    stats = None
    last_poll = 0
    clock = pygame.time.Clock()

    def text(s, font, col, x, y, center=False):
        img = font.render(s, True, col)
        if center:
            x -= img.get_width() // 2
        scr.blit(img, (x, y))
        return img.get_width()

    def busy(s):
        pygame.draw.rect(scr, PANEL, (120, 200, 400, 80))
        pygame.draw.rect(scr, SEL, (120, 200, 400, 80), 2)
        text(s, f_item, TXT, 320, 224, True)
        screen.blit(scr, (0, 0))
        pygame.display.flip()

    def do_start():
        busy(u"Starting...")
        ok, out = start(fps, q, audio)
        return u"" if ok else u"Error: " + out.decode("utf-8", "replace")[-60:]

    while True:
        now = time.time()
        if now - last_poll > 1.0:
            last_poll = now
            is_run = running()
            ip = get_ip()
            stats = get_stats() if is_run else None

        items = [
            (u"Stop service" if is_run else u"Start service", u""),
            (u"Frame rate", u"< %d fps >" % fps),
            (u"Quality", u"< %d >" % q),
            # Stream: the receiver gets the sound and the console speaker is silenced;
            # Device: the console keeps its sound (e.g. headphones), none is sent
            (u"Audio", u"< Stream >" if audio else u"< Device >"),
            # Integer: console pixels at the largest whole multiple (sharp, black borders);
            # Fill: whole screen, smooth. Only the address changes (the page reads ?fill).
            (u"Scaling", u"< Fill screen >" if fill else u"< Integer >"),
            (u"Exit", u""),
        ]

        for ev in pygame.event.get():
            if ev.type == QUIT:
                return
            if ev.type != KEYDOWN:
                continue
            k = ev.key
            if k in (K_ESCAPE, K_LCTRL):          # MENU / B
                return
            elif k == K_UP:
                sel = (sel - 1) % len(items)
            elif k == K_DOWN:
                sel = (sel + 1) % len(items)
            elif k in (K_LEFT, K_RIGHT) and sel == 4:
                fill = 1 - fill
                save_conf(fps, q, audio, fill)
            elif k in (K_LEFT, K_RIGHT) and sel in (1, 2, 3):
                d = 1 if k == K_RIGHT else -1
                if sel == 1:
                    fps = FPS_OPTS[(FPS_OPTS.index(fps) + d) % len(FPS_OPTS)]
                elif sel == 2:
                    q = Q_OPTS[(Q_OPTS.index(q) + d) % len(Q_OPTS)]
                else:
                    audio = 1 - audio
                save_conf(fps, q, audio, fill)
                if is_run:                           # apply at once
                    msg = do_start()
                    last_poll = 0
            elif k in (K_SPACE, K_RETURN):           # A / START
                if sel == 0:
                    if is_run:
                        busy(u"Stopping...")
                        stop()
                        msg = u""
                    else:
                        msg = do_start()
                    is_run = running()
                    last_poll = 0
                elif sel == 4:
                    fill = 1 - fill
                    save_conf(fps, q, audio, fill)
                elif sel == 5:
                    return

        scr.fill(BG)
        text(u"Screen Mirror", f_title, TXT, 24, 16)
        pygame.draw.rect(scr, OK if is_run else OFF, (470, 22, 146, 34))
        text(u"RUNNING" if is_run else u"STOPPED", f_small, (0, 0, 0), 543, 28, True)

        pygame.draw.rect(scr, PANEL, (24, 72, 592, 118))
        if not ip:
            text(u"No Wi-Fi connection", f_item, OFF, 320, 112, True)
        elif is_run:
            text(u"Open in the browser on your TV or PC:", f_small, DIM, 320, 82, True)
            text(u"http://%s:%d%s" % (ip, PORT, u"/?fill" if fill else u""), f_url, SEL, 320, 108, True)
            if stats:
                s = u"%s  ·  %s fps  ·  %s watching  ·  %d KB/frame" % (
                    stats.get("size", "?"), stats.get("fps", "?").split(" ")[0],
                    stats.get("clients", "0"), int(stats.get("jpeg_bytes", "0")) // 1024)
                text(s, f_small, DIM, 320, 152, True)
        else:
            text(u"Service stopped", f_item, DIM, 320, 96, True)
            text(u"Address once started: http://%s:%d%s" % (ip, PORT, u"/?fill" if fill else u""), f_small, DIM, 320, 140, True)

        y = 200
        for i, (label, val) in enumerate(items):
            if i == sel:
                pygame.draw.rect(scr, SEL, (24, y, 592, 34))
            col = (0, 0, 0) if i == sel else TXT
            text(label, f_item, col, 40, y + 1)
            if val:
                w = f_item.size(val)[0]
                text(val, f_item, col, 600 - w, y + 1)
            y += 37

        if msg:
            text(msg, f_small, OFF, 24, 176)
        text(u"A: select   \u2190 \u2192: change   B / MENU: back to menu", f_small, DIM, 320, 430, True)
        text(u"The service keeps its state when you exit", f_small, DIM, 320, 454, True)
        screen.blit(scr, (0, 0))
        pygame.display.flip()
        clock.tick(10)


if __name__ == "__main__":
    try:
        main()
    finally:
        pygame.quit()
    sys.exit(0)
