package io.github.nuworld.android;

import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.ContentValues;
import android.content.Intent;
import android.net.Uri;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.MediaStore;
import android.util.Log;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.List;
import org.libsdl.app.SDLActivity;

/* On every start, saves the log of earlier runs (including a crash) to Downloads/CrashWOC. */
public class GameActivity extends SDLActivity {
    private WifiManager.MulticastLock multicast;
    private static final int PICK_PLAYER_ZIP = 4711;
    private McLoader mc;

    @Override
    protected void onCreate(Bundle state) {
        saveReports(); // before SDL loads the native library, so it works even if that crashes
        super.onCreate(state);
    }

    @Override
    protected void onResume() {
        super.onResume();
        // Android drops Wi-Fi broadcasts and multicast for an app that holds no lock,
        // which would hide every game on the network from the lobby's scan.
        if (multicast == null) {
            WifiManager wifi = getSystemService(WifiManager.class);
            if (wifi != null) {
                multicast = wifi.createMulticastLock("nuworld-lan");
                multicast.setReferenceCounted(false); // we take it once, not once per resume
            }
        }
        if (multicast != null && !multicast.isHeld()) multicast.acquire();
    }

    @Override
    protected void onPause() {
        if (multicast != null && multicast.isHeld()) multicast.release();
        super.onPause();
    }

    @Override
    protected void onStop() {
        saveReports(); // while the game is still running, so its log lines are there
        super.onStop();
    }

    /* MC PLAYER mod. The game thread calls these (platform/mcjni.c). */
    private synchronized McLoader mc() {
        if (mc == null) mc = new McLoader(this);
        return mc;
    }

    private volatile boolean picking; // the file screen is open

    public void mcStart() {
        // After a failure the files are asked for again: what was imported may be what was wrong.
        if (mc().haveFiles() && mc().state() != McLoader.FAILED) {
            mc().load(null);
        } else if (mc().state() != McLoader.WORKING && !picking) {
            picking = true;
            runOnUiThread(new Runnable() {
                @Override
                public void run() {
                    startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                            .addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), PICK_PLAYER_ZIP);
                }
            });
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        if (request != PICK_PLAYER_ZIP) {
            super.onActivityResult(request, result, data);
        } else {
            picking = false;
            if (result == RESULT_OK && data != null && data.getData() != null) {
                mc().load(data.getData());
            } else if (mc().haveFiles()) {
                mc().load(null); // closed the screen: go on with the files already here
            } else {
                mc().cancelled();
            }
        }
    }

    public int mcState() { return mc().state(); }

    public String mcStatus() { return mc().status(); }

    public int[] mcArt() { return mc().art(); }

    public void mcSurfaces(float[] triangles, int count) { mc().surfaces(triangles, count); }

    public void mcPlace(float x, float y, float z) { mc().place(x, y, z); }

    public boolean mcTick(float forward, float yaw, boolean jump, boolean sprint, boolean sneak, float[] out) {
        return mc().tick(forward, yaw, jump, sprint, sneak, out);
    }

    public boolean mcAct(int slot, boolean use, float[] out) { return mc().act(slot, use, out); }

    private void saveReports() {
        if (Build.VERSION.SDK_INT < 29) return; // MediaStore Downloads needs Android 10
        long now = System.currentTimeMillis();
        try {
            Process logcat = Runtime.getRuntime().exec(new String[] {"logcat", "-d", "-v", "threadtime", "-t", "4000"});
            try (InputStream in = logcat.getInputStream()) {
                save("log-" + now + ".txt", "text/plain", in);
            }
            if (Build.VERSION.SDK_INT >= 31) { // Android's native crash trace (a protobuf tombstone)
                ActivityManager am = getSystemService(ActivityManager.class);
                List<ApplicationExitInfo> exits = am.getHistoricalProcessExitReasons(null, 0, 1);
                if (!exits.isEmpty() && exits.get(0).getReason() == ApplicationExitInfo.REASON_CRASH_NATIVE) {
                    try (InputStream in = exits.get(0).getTraceInputStream()) {
                        if (in != null) save("tombstone-" + now + ".pb", "application/octet-stream", in);
                    }
                }
            }
        } catch (Exception e) {
            Log.e("CrashWOC", "could not save the crash report", e);
        }
    }

    private void save(String name, String type, InputStream in) throws Exception {
        ContentValues values = new ContentValues();
        values.put(MediaStore.Downloads.DISPLAY_NAME, name);
        values.put(MediaStore.Downloads.MIME_TYPE, type);
        values.put(MediaStore.Downloads.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS + "/CrashWOC");
        Uri uri = getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
        if (uri == null) return;
        try (OutputStream out = getContentResolver().openOutputStream(uri)) {
            byte[] buffer = new byte[65536];
            for (int n; (n = in.read(buffer)) > 0; ) out.write(buffer, 0, n);
        }
    }
}
