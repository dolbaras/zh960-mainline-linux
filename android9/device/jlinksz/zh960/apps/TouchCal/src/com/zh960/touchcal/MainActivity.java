package com.zh960.touchcal;

import android.app.Activity;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RectF;
import android.os.Bundle;
import android.os.SystemProperties;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;

import java.util.ArrayList;
import java.util.Locale;

/**
 * Калибровка тачскрина ZH960. Работает в родной (портретной) ориентации панели: координаты касаний,
 * нормированные на размер экрана, сравниваются с положением крестов; по ним строится аффинная матрица
 * u' = a*u + b*v + c, v' = d*u + e*v + f (коэффициенты в 1/10000), которую применяет ядро (silead.calib).
 * На время прогона матрица сбрасывается в единичную (измеряются «сырые» значения), по окончании —
 * применяется новая; «Сохранить» кладёт её в persist.zh960.touchcal (читает zh960_touchcal.sh при загрузке).
 */
public class MainActivity extends Activity {
    static final String TAG = "Zh960TouchCal";
    static final String IDENT = "10000,0,0,0,10000,0,0,0,0,0,0,0";
    static final long HOLD_MS = 450;      // сколько держать палец на кресте при калибровке
    static final long SKIP_MS = 150;      // начало касания (палец «садится») в усреднение не берём

    // сетка целей: доли ширины/высоты
    static final double[] GX = { 0.06, 0.28, 0.5, 0.72, 0.94 };
    static final double[] GY = { 0.04, 0.17, 0.31, 0.44, 0.57, 0.70, 0.83, 0.96 };
    // проверочные точки (другие места экрана)
    static final double[][] VERIFY = { { 0.25, 0.1 }, { 0.75, 0.1 }, { 0.25, 0.5 }, { 0.75, 0.5 },
            { 0.25, 0.9 }, { 0.75, 0.9 }, { 0.03, 0.5 }, { 0.97, 0.5 }, { 0.5, 0.02 }, { 0.5, 0.98 } };

    static final int INTRO = 0, COLLECT = 1, RESULT = 2, VERIFY_PHASE = 3, VERIFY_RESULT = 4, DONE = 5;

