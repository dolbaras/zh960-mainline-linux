package com.zh960.bench;

import android.app.Service;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanResult;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.Handler;
import android.os.IBinder;
import android.util.Log;

import java.util.HashSet;
import java.util.Set;

/**
 * Самопроверка Bluetooth: 12 с классического поиска и BLE-сканирования, в журнал (тег Zh960Bt) — только число
 * найденных устройств. Запуск: pm grant com.zh960.bench android.permission.ACCESS_COARSE_LOCATION;
 * am startservice -n com.zh960.bench/.BtTestService
 */
public class BtTestService extends Service {
    private static final String TAG = "Zh960Bt";
    private final Set<String> classic = new HashSet<>();
    private final Set<String> le = new HashSet<>();
    private boolean running;

    private final BroadcastReceiver found = new BroadcastReceiver() {
        @Override public void onReceive(Context c, Intent i) {
            BluetoothDevice d = i.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE);
            if (d != null) classic.add(d.getAddress());
        }
    };
    private final ScanCallback scan = new ScanCallback() {
        @Override public void onScanResult(int type, ScanResult r) {
            le.add(r.getDevice().getAddress());
        }
    };

    @Override public IBinder onBind(Intent i) { return null; }

    @Override public int onStartCommand(Intent in, int flags, int id) {
        final BluetoothAdapter a = BluetoothAdapter.getDefaultAdapter();
        if (running) return START_NOT_STICKY;
        if (a == null || !a.isEnabled()) {
            Log.i(TAG, "RESULT Bluetooth выключен");
            stopSelf();
            return START_NOT_STICKY;
        }
        running = true;
        registerReceiver(found, new IntentFilter(BluetoothDevice.ACTION_FOUND));
        a.getBluetoothLeScanner().startScan(scan);
        final boolean started = a.startDiscovery();
        new Handler().postDelayed(new Runnable() {
            @Override public void run() {
                a.cancelDiscovery();
                a.getBluetoothLeScanner().stopScan(scan);
                unregisterReceiver(found);
                Log.i(TAG, "RESULT поиск запущен=" + started + " классических=" + classic.size() + " BLE=" + le.size());
                running = false;
                stopSelf();
            }
        }, 12000);
        return START_NOT_STICKY;
    }
}
