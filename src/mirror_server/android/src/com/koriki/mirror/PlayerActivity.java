package com.koriki.mirror;

import android.app.Activity;
import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioTrack;
import android.media.session.MediaSession;
import android.media.session.PlaybackState;
import android.opengl.GLES20;
import android.opengl.GLSurfaceView;
import android.opengl.GLUtils;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.TextView;

import java.io.BufferedInputStream;
import java.io.EOFException;
import java.io.InputStream;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;
import java.util.Arrays;

import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;

/*
 * Player: mjpgd's /stream (multipart MJPEG) and /audio (raw PCM in "AUD1" packets).
 *
 * Video: a network thread queues up to two JPEGs (a burst of two is drawn instead of the
 * first being overwritten; when both slots are full the oldest is dropped). The GL thread
 * decodes the next one with BitmapFactory (libjpeg-turbo) into a reused bitmap, uploads it
 * and draws it with a sharp-bilinear shader: console pixels are scaled up by the next whole
 * multiple and only the edges between them are blended, so a non-integer scale (480 ->
 * 1080 = x2.25) stays sharp and uniform. "Whole multiple" mode draws at the largest integer
 * scale that fits (exact pixels, black borders). OK on the remote switches the mode.
 *
 * Sound: an AudioTrack with a small buffer (playback only starts once the buffer is full,
 * and the blocking write then follows the TV's audio clock). When more than 200 ms of
 * sound waits in the socket (bursts, or the console's clock running a bit fast) packets
 * are dropped to catch up. A 404 means the console keeps the sound: retried every 2 s.
 *
 * Screen saver: Fire OS starts its screen saver after a while without key presses unless
 * the app says it is playing. The window keeps the screen on, a screen wake lock is held
 * while playing, and a media session reports "playing" (what Fire OS checks).
 *
 * Stats go to logcat (tag KorikiMirror) every 2 s.
 */
public class PlayerActivity extends Activity implements GLSurfaceView.Renderer {
    static final String TAG = "KorikiMirror", K_INT = "integer";
    static final int MAXJPG = 1 << 20, QMAX = 2;

    String host = "";
    int port = MainActivity.PORT;
    SharedPreferences prefs;
    volatile boolean integer;

    GLSurfaceView gl;
    MediaSession session;
    PowerManager.WakeLock wake;
    TextView msg, toast;
    final Handler ui = new Handler(Looper.getMainLooper());

    static final int READ_TIMEOUT = 3000;

    /* One worker per channel. The video worker also owns the /time requests. */
    static final class Channel {
        volatile boolean active = true;
        private Socket socket;

        synchronized void register(Socket s) throws EOFException {
            if (!active) throw new EOFException();
            socket = s;
        }

        synchronized void cancel() {
            active = false;
            disconnect();
        }

        synchronized void disconnect() {
            closeQuietly(socket);
            socket = null;
        }
    }

    static final class Playback {
        final Channel video = new Channel();
        final Channel audio = new Channel();
    }

    Playback playback;
    final int streamId = 1000 + (int) (SystemClock.elapsedRealtime() % 9000);   /* names us in /stats */

    /* frame queue, network thread -> GL thread */
    final Object lock = new Object();
    final byte[][] qBuf = new byte[QMAX][MAXJPG];
    final int[] qLen = new int[QMAX];
    final double[] qT = new double[QMAX];
    int qHead, qN;
    volatile double lastFrame;          /* local time of the last frame drawn */

    /* stats */
    int nRecv, nDrop, nDraw, aUnder, aDropMs;
    double sDec, sDraw, tStat;
    final double[] lat = new double[256];
    int nLat;

    static double now() { return SystemClock.elapsedRealtimeNanos() / 1e6; }

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        String h = getIntent().getStringExtra("host");
        if (h != null) {
            int c = h.lastIndexOf(':');
            if (c > 0) {
                host = h.substring(0, c);
                try { port = Integer.parseInt(h.substring(c + 1)); } catch (NumberFormatException e) { host = h; }
            } else host = h;
        }
        prefs = getSharedPreferences(MainActivity.PREFS, Context.MODE_PRIVATE);
        integer = getIntent().hasExtra(K_INT) ? getIntent().getBooleanExtra(K_INT, false) : prefs.getBoolean(K_INT, false);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        gl = new GLSurfaceView(this);
        gl.setEGLContextClientVersion(2);
        gl.setPreserveEGLContextOnPause(true);
        gl.setRenderer(this);
        gl.setRenderMode(GLSurfaceView.RENDERMODE_WHEN_DIRTY);
        gl.setKeepScreenOn(true);
        session = new MediaSession(this, "KorikiMirror");
        session.setPlaybackState(new PlaybackState.Builder()
                .setState(PlaybackState.STATE_PLAYING, PlaybackState.PLAYBACK_POSITION_UNKNOWN, 1f).build());

        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(Color.BLACK);
        root.addView(gl);
        msg = label(22);
        root.addView(msg, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
        toast = label(16);
        FrameLayout.LayoutParams tp = new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        tp.bottomMargin = 48;
        root.addView(toast, tp);
        setContentView(root);
        msg.setText(getString(R.string.connecting, host));
        showToast(getString(R.string.keys));
    }

