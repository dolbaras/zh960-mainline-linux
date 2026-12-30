package eco.zh960.gpstest;

import android.Manifest;
import android.app.Activity;
import android.content.pm.PackageManager;
import android.location.GnssStatus;
import android.location.Location;
import android.location.LocationListener;
import android.location.LocationManager;
import android.os.Bundle;
import android.os.SystemClock;
import android.util.Log;
import android.view.WindowManager;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.Locale;

/** Проверка GPS: спутники с уровнем сигнала и координаты. */
public class GpsActivity extends Activity implements LocationListener {
    private static final String TAG = "Zh960Gps";
    private LocationManager lm;
    private TextView text;
    private long started;
    private String sats = "ждём данные от GPS…", pos = "координат пока нет";
    private int reports;

    private final GnssStatus.Callback status = new GnssStatus.Callback() {
        @Override
        public void onSatelliteStatusChanged(GnssStatus s) {
            StringBuilder b = new StringBuilder();
            int used = 0;
            for (int i = 0; i < s.getSatelliteCount(); i++) {
                if (s.usedInFix(i)) used++;
                b.append(String.format(Locale.US, "  %s %3d: %2.0f дБГц%s\n", name(s.getConstellationType(i)),
                        s.getSvid(i), s.getCn0DbHz(i), s.usedInFix(i) ? "  *" : ""));
            }
            sats = "Спутников видно: " + s.getSatelliteCount() + ", в решении: " + used + "\n" + b;
            if (reports++ % 10 == 0) Log.i(TAG, "satellites=" + s.getSatelliteCount() + " used=" + used);
            show();
        }

        @Override
        public void onFirstFix(int ms) {
            Log.i(TAG, "first fix ms=" + ms);
        }
    };

    private static String name(int c) {
        switch (c) {
            case GnssStatus.CONSTELLATION_GPS: return "GPS    ";
            case GnssStatus.CONSTELLATION_GLONASS: return "ГЛОНАСС";
            case GnssStatus.CONSTELLATION_BEIDOU: return "BeiDou ";
            case GnssStatus.CONSTELLATION_GALILEO: return "Galileo";
            case GnssStatus.CONSTELLATION_SBAS: return "SBAS   ";
            default: return "другой ";
        }
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        text = new TextView(this);
        text.setTextSize(18);
        text.setPadding(24, 24, 24, 24);
        ScrollView sv = new ScrollView(this);
        sv.addView(text);
        setContentView(sv);
        lm = getSystemService(LocationManager.class);
        if (checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) != PackageManager.PERMISSION_GRANTED)
            requestPermissions(new String[] {Manifest.permission.ACCESS_FINE_LOCATION}, 1);
        else
            begin();
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] p, int[] r) {
        if (r.length > 0 && r[0] == PackageManager.PERMISSION_GRANTED) begin();
        else text.setText("Нет разрешения на местоположение.");
    }

    private void begin() {
        started = SystemClock.elapsedRealtime();
        try {
            lm.registerGnssStatusCallback(status);
            lm.requestLocationUpdates(LocationManager.GPS_PROVIDER, 1000, 0, this);
        } catch (SecurityException | IllegalArgumentException e) {
            sats = "Ошибка: " + e.getMessage();
        }
        show();
    }

    private void show() {
        long s = (SystemClock.elapsedRealtime() - started) / 1000;
        boolean on = lm.isProviderEnabled(LocationManager.GPS_PROVIDER);
        text.setText((on ? "" : "Включите местоположение в настройках.\n\n")
                + "Прошло: " + s + " с\n\n" + pos + "\n\n" + sats);
    }

    @Override
    public void onLocationChanged(Location l) {
        pos = String.format(Locale.US, "Широта %.6f\nДолгота %.6f\nТочность %.0f м, высота %.0f м, скорость %.1f м/с",
                l.getLatitude(), l.getLongitude(), l.getAccuracy(), l.getAltitude(), l.getSpeed());
        Log.i(TAG, "fix acc=" + l.getAccuracy());
        show();
    }

    @Override public void onStatusChanged(String p, int s, Bundle b) { }
    @Override public void onProviderEnabled(String p) { show(); }
    @Override public void onProviderDisabled(String p) { show(); }

    @Override
    protected void onDestroy() {
        lm.removeUpdates(this);
        lm.unregisterGnssStatusCallback(status);
        super.onDestroy();
    }
}
