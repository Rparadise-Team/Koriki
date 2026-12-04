package com.koriki.mirror;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.InputType;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.InputStream;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.NetworkInterface;
import java.net.Socket;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Enumeration;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

/*
 * Console chooser. On a cold start it goes straight to the last console used; coming back
 * from the player (Back) it stays here. "Search" probes port 8080 of every address of the
 * local /24 for mjpgd's /stats (first line "size WxH"), so nothing changes on the console.
 */
public class MainActivity extends Activity {
    static final String PREFS = "mirror", K_LAST = "last";
    static final int PORT = 8080;
    static final int RED = 0xFFC41C28, TEXT = 0xFFE8E0E0, DIM = 0xFFB8AAAA;

    SharedPreferences prefs;
    LinearLayout found;
    TextView status;
    Button lastBtn, searchBtn;
    EditText addr;
    final Handler ui = new Handler(Looper.getMainLooper());
    volatile boolean searching;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        prefs = getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        buildUi();
        String last = prefs.getString(K_LAST, null);
        if (b == null && last != null) play(last);
    }

    @Override
    protected void onResume() {
        super.onResume();
        String last = prefs.getString(K_LAST, null);
        lastBtn.setVisibility(last != null ? View.VISIBLE : View.GONE);
        if (last != null) {
            lastBtn.setText(getString(R.string.last, last));
            lastBtn.requestFocus();
        } else {
            searchBtn.requestFocus();
            if (!searching && found.getChildCount() == 0) search();
        }
    }

    int dp(float v) { return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics()); }

    GradientDrawable rect(int fill, int strokeDp, int stroke) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(fill);
        g.setCornerRadius(dp(10));
        if (strokeDp > 0) g.setStroke(dp(strokeDp), stroke);
        return g;
    }

    /* focused item: red fill, white border, bold and slightly bigger; the rest stays quiet */
    <T extends TextView> T style(T v) {
        StateListDrawable sl = new StateListDrawable();
        sl.addState(new int[] { android.R.attr.state_focused }, rect(RED, 3, Color.WHITE));
        sl.addState(new int[] { android.R.attr.state_pressed }, rect(RED, 0, 0));
        sl.addState(new int[] {}, rect(0x24FFFFFF, 0, 0));
        v.setBackground(sl);
        v.setPadding(dp(16), dp(10), dp(16), dp(10));
        v.setTextColor(new ColorStateList(new int[][] { { android.R.attr.state_focused }, {} },
                new int[] { Color.WHITE, TEXT }));
        v.setOnFocusChangeListener((x, f) -> {
            ((TextView) x).setTypeface(null, f ? Typeface.BOLD : Typeface.NORMAL);
            x.animate().scaleX(f ? 1.04f : 1f).scaleY(f ? 1.04f : 1f).setDuration(120).start();
        });
        return v;
    }

    Button button(String text, View.OnClickListener l) {
        Button bt = style(new Button(this));
        bt.setText(text);
        bt.setAllCaps(false);
        bt.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
        bt.setTextSize(TypedValue.COMPLEX_UNIT_SP, 18);
        bt.setOnClickListener(l);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(8);
        bt.setLayoutParams(lp);
        return bt;
    }

    void buildUi() {
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(dp(32), dp(28), dp(32), dp(28));
        col.setGravity(Gravity.START);
        col.setClipChildren(false);

        TextView title = new TextView(this);
        title.setText(R.string.title);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 28);
        title.setTextColor(Color.WHITE);

        TextView hint = new TextView(this);
        hint.setText(R.string.hint);
        hint.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        hint.setTextColor(DIM);
        hint.setPadding(0, dp(8), 0, dp(10));


        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setLayoutParams(new LinearLayout.LayoutParams(dp(380), LinearLayout.LayoutParams.WRAP_CONTENT));
        box.setBackground(rect(0xD90C0A0B, 1, 0x33FFFFFF));
        box.setPadding(dp(22), dp(18), dp(22), dp(22));
        box.setClipChildren(false);
        box.setClipToPadding(false);
        col.addView(box);
        box.addView(title);
        box.addView(hint);

        lastBtn = button("", v -> play(prefs.getString(K_LAST, "")));
        box.addView(lastBtn);
        searchBtn = button(getString(R.string.search), v -> search());
        box.addView(searchBtn);
        status = new TextView(this);
        status.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        status.setTextColor(DIM);
        status.setPadding(0, dp(8), 0, 0);
        box.addView(status);
        found = new LinearLayout(this);
        found.setOrientation(LinearLayout.VERTICAL);
        found.setClipChildren(false);
        box.addView(found);

        TextView man = new TextView(this);
        man.setText(R.string.manual);
        man.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        man.setTextColor(DIM);
        man.setPadding(0, dp(20), 0, 0);
        box.addView(man);
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setClipChildren(false);
        row.setClipToPadding(false);
        row.setPadding(0, dp(8), 0, 0);
        addr = style(new EditText(this));
        addr.setHintTextColor(0xFF7A6E6E);
        addr.setSingleLine(true);
        addr.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        addr.setImeOptions(EditorInfo.IME_ACTION_GO);
        addr.setTextSize(TypedValue.COMPLEX_UNIT_SP, 18);
        addr.setHint("192.168.1.x");
        String last = prefs.getString(K_LAST, null);
        if (last != null) addr.setText(last);
        addr.setOnEditorActionListener((v, id, ev) -> { manual(); return true; });
        row.addView(addr, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
        Button go = style(new Button(this));
        go.setText(R.string.connect);
        go.setAllCaps(false);
        go.setTextSize(TypedValue.COMPLEX_UNIT_SP, 18);
        go.setOnClickListener(v -> manual());
        LinearLayout.LayoutParams glp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        glp.leftMargin = dp(10);
        row.addView(go, glp);
        box.addView(row);

        title.setTypeface(null, Typeface.BOLD);

        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(Color.rgb(8, 6, 7));
        ImageView bg = new ImageView(this);
        bg.setImageResource(R.drawable.background);
        bg.setScaleType(ImageView.ScaleType.CENTER_CROP);
        root.addView(bg, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));
        ScrollView sv = new ScrollView(this);
        sv.setFillViewport(true);
        sv.setClipChildren(false);
        sv.addView(col);
        root.addView(sv);
        setContentView(root);
    }

    void manual() {
        String a = addr.getText().toString().trim();
        if (a.startsWith("http://")) a = a.substring(7);
        int s = a.indexOf('/');
        if (s >= 0) a = a.substring(0, s);
        if (a.length() > 0) play(a);
    }

    void play(String host) {
        prefs.edit().putString(K_LAST, host).apply();
        Intent it = new Intent(this, PlayerActivity.class);
        it.putExtra("host", host);
        startActivity(it);
    }

    /* ---------- search ---------- */

    static String localPrefix() {
        try {
            for (Enumeration<NetworkInterface> e = NetworkInterface.getNetworkInterfaces(); e != null && e.hasMoreElements(); ) {
                NetworkInterface ni = e.nextElement();
                if (!ni.isUp() || ni.isLoopback()) continue;
                for (Enumeration<InetAddress> a = ni.getInetAddresses(); a.hasMoreElements(); ) {
                    InetAddress ia = a.nextElement();
                    if (ia instanceof Inet4Address && ia.isSiteLocalAddress()) {
                        byte[] b = ia.getAddress();
                        return (b[0] & 255) + "." + (b[1] & 255) + "." + (b[2] & 255);
                    }
                }
            }
        } catch (Exception ignored) { }
        return null;
    }

    /* mjpgd answers /stats with "size WxH" on the first line */
    static boolean isConsole(String ip) {
        try (Socket s = new Socket()) {
            s.connect(new InetSocketAddress(ip, PORT), 400);
            s.setSoTimeout(1000);
            s.getOutputStream().write(("GET /stats HTTP/1.0\r\nHost: " + ip + "\r\n\r\n").getBytes());
            InputStream in = s.getInputStream();
            byte[] buf = new byte[512];
            int n = 0, r;
            while (n < buf.length && (r = in.read(buf, n, buf.length - n)) > 0) n += r;
            String t = new String(buf, 0, n, "ISO-8859-1");
            int body = t.indexOf("\r\n\r\n");
            return body >= 0 && t.startsWith("size ", body + 4);
        } catch (Exception e) {
            return false;
        }
    }

    void search() {
        if (searching) return;
        final String pre = localPrefix();
        if (pre == null) { status.setText(R.string.no_network); return; }
        searching = true;
        found.removeAllViews();
        final List<String> hits = Collections.synchronizedList(new ArrayList<>());
        final AtomicInteger done = new AtomicInteger();
        status.setText(getString(R.string.searching, pre, 0));
        new Thread(() -> {
            ExecutorService ex = Executors.newFixedThreadPool(48);
            for (int i = 1; i < 255; i++) {
                final String ip = pre + "." + i;
                ex.execute(() -> {
                    if (isConsole(ip)) {
                        hits.add(ip);
                        ui.post(() -> addFound(ip));
                    }
                    int d = done.incrementAndGet();
                    if (d % 16 == 0) ui.post(() -> { if (searching) status.setText(getString(R.string.searching, pre, d)); });
                });
            }
            ex.shutdown();
            try { ex.awaitTermination(30, TimeUnit.SECONDS); } catch (InterruptedException ignored) { }
            ui.post(() -> {
                searching = false;
                status.setText(hits.isEmpty() ? getString(R.string.found_none) : getString(R.string.found, hits.size()));
            });
        }, "search").start();
    }

    void addFound(String ip) {
        Button bt = button(getString(R.string.last, ip), v -> play(ip));
        found.addView(bt);
        if (found.getChildCount() == 1 && prefs.getString(K_LAST, null) == null) bt.requestFocus();
    }
}
