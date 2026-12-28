package com.yena.babymonitor;

import android.content.Context;
import android.content.SharedPreferences;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.Scanner;

final class Api {
    static SharedPreferences prefs(Context c) {
        return c.getSharedPreferences("monitor", Context.MODE_PRIVATE);
    }

    /** GET when body is null, otherwise POST. Never call on the UI thread. */
    static String call(Context c, String path, String body) throws Exception {
        URL url = new URL("http://" + prefs(c).getString("ip", "") + ":8000" + path);
        HttpURLConnection h = (HttpURLConnection) url.openConnection();
        h.setConnectTimeout(4000);
        h.setReadTimeout(4000);
        h.setRequestProperty("Authorization", "Bearer " + prefs(c).getString("token", ""));
        try {
            if (body != null) {
                h.setDoOutput(true);
                try (OutputStream o = h.getOutputStream()) {
                    o.write(body.getBytes(StandardCharsets.UTF_8));
                }
            }
            if (h.getResponseCode() != 200) throw new Exception("server said " + h.getResponseCode());
            try (InputStream in = h.getInputStream()) {
                Scanner s = new Scanner(in, "UTF-8").useDelimiter("\\A");
                return s.hasNext() ? s.next() : "";
            }
        } finally {
            h.disconnect();
        }
    }
}

