package com.zh960.bench;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.Service;
import android.content.Intent;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.AudioTrack;
import android.media.MediaRecorder;
import android.os.IBinder;
import android.util.Log;

/**
 * Самопроверка звука через HAL без участия человека: пишет микрофоном тишину, затем тон 1 кГц из динамика,
 * и сравнивает амплитуду на 1 кГц (тег Zh960Audio). Запуск (служба переднего плана, иначе микрофон молчит):
 *   pm grant com.zh960.bench android.permission.RECORD_AUDIO
 *   am start-foreground-service -n com.zh960.bench/.AudioTestService
 */
public class AudioTestService extends Service {
    private static final String TAG = "Zh960Audio";
    private static final int RATE = 48000;

    @Override public IBinder onBind(Intent i) { return null; }

    @Override public int onStartCommand(Intent in, int flags, int id) {
        NotificationManager nm = (NotificationManager) getSystemService(NOTIFICATION_SERVICE);
        nm.createNotificationChannel(new NotificationChannel("test", "Проверка звука", NotificationManager.IMPORTANCE_LOW));
        startForeground(1, new Notification.Builder(this, "test").setSmallIcon(android.R.drawable.ic_media_play)
                .setContentTitle("Проверка звука").build());
        new Thread(new Runnable() {
            @Override public void run() {
                try {
                    test();
                } catch (Exception e) {
                    Log.e(TAG, "RESULT ошибка", e);
                }
                stopForeground(true);
                stopSelf();
            }
        }).start();
        return START_NOT_STICKY;
    }

    private void test() throws InterruptedException {
        AudioManager am = (AudioManager) getSystemService(AUDIO_SERVICE);
        int old = am.getStreamVolume(AudioManager.STREAM_MUSIC);
        am.setStreamVolume(AudioManager.STREAM_MUSIC, am.getStreamMaxVolume(AudioManager.STREAM_MUSIC) * 2 / 3, 0);
        short[] tone = new short[RATE * 2];
        for (int i = 0; i < tone.length; i++) tone[i] = (short) (12000 * Math.sin(2 * Math.PI * 1000 * i / RATE));
        AudioTrack t = new AudioTrack(AudioManager.STREAM_MUSIC, RATE, AudioFormat.CHANNEL_OUT_MONO,
                AudioFormat.ENCODING_PCM_16BIT, tone.length * 2, AudioTrack.MODE_STATIC);
        t.write(tone, 0, tone.length);
        int min = AudioRecord.getMinBufferSize(RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
        AudioRecord r = new AudioRecord(MediaRecorder.AudioSource.MIC, RATE, AudioFormat.CHANNEL_IN_MONO,
                AudioFormat.ENCODING_PCM_16BIT, Math.max(min, RATE));
        try {
            r.startRecording();
            record(r, RATE / 2);                       // переходный процесс АЦП
            double[] quiet = measure(record(r, RATE));
            t.play();
            record(r, RATE / 4);
            double[] loud = measure(record(r, RATE));
            Log.i(TAG, String.format("RESULT тишина: rms=%.0f 1кГц=%.1f; тон: rms=%.0f 1кГц=%.1f",
                    quiet[0], quiet[1], loud[0], loud[1]));
        } finally {
            r.release();
            t.release();
            am.setStreamVolume(AudioManager.STREAM_MUSIC, old, 0);
        }
    }

    private static short[] record(AudioRecord r, int n) {
        short[] b = new short[n];
        for (int got = 0; got < n; ) {
            int k = r.read(b, got, n - got);
            if (k <= 0) break;
            got += k;
        }
        return b;
    }

    /** СКЗ и амплитуда составляющей 1 кГц (алгоритм Гёрцеля). */
    private static double[] measure(short[] x) {
        double sum = 0, s1 = 0, s2 = 0, c = 2 * Math.cos(2 * Math.PI * 1000 / RATE);
        for (short v : x) {
            sum += (double) v * v;
            double s = v + c * s1 - s2;
            s2 = s1;
            s1 = s;
        }
        return new double[] {Math.sqrt(sum / x.length), 2 * Math.sqrt(Math.max(0, s1 * s1 + s2 * s2 - c * s1 * s2)) / x.length};
    }
}