    TextView label(int sp) {
        TextView t = new TextView(this);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(Color.WHITE);
        t.setBackgroundColor(0xB0000000);
        t.setPadding(28, 14, 28, 14);
        return t;
    }

    final Runnable hideToast = () -> toast.setVisibility(android.view.View.GONE);

    void showToast(String s) {
        toast.setText(s);
        toast.setVisibility(android.view.View.VISIBLE);
        ui.removeCallbacks(hideToast);
        ui.postDelayed(hideToast, 3000);
    }

    /* "Reconnecting" when no frame arrived for 1.5 s */
    final Runnable watch = new Runnable() {
        public void run() {
            boolean stale = now() - lastFrame > 1500;
            if (stale && lastFrame > 0) msg.setText(getString(R.string.reconnecting, host));
            msg.setVisibility(stale ? android.view.View.VISIBLE : android.view.View.GONE);
            ui.postDelayed(this, 500);
        }
    };

    @Override
    protected void onResume() {
        super.onResume();
        gl.onResume();
        session.setActive(true);
        if (wake == null) {
            PowerManager pm = (PowerManager) getSystemService(Context.POWER_SERVICE);
            wake = pm.newWakeLock(PowerManager.SCREEN_BRIGHT_WAKE_LOCK | PowerManager.ON_AFTER_RELEASE, "KorikiMirror:play");
            wake.setReferenceCounted(false);
        }
        wake.acquire();
        Playback current = new Playback();
        playback = current;
        lastFrame = 0;
        msg.setText(getString(R.string.connecting, host));
        new Thread(() -> netLoop(current), "mirror-net").start();
        new Thread(() -> audioLoop(current.audio), "mirror-audio").start();
        ui.post(watch);
    }

    @Override
    protected void onPause() {
        playback.video.cancel();
        playback.audio.cancel();
        playback = null;
        ui.removeCallbacks(watch);
        synchronized (lock) { qN = 0; }
        gl.onPause();
        session.setActive(false);
        if (wake != null) wake.release();
        super.onPause();
    }

    static void closeQuietly(Socket s) { try { if (s != null) s.close(); } catch (Exception ignored) { } }

    @Override
    protected void onDestroy() {
        session.release();
        super.onDestroy();
    }

    @Override
    public boolean onKeyDown(int code, KeyEvent e) {
        if (code == KeyEvent.KEYCODE_DPAD_CENTER || code == KeyEvent.KEYCODE_ENTER
                || code == KeyEvent.KEYCODE_BUTTON_A || code == KeyEvent.KEYCODE_NUMPAD_ENTER) {
            integer = !integer;
            prefs.edit().putBoolean(K_INT, integer).apply();
            showToast(getString(integer ? R.string.mode_int : R.string.mode_fit));
            gl.requestRender();
            return true;
        }
        if (code == KeyEvent.KEYCODE_MENU) { showToast(getString(R.string.keys)); return true; }
        return super.onKeyDown(code, e);
    }

    /* ---------- network ---------- */

    static String readLine(InputStream in) throws Exception {
        StringBuilder sb = new StringBuilder();
        int c;
        while ((c = in.read()) >= 0) {
            if (c == '\n') break;
            if (c != '\r') sb.append((char) c);
        }
        if (c < 0 && sb.length() == 0) throw new EOFException();
        return sb.toString();
    }

    static void readFully(InputStream in, byte[] b, int n) throws Exception {
        readFully(in, b, 0, n);
    }

    static void readFully(InputStream in, byte[] b, int got, int n) throws Exception {
        while (got < n) {
            int r = in.read(b, got, n - got);
            if (r < 0) throw new EOFException();
            got += r;
        }
    }

