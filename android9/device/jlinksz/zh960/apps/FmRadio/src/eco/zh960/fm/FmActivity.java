package eco.zh960.fm;

import android.app.Activity;
import android.os.Bundle;
import android.os.Handler;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.Socket;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.LinkedBlockingQueue;

/** FM-радио: клиент службы zh960-fm (127.0.0.1:10111). Антенна — провод наушников. */
public class FmActivity extends Activity {
    private static final String TAG = "Zh960Fm";
    private final LinkedBlockingQueue<String> out = new LinkedBlockingQueue<>();
    private final Handler ui = new Handler();
    private TextView big, info;
    private Button power;
    private LinearLayout stations;
    private Socket sock;
    private Thread writer;
    private boolean on;
    private double freq = 100.0;
    private int vol = 10;

    private final Runnable poll = new Runnable() {
        @Override
        public void run() {
            out.offer("status");
            ui.postDelayed(this, 2000);
        }
    };

    private Button button(LinearLayout row, String text, View.OnClickListener l) {
        Button b = new Button(this);
        b.setText(text);
        b.setTextSize(18);
        b.setMinHeight(120);
        b.setOnClickListener(l);
        row.addView(b, new LinearLayout.LayoutParams(0, -2, 1));
        return b;
    }

    private LinearLayout row(LinearLayout parent) {
        LinearLayout r = new LinearLayout(this);
        parent.addView(r);
        return r;
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(32, 32, 32, 32);
        big = new TextView(this);
        big.setTextSize(64);
        big.setGravity(Gravity.CENTER);
        box.addView(big);
        info = new TextView(this);
        info.setTextSize(18);
        info.setGravity(Gravity.CENTER);
        box.addView(info);
        LinearLayout r = row(box);
        button(r, "⏮ Поиск", v -> out.offer("seek -1"));
        button(r, "−0,1", v -> tune(freq - 0.1));
        button(r, "+0,1", v -> tune(freq + 0.1));
        button(r, "Поиск ⏭", v -> out.offer("seek 1"));
        r = row(box);
        button(r, "Тише", v -> out.offer("vol " + (vol - 1)));
        button(r, "Громче", v -> out.offer("vol " + (vol + 1)));
        button(r, "Все станции", v -> {
            info.setText("Ищу станции…");
            out.offer("scan");
        });
        power = button(row(box), "Включить", v -> out.offer(on ? "off" : String.format(Locale.US, "on %.2f", freq)));
        stations = new LinearLayout(this);
        stations.setOrientation(LinearLayout.VERTICAL);
        box.addView(stations);
        ScrollView sv = new ScrollView(this);
        sv.addView(box);
        setContentView(sv);
        show("");
        connect();
    }

    private void tune(double f) {
        out.offer(String.format(Locale.US, "tune %.2f", f));
    }

    private void connect() {
        writer = new Thread(() -> {
            try (Socket s = new Socket("127.0.0.1", 10111)) {
                sock = s;
                OutputStream os = s.getOutputStream();
                new Thread(() -> read(s)).start();
                while (!Thread.currentThread().isInterrupted()) {
                    os.write((out.take() + "\n").getBytes("US-ASCII"));
                    os.flush();
                }
            } catch (IOException e) {
                ui.post(() -> info.setText("Служба радио не отвечает: " + e.getMessage()));
            } catch (InterruptedException ignored) {
                // закрытие приложения
            }
        });
        writer.start();
        ui.post(poll);
    }

    private void read(Socket s) {
        try {
            BufferedReader in = new BufferedReader(new InputStreamReader(s.getInputStream(), "UTF-8"));
            String line;
            while ((line = in.readLine()) != null) {
                final String l = line;
                ui.post(() -> reply(l));
            }
        } catch (IOException ignored) {
            // соединение закрыто
        }
    }

    private void reply(String line) {
        if (line.startsWith("S ")) {
            Map<String, String> v = new HashMap<>();
            for (String p : line.substring(2).split(" ")) {
                String[] kv = p.split("=");
                if (kv.length == 2) v.put(kv[0], kv[1]);
            }
            boolean was = on;
            on = "1".equals(v.get("on"));
            freq = Double.parseDouble(v.get("freq"));
            vol = Integer.parseInt(v.get("vol"));
            if (on != was) Log.i(TAG, line);
            String text = on ? "Сигнал " + v.get("rssi") + " дБм, " + ("1".equals(v.get("stereo")) ? "стерео" : "моно")
                    : "Выключено";
            text += ", громкость " + vol + " из 15";
            if (!"1".equals(v.get("hp"))) text += "\nВставьте наушники: их провод — антенна";
            show(text);
        } else if (line.startsWith("L")) {
            Log.i(TAG, line);
            stations.removeAllViews();
            LinearLayout r = null;
            int n = 0;
            for (String item : line.substring(1).trim().split(" ")) {
                if (item.isEmpty()) continue;
                final String f = item.split(":")[0];
                if (n++ % 4 == 0) r = row(stations);
                button(r, f, x -> out.offer("tune " + f));
            }
        } else if (line.startsWith("E ")) {
            info.setText("Ошибка: " + line.substring(2));
        }
    }

    private void show(String text) {
        big.setText(String.format(Locale.US, "%.2f МГц", freq));
        power.setText(on ? "Выключить" : "Включить");
        info.setText(text);
    }

    @Override
    protected void onDestroy() {
        ui.removeCallbacks(poll);
        writer.interrupt();
        try {
            if (sock != null) sock.close();   // служба выключит радио
        } catch (IOException ignored) {
            // уже закрыт
        }
        super.onDestroy();
    }
}
