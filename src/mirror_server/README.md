# Screen Mirror (Miyoo Mini Plus, Koriki)

Streams the console's screen and sound to any web browser on the local network (TV, PC, phone): no app to install on the receiver, just open `http://<console-ip>:8080/`.

- Video: hardware JPEG encoder (MI_VENC) fed by the GFX engine, MJPEG over HTTP, up to 60 fps.
- Sound: captured inside mi_ao, so it works for every app (with or without the audiofix audioserver, ALSA, direct libmi_ao), at full level; the receiver controls the volume.
- Control panel in the Apps section of simplemenu: start/stop, frame rate, quality, audio mode and scaling (Integer: console pixels at the largest whole multiple; Fill screen: the address gets `/?fill`).

## Using it

1. Open **Apps → Mirror** in simplemenu and choose **Start service**. The panel shows the address.
2. Open that address in a browser. Click (or press OK on a TV remote) once to enable sound: browsers do not play audio before a user gesture. In Chrome, setting *Site settings → Sound → Allow* for the address lets it start on its own.
3. The service keeps running after leaving the panel. Start any game.

Audio modes:

- **Stream**: the receiver gets the sound; while somebody is listening the console speaker is turned down to the hardware minimum and the previous volume is restored afterwards.
- **Device**: the console keeps its own sound (e.g. headphones) and no sound is sent.

### Android / Fire TV app

Weak TV boxes struggle with the web page (a Fire TV Stick spends 115 % CPU in Silk and only shows 30 fps). The **Koriki Mirror** app (`android/`, `KorikiMirror.apk`) shows the same stream natively: 60 fps at about half that CPU, sound plays without a click, and it is a regular TV app with its own banner.

- Install: get **Downloader** from the Amazon or Google Play store, allow it to install unknown apps (Fire TV: *Settings → My Fire TV → Developer options → Install unknown apps → Downloader*; if *Developer options* is missing, click the device name 7 times in *Settings → My Fire TV → About*), then type this address in Downloader:
  `https://rparadise-team.github.io/Koriki/android/KorikiMirror.apk`
  (`android/KorikiMirror.apk` in the `cores` branch of the Koriki repository). `adb install KorikiMirror.apk` works too. One APK for 32-bit and 64-bit devices, Android 5.1 / Fire OS 5 and later.
- Updates must be signed with the same release key (`build.sh` uses it by default); otherwise users have to uninstall the app before installing the new version.
- First start: it searches the local network for consoles running the Mirror service (it asks every address for `/stats`, nothing to set on the console) and lists them; the address can also be typed. Later starts connect straight to the last console.
- While playing: **OK** switches the scaling (fill the screen, sharp, or the largest whole multiple with exact pixels; remembered), **Back** returns to the console list. "Reconnecting…" shows while no picture arrives; it reconnects by itself.

## Layout

```
src/            mjpgd (server) sources, page.html (web player), kp (encoder fix tool)
app/Mirror/     goes to /mnt/SDCARD/App/Mirror: panel (mirror.py), start.sh, stop.sh, binaries
simplemenu/     goes to /mnt/SDCARD/.simplemenu: launcher Mirror.sh and its icon
tools/          diagnostics used during development (see below)
android/        Android / Fire TV receiver app (KorikiMirror.apk)
```

## Building

Needs the Miyoo Mini toolchain (`/opt/miyoomini-toolchain`, override with `TOOLCHAIN=`) and Python 3.

```
make          # builds app/Mirror/mjpgd and app/Mirror/kp
make dist     # dist/ = SD card layout (App/Mirror + .simplemenu/apps)
```