    /* sends GET path, returns the stream positioned after the headers; st[0] = status line */
    Socket request(Channel channel, String path, InputStream[] in, String[] st, int bufSize) throws Exception {
        Socket s = new Socket();
        try {
            channel.register(s);
            s.setTcpNoDelay(true);
            s.setSoTimeout(READ_TIMEOUT);
            s.connect(new InetSocketAddress(host, port), READ_TIMEOUT);
            s.getOutputStream().write(("GET " + path + " HTTP/1.0\r\nHost: " + host + "\r\n\r\n").getBytes());
            in[0] = new BufferedInputStream(s.getInputStream(), bufSize);
            String first = readLine(in[0]);
            if (st != null) st[0] = first;
            while (readLine(in[0]).length() > 0) { }
            return s;
        } catch (Exception e) {
            closeQuietly(s);
            throw e;
        }
    }

    /* console clock minus local clock (for the latency stat), best of 5 by round trip */
    double syncClock(Channel channel) {
        double best = 1e9, offset = Double.NaN;
        for (int i = 0; i < 5 && channel.active; i++) {
            InputStream[] in = new InputStream[1];
            double t0 = now();
            try (Socket s = request(channel, "/time", in, null, 256)) {
                double srv = Double.parseDouble(readLine(in[0]).trim());
                double t1 = now();
                if (t1 - t0 < best) { best = t1 - t0; offset = srv - (t0 + t1) / 2; }
            } catch (Exception ignored) { break; }
        }
        return offset;
    }

    void netLoop(Playback current) {
        Channel channel = current.video;
        boolean reconnecting = false;
        byte[] buf = new byte[MAXJPG];
        while (channel.active) {
            double offset = syncClock(channel);
            InputStream[] in = new InputStream[1];
            try (Socket s = request(channel, "/stream?id=" + streamId, in, null, 1 << 16)) {
                Log.i(TAG, "stream " + host + ":" + port + " id " + streamId);
                while (channel.active) {
                    int len = -1;
                    double xt = 0;
                    String l;
                    while ((l = readLine(in[0])).length() == 0 || l.startsWith("--")) { }
                    do {
                        int c = l.indexOf(':');
                        if (c > 0) {
                            String k = l.substring(0, c).trim(), v = l.substring(c + 1).trim();
                            if (k.equalsIgnoreCase("content-length")) len = Integer.parseInt(v);
                            else if (k.equalsIgnoreCase("x-t")) xt = Double.parseDouble(v);
                        }
                    } while ((l = readLine(in[0])).length() > 0);
                    if (len <= 0 || len > MAXJPG) throw new Exception("bad length " + len);
                    readFully(in[0], buf, len);
                    synchronized (lock) {
                        if (!channel.active) break;
                        nRecv++;
                        if (qN == QMAX) { nDrop++; qHead = (qHead + 1) % QMAX; qN--; }
                        int i = (qHead + qN) % QMAX;
                        byte[] t = qBuf[i]; qBuf[i] = buf; buf = t;
                        qLen[i] = len; qT[i] = xt > 0 ? xt - offset : Double.NaN; qN++;
                    }
                    if (reconnecting) {
                        // Audio can legitimately go silent, so its idle read has no timeout.
                        current.audio.disconnect();
                        reconnecting = false;
                    }
                    gl.requestRender();
                }
            } catch (Exception e) {
                if (channel.active) {
                    reconnecting = true;
                    Log.w(TAG, "stream: " + e);
                    SystemClock.sleep(1000);
                }
            }
        }
    }

    /* ---------- sound ---------- */

    static int u32(byte[] b, int o) { return (b[o] & 255) | (b[o + 1] & 255) << 8 | (b[o + 2] & 255) << 16 | (b[o + 3] & 255) << 24; }
    static int u16(byte[] b, int o) { return (b[o] & 255) | (b[o + 1] & 255) << 8; }

    static long writePcm(Channel channel, AudioTrack at, byte[] data, int len, int bpf,
                         long written) throws Exception {
        int offset = 0;
        while (channel.active && offset < len) {
            int n = at.write(data, offset, len - offset);
            if (n <= 0 || n % bpf != 0) throw new Exception("AudioTrack.write: " + n);
            offset += n;
            written += n / bpf;
        }
        return written;
    }

