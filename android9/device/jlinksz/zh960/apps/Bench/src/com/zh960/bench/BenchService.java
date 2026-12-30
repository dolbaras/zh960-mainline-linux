package com.zh960.bench;

import android.app.Presentation;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.PixelFormat;
import android.graphics.drawable.GradientDrawable;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.media.Image;
import android.media.ImageReader;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.util.Log;
import android.view.Choreographer;
import android.view.Display;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.BaseAdapter;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;

import java.util.Arrays;

/**
 * Бенчмарк плавности интерфейса без участия экрана блокировки: рисует прокручиваемый список с тенями
 * на ВИРТУАЛЬНОМ дисплее (тот же hwui/lima, что и на настоящем) и пишет в logcat (тег Zh960Bench)
 * время кадров. Запуск: am startservice -n com.zh960.bench/.BenchService --ei secs 15
 */
public class BenchService extends Service {
    private static final String TAG = "Zh960Bench";
    private static final int W = 800, H = 1280, DPI = 213;
    private final Handler h = new Handler(Looper.getMainLooper());
    private VirtualDisplay vd;
    private ImageReader reader;
    private Presentation pres;
    private ListView list;
    private long[] ts = new long[20000];
    private int n;
    private long endNs;
    private boolean running;

    @Override public IBinder onBind(Intent i) { return null; }

    @Override public int onStartCommand(Intent in, int flags, int id) {
        if (running) return START_NOT_STICKY;
        running = true;
        final int secs = in != null ? in.getIntExtra("secs", 15) : 15;
        final boolean shadows = in == null || in.getIntExtra("shadows", 1) != 0;
        reader = ImageReader.newInstance(W, H, PixelFormat.RGBA_8888, 3);
        reader.setOnImageAvailableListener(new ImageReader.OnImageAvailableListener() {
            @Override public void onImageAvailable(ImageReader r) {
                Image im = r.acquireLatestImage();
                if (im != null) im.close();
            }
        }, h);
        DisplayManager dm = (DisplayManager) getSystemService(Context.DISPLAY_SERVICE);
        vd = dm.createVirtualDisplay("zh960bench", W, H, DPI, reader.getSurface(),
                DisplayManager.VIRTUAL_DISPLAY_FLAG_PRESENTATION | DisplayManager.VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY);
        Display d = vd.getDisplay();
        pres = new Presentation(this, d) {
            @Override protected void onCreate(android.os.Bundle b) {
                list = new ListView(getContext());
                list.setDivider(null);
                list.setAdapter(new Rows(getContext(), shadows));
                setContentView(list, new ViewGroup.LayoutParams(-1, -1));
            }
        };
        pres.show();
        h.postDelayed(new Runnable() {
            @Override public void run() { start(secs); }
        }, 1500);
        return START_NOT_STICKY;
    }

    private void start(int secs) {
        n = 0;
        endNs = System.nanoTime() + secs * 1000000000L;
        Choreographer.getInstance().postFrameCallback(new Choreographer.FrameCallback() {
            int dir = 1, pos;
            @Override public void doFrame(long t) {
                if (n < ts.length) ts[n++] = t;
                if (System.nanoTime() > endNs) { finish(); return; }
                list.scrollListBy(dir * 14);
                pos += 14;
                if (pos > 3000) { pos = 0; dir = -dir; }
                Choreographer.getInstance().postFrameCallback(this);
            }
        });
    }

    private void finish() {
        if (n > 20) {
            double[] dt = new double[n - 1];
            for (int i = 1; i < n; i++) dt[i - 1] = (ts[i] - ts[i - 1]) / 1e6;
            double sum = 0; int jank = 0;
            for (double v : dt) { sum += v; if (v > 25) jank++; }
            double[] s = dt.clone(); Arrays.sort(s);
            Log.i(TAG, String.format("RESULT frames=%d avg=%.1fms fps=%.1f p50=%.1f p90=%.1f p99=%.1f jank(>25ms)=%d (%.0f%%)",
                    n, sum / dt.length, 1000.0 * dt.length / sum, s[s.length / 2], s[(int) (s.length * .9)],
                    s[(int) (s.length * .99)], jank, 100.0 * jank / dt.length));
        } else Log.i(TAG, "RESULT нет кадров: " + n);
        pres.dismiss();
        vd.release();
        reader.close();
        running = false;
        stopSelf();
    }

    static class Rows extends BaseAdapter {
        final Context c; final boolean shadows;
        Rows(Context c, boolean s) { this.c = c; shadows = s; }
        @Override public int getCount() { return 400; }
        @Override public Object getItem(int i) { return i; }
        @Override public long getItemId(int i) { return i; }
        @Override public View getView(int i, View v, ViewGroup p) {
            LinearLayout row;
            if (v == null) {
                row = new LinearLayout(c);
                row.setOrientation(LinearLayout.HORIZONTAL);
                row.setGravity(Gravity.CENTER_VERTICAL);
                row.setPadding(24, 12, 24, 12);
                View dot = new View(c);
                GradientDrawable g = new GradientDrawable();
                g.setShape(GradientDrawable.OVAL);
                g.setColor(Color.rgb(60 + (i * 37) % 160, 90 + (i * 53) % 150, 140 + (i * 29) % 100));
                dot.setBackground(g);
                if (shadows) dot.setElevation(8);
                row.addView(dot, new LinearLayout.LayoutParams(72, 72));
                LinearLayout col = new LinearLayout(c);
                col.setOrientation(LinearLayout.VERTICAL);
                col.setPadding(24, 0, 0, 0);
                TextView a = new TextView(c); a.setTextSize(18); a.setTag(1);
                TextView b = new TextView(c); b.setTextSize(13); b.setTag(2);
                col.addView(a); col.addView(b);
                row.addView(col, new LinearLayout.LayoutParams(-1, -2));
                row.setBackgroundColor(Color.WHITE);
                if (shadows) row.setElevation(4);
            } else row = (LinearLayout) v;
            ((TextView) row.findViewWithTag(1)).setText("Элемент списка " + i);
            ((TextView) row.findViewWithTag(2)).setText("Строка описания номер " + i + " — проверка плавности");
            return row;
        }
    }
}