Android app: `make apk` (or `android/build.sh`). Needs the Android SDK (build-tools 36.0.0, platform android-36; `ANDROID_HOME`, default `~/Android/Sdk`) and a JDK 17+ (`JAVA_HOME`, default Android Studio's). No gradle. Signed with the debug key unless `KEYSTORE`, `KS_PASS` and `KEY_PASS` are given.

## How it works

### Encoder fix (`kp`)

On the stock MM+ firmware (kernel 4.9.84, `I2M`) the JPEG device of `mi_venc` is registered with `reject_cmdq = 0`; the CMDQ service does not work on this SoC and the first encoded frame crashes the mi_sys worker thread (the console freezes). `kp patch` fixes it in RAM only, once per boot, through `/dev/mem` (nothing is written to flash or SD):

1. one instruction in the loaded `mi_venc` so the device registers with `reject_cmdq = 1`;
2. the encoder ring is named `daemon-vencrg%d`, so the "freemma" cleanup of the Miyoo SDL/RetroArch builds (which spares names starting with `daemon`) does not free it under the running service;
3. in `mi_sys`, freeing an MMA chunk that is still in use returns an error instead of hitting a kernel BUG.

`start.sh` runs it before starting the server.

### Video (`mjpgd`)

- The visible framebuffer page is read from `/sys/class/graphics/fb0/pan` (the server must not keep `/dev/fb0` open: Miyoo SDL/RetroArch video init stalls while another process holds it).
- MI_GFX converts ARGB8888 to YUV422 and rotates 180° in hardware. It writes Y V Y U in limited range; a NEON pass swaps the chroma bytes for the encoder (Y U Y V only) and expands to full range (what JPEG decoders expect). The buffer is cached, so it is flushed around that pass.
- Games page-flip and draw into the page that was just shown straight after the flip: the shown page is checked again after the copy and the copy is redone when it changed (otherwise a diagonal seam appears).
- The web page reads the MJPEG stream with `fetch` and draws it on a canvas at an integer scale (Chrome's own `<img>` MJPEG renderer can go black, and a non-integer nearest-neighbour stretch looks different on each side of the diagonal with scanline filters). It reconnects by itself.
- The screen mode is followed while running (sysfs virtual size / stride, then the two fb ioctls): RetroArch runs at 752x560 on the Flip and the V4, the menu at 640x480; the encoder channel is recreated at the new size.
- The server runs at the lowest CPU priority, and lowers the frame rate by itself (not below 30 fps) when the game's audio starts running dry more often than usual, so the game does not stutter because of the mirror.

### Sound (`aud.c`)

Every app ends up in the kernel mi_ao driver, and mhal copies each period into the hardware playback DMA ring; the volume is applied after it, in the codec. The ring therefore holds the samples exactly as the app produced them.

- Ring address and size: BACH bank `0x1502`, registers `0x41`/`0x42`/`0x43` for DMA 1 (the playback DMA on the Plus and the Flip) and `0x49`/`0x4a`/`0x4b` for DMA 0, tried as well (as programmed by `HalAudDmaSetPhyAddr` in `mhal.ko`, identical on the Plus and the Flip), MIU address + `0x20000000`.
- Write position: mhal's runtime struct used by `DrvAudWritePcm` (`+0x2c`, in frames). It is allocated dynamically, so it is found by scanning RAM for the (ring address, size) pair; when an app reopens the device the old struct stays in memory, so the live one is the one whose position moves.
- MI_AO mute cannot be used to silence the console: it zeroes the samples before they reach the ring. The console is silenced with the output volume instead (`MI_AO_SetVolume`, -60 dB) and restored afterwards (kept in `/tmp/mjpgd_vol` across service restarts; fallback: the level keymon saved in `/appconfigs/system.json`).
- `/audio` streams raw PCM in packets: `"AUD1"`, rate (u32), channels (u16), bytes per frame (u16), length (u32), data. The page plays it with Web Audio about 80 ms ahead.

### Android app (`android/`)

- `MainActivity`: console list and search (`/stats` on port 8080 of the local /24, 48 probes at a time), address typed by hand, last console remembered.
- `PlayerActivity`: a network thread reads `/stream` and keeps up to two JPEGs (a burst of two is shown instead of the first being lost; when both slots are full the oldest goes). The GL thread decodes the next one with `BitmapFactory` (libjpeg-turbo) into a reused bitmap, uploads it and draws it with a sharp-bilinear shader (scaled up by the next whole multiple, only the edges between console pixels blended), so 480 -> 1080 lines (x2.25) stays sharp and even.
- Sound: `/audio` into an `AudioTrack` with a 60 ms buffer (playback only starts once the buffer is full; the blocking write then follows the TV's audio clock). When more than 200 ms of sound waits in the socket, packets are dropped to catch up. A 404 (Device audio mode) is retried every 2 s.
- Measured 2026-11-23 on a Fire TV Stick (AFTKRT, armeabi-v7a, Fire OS 8): 58-60 fps, 52 % CPU (of one core), capture-to-screen latency about 30 ms median; Silk with the web page on the same device: 115 % at 29 fps. Audio/video sync checked with a bouncing-ball/beep pattern.
- logcat tag `KorikiMirror`: one `STAT` line every 2 s (frames received/drawn, decode and upload times, latency, audio underruns and dropped ms).

### HTTP endpoints

| Path | Content |
| --- | --- |
| `/` | web player |
| `/stream` | MJPEG (`multipart/x-mixed-replace`); `?id=N` names the stream for `/rate` and `/stats` |
| `/time` | console clock in ms (monotonic); each `/stream` part carries `X-T:` = capture time on that clock |
| `/rate?id=N&fps=F` | frame-rate cap for stream N, set by the page when it cannot draw every frame (0 = no cap) |
| `/snap` | one JPEG |
| `/audio` | PCM packets (404 in Device mode) |
| `/stats` | plain-text counters (fps, encode times, audio state, DMA restarts, current frame-rate limit, per stream: frames sent, skipped because the socket was still full / because of the page's cap) |
| `/diag` | screen geometry, audio DMA registers and state, end of the log (remote diagnosis without a debug cable) |

### Latency on slow viewers

A viewer that reads slower than the console encodes (TV boxes, a busy or 2.4 GHz wifi link) used to let the TCP socket fill with old frames, so the picture fell further and further behind. Now:

- the server only queues a frame when less than about one frame is still waiting in that socket (`SIOCOUTQ`); otherwise it leaves that frame out, so a slow link gets fewer frames, not older ones;
- the page reads and decodes the stream in a Web Worker (falls back to the page itself when there is none), decodes only the newest frame and keeps at most one decoded frame waiting for the screen;
- when the page still drops a fifth of what it receives it asks the console for 30 fps (`/rate`, never less) and goes back to all frames after 10 s without drops;
- the canvas keeps the console resolution and is shown at the largest whole multiple that fits the screen (x2 = 1280x960 on 1080p, black borders), placed on whole device pixels with `image-rendering: pixelated`: exact pixels and the least drawing work. `?scale=N` forces the multiple. `?fill` fills the screen instead (frame drawn at an integer multiple on a big canvas, then scaled down smoothly by the browser; heavier, the multiple is lowered when drawing is slow).

- priority: the video threads run at nice 19, and at nice 0 while the game's audio is captured and there was no restart for 5 s; back to 19 at once on 2 restarts in 4 s (next try after 1, 2, 4, 8 min). `/stats` shows `nice`; `MJPGD_NICE=n` fixes it for tests.
- CPU clock: the audio restarts under RetroArch were not about CPU share (60 % idle) but memory contention with the video path: the core needed 9.4 -> 12-13 ms of CPU per frame at 800 MHz (gpSP's default). `start.sh` creates `/tmp/mirror` and `stop.sh` removes it; while it exists Koriki's RetroArch applies at least 1200 MHz (a higher configured clock is kept). Golden Sun TLA, gpSP, walking: 36/74/104 ms, ~33 fps, 41 restarts / 36 s before; 29/36/46 ms, ~59 fps, 0 restarts after.
- a viewer that takes no frame for 10 s while frames keep coming is disconnected (TV switched off without closing the connection).

Open the page with `?debug` (`http://<console>:8080/?debug`) to see what that browser receives, shows and decodes, and the latency from capture on the console to drawn in the browser (median and p90; the page lines its clock up with `/time`, the screen adds one refresh).

Measured 2026-11-16, FBNeo DoDonPachi, desktop Chrome on wifi: integer 39 ms median / 67 ms p90, fill 41 / 69 ms: the scaling mode does not change the latency.

`touch /tmp/mjpgd.dump` saves one frame at every stage (`/tmp/d_raw0.bin`, `d_raw1.bin`, `d_yuv.bin`, `d_out.jpg`) for diagnostics.

## Tools

- `key.c`: injects key presses into `/dev/input/event0` (`key 57` = A).
- `riu.c`: dumps RIU register banks (`riu 1502`).
- `kfind.c`, `wpos.c`: find the mhal audio struct and watch its write position.
- `fbpattern.c` + `check_solid.py`: solid-colour page-flipping test pattern and a stream checker (every frame must be one clean colour).
- `jpeg_encode_test.c`: standalone MI_VENC JPEG encode test (needs the `kp` fix first).