    CalView view;
    int seq;
    boolean saved;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        view = new CalView(this);
        setContentView(view);
        hideBars();
    }

    void hideBars() {
        view.setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
    }

    @Override
    public void onWindowFocusChanged(boolean f) {
        super.onWindowFocusChanged(f);
        if (f)
            hideBars();
    }

    /** применить матрицу временно (без сохранения) */
    void apply(String m) {
        try {
            SystemProperties.set("sys.zh960.touchcal.apply", (++seq) + " " + m);
        } catch (Exception e) {
            Log.e(TAG, "setprop apply: " + e);
        }
        try {
            Thread.sleep(400);
        } catch (InterruptedException ignored) {
        }
    }

    void save(String m) {
        try {
            SystemProperties.set("persist.zh960.touchcal", m);
        } catch (Exception e) {
            Log.e(TAG, "setprop persist: " + e);
        }
        apply(m);
        saved = true;
    }

    /** вернуть сохранённую (или заводскую) матрицу */
    void restore() {
        apply("restore");
    }

    @Override
    protected void onPause() {
        super.onPause();
        if (!saved)
            restore();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (view != null)
            view.onResumed();
    }

    // ------------------------------------------------------------------------------------------

    class CalView extends View {
        final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        int phase = INTRO;
        int idx;
        final ArrayList<double[]> meas = new ArrayList<>();   // {u_meas, v_meas, u_target, v_target}
        final ArrayList<double[]> vmeas = new ArrayList<>();
        final ArrayList<double[]> samples = new ArrayList<>();
        double[] fit;                // a b c d e f (двойные)
        String fitStr;
        double errBeforeMean, errBeforeMax, errAfterMean, errAfterMax;
        double verMean, verMax;
        float W, H;
        final RectF btn1 = new RectF(), btn2 = new RectF(), btn3 = new RectF();
        String msg = "";

        CalView(Context c) {
            super(c);
        }

        void onResumed() {
            if (phase == COLLECT || phase == VERIFY_PHASE) {
                // вернулись из фона — начать заново
                phase = INTRO;
                meas.clear();
                vmeas.clear();
                invalidate();
            }
        }

        double[] target(int i) {
            int nx = GX.length;
            return new double[] { GX[i % nx], GY[i / nx] };
        }

        int nTargets() {
            return GX.length * GY.length;
        }

        void startCollect() {
            meas.clear();
            idx = 0;
            saved = false;
            apply(IDENT);
            phase = COLLECT;
            invalidate();
        }

        void startVerify() {
            vmeas.clear();
            idx = 0;
            phase = VERIFY_PHASE;
            invalidate();
        }

        @Override
        protected void onSizeChanged(int w, int h, int ow, int oh) {
            DisplayMetrics dm = new DisplayMetrics();
            getDisplay().getRealMetrics(dm);
            W = dm.widthPixels;
            H = dm.heightPixels;
        }

        @Override
        protected void onDraw(Canvas c) {
            W = getWidth();
            H = getHeight();
            c.drawColor(Color.BLACK);
            p.setStyle(Paint.Style.FILL);
            p.setColor(Color.WHITE);
            p.setTextAlign(Paint.Align.CENTER);
            p.setTextSize(W / 22);
            switch (phase) {
            case INTRO:
                text(c, "Калибровка тачскрина", H * 0.12f, W / 16);
                text(c, "Касайтесь кончиком пальца центра", H * 0.22f, W / 24);
                text(c, "каждого креста и отпускайте.", H * 0.26f, W / 24);
                text(c, "Всего " + nTargets() + " точек (палец держать ~0,5 с), затем проверка.", H * 0.32f, W / 28);
                String cur = SystemProperties.get("persist.zh960.touchcal", "");
                text(c, "Сохранённая матрица: " + (cur.isEmpty() ? "заводская" : cur), H * 0.42f, W / 34);
                button(c, btn1, "Начать", H * 0.55f);
                button(c, btn2, "Сбросить на заводскую", H * 0.67f);
                button(c, btn3, "Выход", H * 0.79f);
                text(c, msg, H * 0.9f, W / 28);
                break;
            case COLLECT:
            case VERIFY_PHASE: {
                double[] t = phase == COLLECT ? target(idx) : VERIFY[idx];
                int n = phase == COLLECT ? nTargets() : VERIFY.length;
                float x = (float) (t[0] * W), y = (float) (t[1] * H);
                p.setColor(0x55FFFFFF);
                for (int i = 0; i < idx; i++) {
                    double[] d = phase == COLLECT ? target(i) : VERIFY[i];
                    c.drawCircle((float) (d[0] * W), (float) (d[1] * H), 6, p);
                }
                p.setColor(Color.RED);
                p.setStyle(Paint.Style.STROKE);
                p.setStrokeWidth(3);
                c.drawLine(x - 40, y, x + 40, y, p);
                c.drawLine(x, y - 40, x, y + 40, p);
                c.drawCircle(x, y, 18, p);
                p.setStyle(Paint.Style.FILL);
                p.setColor(Color.WHITE);
                text(c, (phase == COLLECT ? "Точка " : "Проверка ") + (idx + 1) + " из " + n, H * 0.5f - 80, W / 26);
                if (phase == COLLECT) {
                    text(c, tooShort ? "Держите палец дольше!" : "Прижмите палец и держите, пока круг не заполнится",
                            H * 0.5f - 30, W / 34);
                    if (!samples.isEmpty()) {
                        double[] last = samples.get(samples.size() - 1);
                        float fr = (float) Math.min(1.0, last[2] / (double) HOLD_MS);
                        p.setStyle(Paint.Style.STROKE);
                        p.setStrokeWidth(8);
                        p.setColor(Color.GREEN);
                        c.drawArc(x - 34, y - 34, x + 34, y + 34, -90, 360 * fr, false, p);
                        p.setStyle(Paint.Style.FILL);
                    }
                } else {
                    text(c, "Коснитесь креста обычным касанием", H * 0.5f - 30, W / 34);
                }
                break;
            }
            case RESULT:
                text(c, "Матрица рассчитана", H * 0.1f, W / 16);
                text(c, String.format(Locale.US, "Ошибка до:    средняя %.1f px, макс. %.1f px", errBeforeMean, errBeforeMax),
                        H * 0.2f, W / 30);
                text(c, String.format(Locale.US, "Ошибка после: средняя %.1f px, макс. %.1f px", errAfterMean, errAfterMax),
                        H * 0.25f, W / 30);
                text(c, String.format(Locale.US, "Модель: %s (LOO: аффинная %.1f, квадр. %.1f px)", modelName, modelAffLoo,
                        modelQuadLoo), H * 0.31f, W / 34);
                text(c, "Матрица уже применена: проверьте её.", H * 0.38f, W / 28);
                button(c, btn1, "Проверить", H * 0.5f);
                button(c, btn2, "Сохранить", H * 0.62f);
                button(c, btn3, "Заново", H * 0.74f);
                break;
            case VERIFY_RESULT:
                text(c, "Проверка", H * 0.1f, W / 16);
                text(c, String.format(Locale.US, "Ошибка: средняя %.1f px, макс. %.1f px", verMean, verMax), H * 0.2f,
                        W / 28);
                text(c, "(10 точек, включая края)", H * 0.25f, W / 34);
                button(c, btn1, "Сохранить", H * 0.45f);
                button(c, btn2, "Заново", H * 0.57f);
                button(c, btn3, "Отмена (прежняя)", H * 0.69f);
                break;
            case DONE:
                text(c, "Сохранено", H * 0.2f, W / 12);
                text(c, fitStr, H * 0.3f, W / 34);
                text(c, "Матрица применяется при каждой загрузке.", H * 0.36f, W / 30);
                button(c, btn1, "Готово", H * 0.5f);
                break;
            }
        }

        void text(Canvas c, String s, float y, float size) {
            p.setTextSize(size);
            p.setColor(Color.WHITE);
            c.drawText(s, W / 2, y, p);
        }

        void button(Canvas c, RectF r, String s, float cy) {
            float w = W * 0.7f, h = H * 0.07f;
            r.set(W / 2 - w / 2, cy - h / 2, W / 2 + w / 2, cy + h / 2);
            p.setColor(0xFF2060C0);
            c.drawRoundRect(r, 16, 16, p);
            p.setColor(Color.WHITE);
            p.setTextSize(W / 24);
            c.drawText(s, W / 2, cy + W / 70, p);
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (phase == COLLECT || phase == VERIFY_PHASE)
                return collectTouch(e);
            if (e.getActionMasked() != MotionEvent.ACTION_UP)
                return true;
            float x = e.getRawX(), y = e.getRawY();
            switch (phase) {
            case INTRO:
                if (btn1.contains(x, y))
                    startCollect();
                else if (btn2.contains(x, y)) {
                    SystemProperties.set("persist.zh960.touchcal", "");
                    restore();
                    msg = "Сброшено на заводскую";
                    invalidate();
                } else if (btn3.contains(x, y))
                    finish();
                break;
            case RESULT:
                if (btn1.contains(x, y))
                    startVerify();
                else if (btn2.contains(x, y)) {
                    save(fitStr);
                    phase = DONE;
                    invalidate();
                } else if (btn3.contains(x, y))
                    startCollect();
                break;
            case VERIFY_RESULT:
                if (btn1.contains(x, y)) {
                    save(fitStr);
                    phase = DONE;
                    invalidate();
                } else if (btn2.contains(x, y))
                    startCollect();
                else if (btn3.contains(x, y)) {
                    restore();
                    phase = INTRO;
                    invalidate();
                }
                break;
            case DONE:
                if (btn1.contains(x, y))
                    finish();
                break;
            }
            return true;
        }

        long downT;
        boolean tooShort;

        boolean collectTouch(MotionEvent e) {
            switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                samples.clear();
                downT = e.getEventTime();
                tooShort = false;
                // fall through
            case MotionEvent.ACTION_MOVE:
                for (int h = 0; h < e.getHistorySize(); h++)
                    samples.add(new double[] { e.getHistoricalX(0, h), e.getHistoricalY(0, h),
                            e.getHistoricalEventTime(h) - downT });
                samples.add(new double[] { e.getX(), e.getY(), e.getEventTime() - downT });
                if (phase == COLLECT)
                    invalidate();   // кольцо удержания
                break;
            case MotionEvent.ACTION_UP:
                samples.add(new double[] { e.getX(), e.getY(), e.getEventTime() - downT });
                finishPoint();
                break;
            case MotionEvent.ACTION_CANCEL:
                samples.clear();
                break;
            }
            return true;
        }

        void finishPoint() {
            int n = samples.size();
            double su = 0, sv = 0;
            int cnt = 0;
            long dur = n > 0 ? (long) samples.get(n - 1)[2] : 0;
            if (phase == COLLECT) {
                // калибровка: палец держать HOLD_MS, усредняем всё после SKIP_MS
                if (dur < HOLD_MS) {
                    samples.clear();
                    tooShort = true;
                    invalidate();
                    return;
                }
                for (double[] q : samples)
                    if (q[2] >= SKIP_MS) {
                        su += q[0];
                        sv += q[1];
                        cnt++;
                    }
            } else {
                // проверка: обычное короткое касание, как в жизни (отбрасываем «посадку» и «отрыв», если отсчётов много)
                if (n < 2) {
                    samples.clear();
                    return;
                }
                int a = n > 12 ? 4 : 0, z = n > 12 ? n - 3 : n;
                for (int i = a; i < z; i++) {
                    su += samples.get(i)[0];
                    sv += samples.get(i)[1];
                    cnt++;
                }
            }
            if (cnt == 0) {
                samples.clear();
                return;
            }
            double u = su / cnt / W, v = sv / cnt / H;
            double[] tg = phase == COLLECT ? target(idx) : VERIFY[idx];
            Log.i(TAG, String.format(Locale.US, "%s %d: цель %.0f,%.0f  измерено %.1f,%.1f px  (%d отсчётов, %d мс, экран %.0fx%.0f)",
                    phase == COLLECT ? "точка" : "проверка", idx, tg[0] * W, tg[1] * H, u * W, v * H, cnt, dur, W, H));
            csv(String.format(Locale.US, "%s,%d,%.1f,%.1f,%.2f,%.2f,%d,%d", phase == COLLECT ? "cal" : "ver", idx,
                    tg[0] * W, tg[1] * H, u * W, v * H, cnt, dur));
            samples.clear();
            if (phase == COLLECT) {
                meas.add(new double[] { u, v, tg[0], tg[1] });
                idx++;
                if (idx >= nTargets())
                    computeFit();
            } else {
                vmeas.add(new double[] { u, v, tg[0], tg[1] });
                idx++;
                if (idx >= VERIFY.length) {
                    double sm = 0, mx = 0;
                    for (double[] m : vmeas) {
                        double d = err(m);
                        sm += d;
                        mx = Math.max(mx, d);
                    }
                    verMean = sm / vmeas.size();
                    verMax = mx;
                    Log.i(TAG, String.format(Locale.US, "проверка: средняя %.1f макс %.1f px", verMean, verMax));
                    csv(String.format(Locale.US, "verstat,,,,%.2f,%.2f,,", verMean, verMax));
                    phase = VERIFY_RESULT;
                }
            }
            invalidate();
        }

        /** CSV для разбора на ПК: /sdcard/zh960-touchcal.csv (cal/ver: цель и измерение в px, отсчётов, длительность) */
        void csv(String line) {
            try (java.io.FileWriter w = new java.io.FileWriter("/sdcard/zh960-touchcal.csv", true)) {
                w.write(line + "\n");
            } catch (Exception ex) {
                Log.w(TAG, "csv: " + ex);
            }
        }

        double err(double[] m) {
            double du = (m[0] - m[2]) * W, dv = (m[1] - m[3]) * H;
            return Math.sqrt(du * du + dv * dv);
        }

        // базисы: аффинный (1,u,v) и квадратичный (1,u,v,u²,uv,v²)
        double[] basis(double u, double v, int k) {
            return k == 3 ? new double[] { u, v, 1 } : new double[] { u, v, 1, u * u, u * v, v * v };
        }

        /** МНК: t = sum(p_i * basis_i); skip — индекс исключаемого измерения (для leave-one-out), -1 — все */
        double[] lsq(int k, int tk, int skip) {
            double[][] A = new double[k][k + 1];
            for (int mi = 0; mi < meas.size(); mi++) {
                if (mi == skip)
                    continue;
                double[] m = meas.get(mi);
                double[] r = basis(m[0], m[1], k);
                for (int i = 0; i < k; i++) {
                    for (int j = 0; j < k; j++)
                        A[i][j] += r[i] * r[j];
                    A[i][k] += r[i] * m[tk];
                }
            }
            for (int i = 0; i < k; i++)
                A[i][i] += 1e-9;
            for (int i = 0; i < k; i++) {
                int piv = i;
                for (int r = i + 1; r < k; r++)
                    if (Math.abs(A[r][i]) > Math.abs(A[piv][i]))
                        piv = r;
                double[] t = A[i];
                A[i] = A[piv];
                A[piv] = t;
                for (int r = 0; r < k; r++) {
                    if (r == i)
                        continue;
                    double f = A[r][i] / A[i][i];
                    for (int j = i; j <= k; j++)
                        A[r][j] -= f * A[i][j];
                }
            }
            double[] x = new double[k];
            for (int i = 0; i < k; i++)
                x[i] = A[i][k] / A[i][i];
            return x;
        }

        double[] eval(double[] pu, double[] pv, double u, double v, int k) {
            double[] b = basis(u, v, k);
            double ru = 0, rv = 0;
            for (int i = 0; i < k; i++) {
                ru += pu[i] * b[i];
                rv += pv[i] * b[i];
            }
            return new double[] { ru, rv };
        }

        /** средняя ошибка (px) при leave-one-out и по всем точкам для модели с k параметрами на ось */
        double[] score(int k) {
            double loo = 0, all = 0, mx = 0;
            double[] pu = lsq(k, 2, -1), pv = lsq(k, 3, -1);
            int n = meas.size();
            for (int i = 0; i < n; i++) {
                double[] m = meas.get(i);
                double[] ou = lsq(k, 2, i), ov = lsq(k, 3, i);
                double[] r = eval(ou, ov, m[0], m[1], k);
                loo += Math.hypot((r[0] - m[2]) * W, (r[1] - m[3]) * H);
                r = eval(pu, pv, m[0], m[1], k);
                double d = Math.hypot((r[0] - m[2]) * W, (r[1] - m[3]) * H);
                all += d;
                mx = Math.max(mx, d);
            }
            return new double[] { loo / n, all / n, mx };
        }

        String coef(int k) {
            double[] pu = lsq(k, 2, -1), pv = lsq(k, 3, -1);
            // порядок для ядра: a b c d e f g h k l m n; наш базис: u v 1 [uu uv vv]
            double[] c = new double[12];
            c[0] = pu[0]; c[1] = pu[1]; c[2] = pu[2];
            c[3] = pv[0]; c[4] = pv[1]; c[5] = pv[2];
            if (k == 6) {
                c[6] = pu[3]; c[7] = pu[4]; c[8] = pu[5];
                c[9] = pv[3]; c[10] = pv[4]; c[11] = pv[5];
            }
            StringBuilder sb = new StringBuilder();
            for (int i = 0; i < 12; i++) {
                if (i > 0)
                    sb.append(',');
                sb.append(Math.round(c[i] * 10000));
            }
            return sb.toString();
        }

        double modelLoo, modelAffLoo, modelQuadLoo;
        String modelName = "";

        void computeFit() {
            int n = meas.size();
            double sb = 0, mb = 0;
            for (double[] m : meas) {
                double d = err(m);
                sb += d;
                mb = Math.max(mb, d);
            }
            errBeforeMean = sb / n;
            errBeforeMax = mb;
            double[] sa = score(3), sq = score(6);
            modelAffLoo = sa[0];
            modelQuadLoo = sq[0];
            boolean quad = sq[0] < sa[0] * 0.93;   // квадратичная — только если заметно лучше по leave-one-out
            double[] s = quad ? sq : sa;
            modelName = quad ? "квадратичная" : "аффинная";
            errAfterMean = s[1];
            errAfterMax = s[2];
            fitStr = coef(quad ? 6 : 3);
            Log.i(TAG, "матрица " + fitStr + String.format(Locale.US,
                    " модель %s; до %.1f/%.1f после %.1f/%.1f px; LOO аффинная %.1f, квадратичная %.1f", modelName,
                    errBeforeMean, errBeforeMax, errAfterMean, errAfterMax, sa[0], sq[0]));
            csv(String.format(Locale.US, "fit,%s,%s,,%.2f,%.2f,%.2f,%.2f", modelName, fitStr.replace(',', ';'), sa[0], sq[0],
                    errBeforeMean, errAfterMean));
            apply(fitStr);
            phase = RESULT;
        }
    }
}
