package com.zh960.bench;

import android.app.AlarmManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;
import android.os.IBinder;
import android.os.PowerManager;
import android.os.SystemClock;
import android.util.Log;

/**
 * Самопроверка сна и будильника (тег Zh960Sleep): ставит RTC_WAKEUP через --ei secs N; по срабатыванию пишет, сколько
 * времени прошло и сколько из него планшет спал, и держит его бодрствующим 10 минут, чтобы вернулась связь.
 * am startservice -n com.zh960.bench/.SleepTestService --ei secs 90
 */
public class SleepTestService extends Service {
    private static final String TAG = "Zh960Sleep";
    private static long setAt, awakeAt;

    @Override public IBinder onBind(Intent i) { return null; }

    @Override public int onStartCommand(Intent in, int flags, int id) {
        if (in != null && "fired".equals(in.getAction())) {
            PowerManager pm = (PowerManager) getSystemService(POWER_SERVICE);
            pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, TAG).acquire(600000);
            long total = SystemClock.elapsedRealtime() - setAt;
            long asleep = total - (SystemClock.uptimeMillis() - awakeAt);
            Log.i(TAG, "RESULT будильник через " + total / 1000 + " с, из них сон " + asleep / 1000 + " с");
        } else {
            int secs = in == null ? 90 : in.getIntExtra("secs", 90);
            PendingIntent pi = PendingIntent.getService(this, 0,
                    new Intent(this, SleepTestService.class).setAction("fired"), PendingIntent.FLAG_UPDATE_CURRENT);
            setAt = SystemClock.elapsedRealtime();
            awakeAt = SystemClock.uptimeMillis();
            ((AlarmManager) getSystemService(ALARM_SERVICE)).setExactAndAllowWhileIdle(
                    AlarmManager.RTC_WAKEUP, System.currentTimeMillis() + secs * 1000L, pi);
            Log.i(TAG, "будильник через " + secs + " с");
        }
        return START_STICKY;
    }
}
