package com.yena.babymonitor;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;
import android.os.IBinder;
import org.json.JSONArray;
import org.json.JSONObject;

/** Keeps checking for new events while the app is in the background. */
public class AlertService extends Service {
    private volatile boolean running;
    private boolean wasStale = false;

    @Override public int onStartCommand(Intent i, int flags, int startId) {
        NotificationManager nm = getSystemService(NotificationManager.class);
        nm.createNotificationChannel(new NotificationChannel("watch", "Monitoring",
                NotificationManager.IMPORTANCE_LOW));
        nm.createNotificationChannel(new NotificationChannel("alert", "Baby alerts",
                NotificationManager.IMPORTANCE_HIGH));
        startForeground(1, build("watch", "Baby Monitor", "Watching for alerts"));
        if (!running) {
            running = true;
            new Thread(this::loop).start();
        }
        return START_STICKY;
    }

    private void loop() {
        while (running) {
            try {
                check();
            } catch (Exception ignored) {
                // server unreachable: the screen shows OFFLINE; try again
            }
            try { Thread.sleep(3000); } catch (InterruptedException e) { return; }
        }
    }

    private void check() throws Exception {
        JSONArray events = new JSONArray(Api.call(this, "/events", null));
        int seen = Api.prefs(this).getInt("seen", -1), newest = Math.max(seen, 0);
        for (int i = events.length() - 1; i >= 0; i--) {
            JSONObject e = events.getJSONObject(i);
            int id = e.getInt("id");
            newest = Math.max(newest, id);
            if (seen >= 0 && id > seen && e.isNull("ack")) {
                String kind = e.getString("kind");
                notify(100 + id, kind.equals("cry") ? "Baby may be crying" : "Monitor alert: " + kind);
            }
        }
        Api.prefs(this).edit().putInt("seen", newest).apply();

        JSONObject d = new JSONArray(Api.call(this, "/status", null)).optJSONObject(0);
        boolean stale = d != null && d.optBoolean("stale");
        if (stale && !wasStale) notify(2, "Monitor board is offline");
        wasStale = stale;
    }

    private void notify(int id, String text) {
        getSystemService(NotificationManager.class).notify(id, build("alert", text, "Open to check"));
    }

    private Notification build(String channel, String title, String text) {
        PendingIntent open = PendingIntent.getActivity(this, 0,
                new Intent(this, MainActivity.class), PendingIntent.FLAG_IMMUTABLE);
        return new Notification.Builder(this, channel)
                .setSmallIcon(android.R.drawable.ic_dialog_alert)
                .setContentTitle(title).setContentText(text).setContentIntent(open).build();
    }

    @Override public void onDestroy() { running = false; }
    @Override public IBinder onBind(Intent i) { return null; }
}

