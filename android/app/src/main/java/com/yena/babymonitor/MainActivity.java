package com.yena.babymonitor;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;
import org.json.JSONArray;
import org.json.JSONObject;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.List;
import java.util.Locale;

public class MainActivity extends Activity {
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final SimpleDateFormat clock = new SimpleDateFormat("MMM d HH:mm:ss", Locale.US);
    private TextView status;
    private EditText search;
    private ArrayAdapter<String> adapter;
    private final List<String> rows = new ArrayList<>();
    private final List<Integer> ids = new ArrayList<>();   // event id, or -1
    private JSONArray events = new JSONArray(), history = new JSONArray();
    private String lastUpdate = "never";
    private boolean showReadings = false, busy = false, visible = false;

    private final Runnable poll = new Runnable() {
        public void run() {
            refresh();
            if (visible) ui.postDelayed(this, 3000);
        }
    };

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        LinearLayout outer = new LinearLayout(this);
        outer.setFitsSystemWindows(true);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(32, 32, 32, 32);
        outer.addView(root, new LinearLayout.LayoutParams(-1, -1));

        status = new TextView(this);
        status.setTextSize(20);
        status.setText("Tap Connection to set the server");
        root.addView(status);
        button(root, "Connection", this::connectionDialog);
        button(root, "Alert settings", this::showSettings);
        button(root, "Switch: events / readings", () -> { showReadings = !showReadings; redraw(); });

        search = new EditText(this);
        search.setHint("Search history");
        search.setSingleLine(true);
        search.addTextChangedListener(new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int a, int c, int d) {}
            public void onTextChanged(CharSequence s, int a, int c, int d) { redraw(); }
            public void afterTextChanged(Editable e) {}
        });
        root.addView(search);

        ListView list = new ListView(this);
        adapter = new ArrayAdapter<>(this, android.R.layout.simple_list_item_1, rows);
        list.setAdapter(adapter);
        list.setOnItemClickListener((p, v, pos, id) -> acknowledge(ids.get(pos)));
        root.addView(list, new LinearLayout.LayoutParams(-1, 0, 1));
        setContentView(outer);

        if (Build.VERSION.SDK_INT >= 33)
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, 1);
        startForegroundService(new Intent(this, AlertService.class));
    }

    @Override protected void onStart() { super.onStart(); visible = true; ui.post(poll); }
    @Override protected void onStop() { super.onStop(); visible = false; ui.removeCallbacks(poll); }

    private void button(LinearLayout parent, String text, Runnable action) {
        Button b = new Button(this);
        b.setText(text);
        b.setOnClickListener(v -> action.run());
        parent.addView(b);
    }

    private void refresh() {
        if (busy) return;
        busy = true;
        new Thread(() -> {
            try {
                JSONArray s = new JSONArray(Api.call(this, "/status", null));
                JSONArray e = new JSONArray(Api.call(this, "/events", null));
                JSONArray h = new JSONArray(Api.call(this, "/history", null));
                ui.post(() -> { events = e; history = h; showStatus(s); redraw(); busy = false; });
            } catch (Exception ex) {
                ui.post(() -> {
                    status.setText("OFFLINE: " + ex.getMessage() + "\nOld data. Last update: " + lastUpdate);
                    busy = false;
                });
            }
        }).start();
    }

    private void showStatus(JSONArray s) {
        lastUpdate = clock.format(new Date());
        JSONObject d = s.optJSONObject(0);
        if (d == null) { status.setText("Server OK, no data from the board yet"); return; }
        String state = d.optBoolean("stale") ? "BOARD OFFLINE (stale values)"
                : d.optBoolean("cry") ? "CRYING" : d.optBoolean("hot") ? "TOO HOT"
                : d.optInt("moved") == 1 ? "MONITOR MOVED" : "NORMAL";
        status.setText(state + "\n" + reading(d) + "\nBoard data " + d.optInt("age_s")
                + " s old. Updated " + lastUpdate);
    }

    private String reading(JSONObject d) {
        return "Temp " + d.optDouble("temp_c") + " C, humidity " + d.optDouble("rh")
                + " %, light " + d.optInt("light_raw");
    }

    private String time(JSONObject o) {
        return clock.format(new Date((long) (o.optDouble("ts") * 1000)));
    }

    private void redraw() {
        rows.clear();
        ids.clear();
        String q = search.getText().toString().toLowerCase(Locale.US);
        JSONArray source = showReadings ? history : events;
        for (int i = 0; i < source.length(); i++) {
            JSONObject o = source.optJSONObject(i);
            String row = showReadings ? time(o) + "\n" + reading(o)
                    : time(o) + "  " + o.optString("kind").toUpperCase(Locale.US)
                    + (o.isNull("ack") ? "\nTap to acknowledge" : "\nAcknowledged");
            if (!row.toLowerCase(Locale.US).contains(q)) continue;
            rows.add(row);
            ids.add(showReadings ? -1 : o.optInt("id"));
        }
        adapter.notifyDataSetChanged();
    }

    private void acknowledge(int id) {
        if (id < 0) return;
        new Thread(() -> {
            try {
                Api.call(this, "/ack", "{\"id\":" + id + "}");
                ui.post(this::refresh);
            } catch (Exception ex) {
                ui.post(() -> message("Could not acknowledge", ex.getMessage()));
            }
        }).start();
    }

    private void showSettings() {
        new Thread(() -> {
            try {
                JSONObject s = new JSONObject(Api.call(this, "/settings", null));
                String text = "Temperature " + s.optInt("temp_min") + " to " + s.optInt("temp_max")
                        + " C\nHumidity up to " + s.optInt("rh_max")
                        + " %\nCry score " + s.optDouble("cry_threshold") + " in "
                        + s.optInt("cry_windows") + " windows in a row\nRepeat alerts after "
                        + s.optInt("cooldown_s") + " s";
                ui.post(() -> message("Alert settings", text));
            } catch (Exception ex) {
                ui.post(() -> message("Could not load settings", ex.getMessage()));
            }
        }).start();
    }

    private void message(String title, String text) {
        if (!isFinishing())
            new AlertDialog.Builder(this).setTitle(title).setMessage(text)
                    .setPositiveButton("OK", null).show();
    }

    private void connectionDialog() {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        EditText ip = new EditText(this), token = new EditText(this);
        ip.setHint("PC IP address, e.g. 192.168.1.245");
        ip.setText(Api.prefs(this).getString("ip", ""));
        token.setHint("Token");
        token.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
        token.setText(Api.prefs(this).getString("token", ""));
        box.addView(ip);
        box.addView(token);
        new AlertDialog.Builder(this).setTitle("Connection").setView(box)
                .setPositiveButton("Save", (d, w) -> Api.prefs(this).edit()
                        .putString("ip", ip.getText().toString().trim())
                        .putString("token", token.getText().toString().trim()).apply())
                .setNegativeButton("Cancel", null).show();
    }
}