    @SuppressWarnings("deprecation")
    void audioLoop(Channel channel) {
        byte[] hd = new byte[16], pcm = new byte[1 << 16];
        while (channel.active) {
            AudioTrack at = null;
            int rate = 0, ch = 0;
            long written = 0;
            InputStream[] in = new InputStream[1];
            String[] st = new String[1];
            int retry = 1000;
            try (Socket s = request(channel, "/audio", in, st, 1 << 14)) {
                if (!st[0].contains(" 200")) {      /* 404: the console keeps its sound */
                    retry = 2000;
                } else {
                    /* mjpgd only sends AUD1 when the DMA has produced samples. */
                    s.setSoTimeout(0);
                    while (channel.active) {
                        int first = in[0].read();
                        if (first < 0) throw new EOFException();
                        hd[0] = (byte) first;
                        s.setSoTimeout(READ_TIMEOUT);
                        readFully(in[0], hd, 1, 16);
                        if (u32(hd, 0) != 0x31445541) throw new Exception("bad audio packet");
                        int r = u32(hd, 4), c = u16(hd, 8), n = u32(hd, 12);
                        if (r <= 0 || n < 0 || n > pcm.length || c < 1 || c > 2)
                            throw new Exception("bad audio packet");
                        readFully(in[0], pcm, n);
                        s.setSoTimeout(0);
                        if (!channel.active) break;
                        if (at == null || r != rate || c != ch) {
                            if (at != null) { at.release(); at = null; }
                            rate = r; ch = c;
                            int cfg = c == 1 ? AudioFormat.CHANNEL_OUT_MONO : AudioFormat.CHANNEL_OUT_STEREO;
                            int min = AudioTrack.getMinBufferSize(r, cfg, AudioFormat.ENCODING_PCM_16BIT);
                            at = new AudioTrack(AudioManager.STREAM_MUSIC, r, cfg, AudioFormat.ENCODING_PCM_16BIT,
                                    Math.max(min, r * c * 2 * 60 / 1000), AudioTrack.MODE_STREAM);
                            at.play();
                            written = 0;
                            Log.i(TAG, "audio " + r + " Hz " + c + " ch");
                        }
                        int bpf = c * 2;
                        if (in[0].available() > r * bpf / 5) { aDropMs += n / bpf * 1000 / r; continue; }
                        long queued = written - (at.getPlaybackHeadPosition() & 0xffffffffL);
                        if (written > 0 && queued <= 0) {
                            aUnder++;
                            int sil = r * 40 / 1000 * bpf;
                            written = writePcm(channel, at, new byte[sil], sil, bpf, written);
                        }
                        written = writePcm(channel, at, pcm, n - n % bpf, bpf, written);
                    }
                }
            } catch (Exception e) {
                if (channel.active) Log.w(TAG, "audio: " + e);
            } finally {
                if (at != null) at.release();
            }
            if (channel.active) SystemClock.sleep(retry);
        }
    }

    /* ---------- GL: decode, upload, draw ---------- */

    static final String VS =
            "attribute vec2 pos;\n" +
            "varying vec2 uv;\n" +
            "void main() { uv = vec2(pos.x * 0.5 + 0.5, 0.5 - pos.y * 0.5); gl_Position = vec4(pos, 0.0, 1.0); }\n";
    /* sharp-bilinear: within each console pixel only the outer band of 0.5/prescale is
       blended with the neighbour, the rest is flat */
    static final String FS =
            "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n" +
            "uniform sampler2D tex;\n" +
            "uniform vec2 size;\n" +
            "uniform float prescale;\n" +
            "varying vec2 uv;\n" +
            "void main() {\n" +
            "  vec2 t = uv * size;\n" +
            "  vec2 c = fract(t) - 0.5;\n" +
            "  float r = 0.5 - 0.5 / prescale;\n" +
            "  vec2 f = (c - clamp(c, -r, r)) * prescale + 0.5;\n" +
            "  gl_FragColor = texture2D(tex, (floor(t) + f) / size);\n" +
            "}\n";

    int prog, aPos, uSize, uPre, texId, texW, texH, vw, vh;
    FloatBuffer quad;
    byte[] jpg = new byte[MAXJPG];
    final BitmapFactory.Options op = new BitmapFactory.Options();
    Bitmap bm;

    static int shader(int type, String src) {
        int s = GLES20.glCreateShader(type);
        GLES20.glShaderSource(s, src);
        GLES20.glCompileShader(s);
        int[] ok = new int[1];
        GLES20.glGetShaderiv(s, GLES20.GL_COMPILE_STATUS, ok, 0);
        if (ok[0] == 0) Log.e(TAG, "shader: " + GLES20.glGetShaderInfoLog(s));
        return s;
    }

    @Override
    public void onSurfaceCreated(GL10 unused, EGLConfig cfg) {
        prog = GLES20.glCreateProgram();
        GLES20.glAttachShader(prog, shader(GLES20.GL_VERTEX_SHADER, VS));
        GLES20.glAttachShader(prog, shader(GLES20.GL_FRAGMENT_SHADER, FS));
        GLES20.glLinkProgram(prog);
        aPos = GLES20.glGetAttribLocation(prog, "pos");
        uSize = GLES20.glGetUniformLocation(prog, "size");
        uPre = GLES20.glGetUniformLocation(prog, "prescale");
        quad = ByteBuffer.allocateDirect(8 * 4).order(ByteOrder.nativeOrder()).asFloatBuffer();
        quad.put(new float[] { -1, -1, 1, -1, -1, 1, 1, 1 }).position(0);
        int[] t = new int[1];
        GLES20.glGenTextures(1, t, 0);
        texId = t[0];
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, texId);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE);
        texW = texH = 0;            /* new context: upload the whole texture again */
        op.inPreferredConfig = Bitmap.Config.ARGB_8888;
        op.inMutable = true;
        tStat = now();
    }

    @Override
    public void onSurfaceChanged(GL10 unused, int w, int h) { vw = w; vh = h; }

    @Override
    public void onDrawFrame(GL10 unused) {
        int len = 0;
        double xt = 0;
        boolean more;
        synchronized (lock) {
            if (qN > 0) {
                byte[] t = jpg; jpg = qBuf[qHead]; qBuf[qHead] = t;
                len = qLen[qHead]; xt = qT[qHead]; qHead = (qHead + 1) % QMAX; qN--;
            }
            more = qN > 0;
        }
        double t0 = now(), t1 = t0;
        if (len > 0) {
            Bitmap b = null;
            try {
                op.inBitmap = bm;
                b = BitmapFactory.decodeByteArray(jpg, 0, len, op);
            } catch (IllegalArgumentException e) {      /* screen size changed: new bitmap */
                op.inBitmap = null;
                b = BitmapFactory.decodeByteArray(jpg, 0, len, op);
            }
            if (b != null) {
                bm = b;
                t1 = now();
                GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, texId);
                if (b.getWidth() != texW || b.getHeight() != texH) {
                    GLUtils.texImage2D(GLES20.GL_TEXTURE_2D, 0, b, 0);
                    texW = b.getWidth(); texH = b.getHeight();
                } else {
                    GLUtils.texSubImage2D(GLES20.GL_TEXTURE_2D, 0, 0, 0, b);
                }
                lastFrame = now();
            } else len = 0;
        }

        GLES20.glViewport(0, 0, vw, vh);
        GLES20.glClearColor(0, 0, 0, 1);
        GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);
        if (texW > 0) {
            int dw, dh;
            float pre;
            if (integer) {
                int k = Math.max(1, Math.min(vw / texW, vh / texH));
                dw = texW * k; dh = texH * k; pre = k;
            } else {
                if ((long) vw * texH > (long) vh * texW) { dh = vh; dw = texW * vh / texH; }
                else { dw = vw; dh = texH * vw / texW; }
                pre = (float) Math.ceil((float) dh / texH);
            }
            GLES20.glViewport((vw - dw) / 2, (vh - dh) / 2, dw, dh);
            GLES20.glUseProgram(prog);
            GLES20.glUniform2f(uSize, texW, texH);
            GLES20.glUniform1f(uPre, Math.max(1f, pre));
            GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, texId);
            GLES20.glEnableVertexAttribArray(aPos);
            GLES20.glVertexAttribPointer(aPos, 2, GLES20.GL_FLOAT, false, 0, quad);
            GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4);
        }
        if (len > 0) {
            double t2 = now();
            nDraw++;
            sDec += t1 - t0;
            sDraw += t2 - t1;
            if (!Double.isNaN(xt) && nLat < lat.length) lat[nLat++] = t2 - xt;
        }
        if (more) gl.requestRender();
        stats();
    }

    void stats() {
        double t = now();
        if (t - tStat < 2000) return;
        double dt = (t - tStat) / 1000;
        int r, d;
        synchronized (lock) { r = nRecv; d = nDrop; nRecv = 0; nDrop = 0; }
        Arrays.sort(lat, 0, nLat);
        Log.i(TAG, String.format("STAT fps_draw=%.1f fps_recv=%.1f drop=%d dec_ms=%.2f up_ms=%.2f lat_med=%.0f lat_p90=%.0f a_under=%d a_drop_ms=%d %s",
                nDraw / dt, r / dt, d, nDraw > 0 ? sDec / nDraw : 0, nDraw > 0 ? sDraw / nDraw : 0,
                nLat > 0 ? lat[nLat / 2] : -1, nLat > 0 ? lat[nLat * 9 / 10] : -1, aUnder, aDropMs,
                integer ? "integer" : "fit"));
        nDraw = 0; sDec = 0; sDraw = 0; nLat = 0;
        tStat = t;
    }
}
