package nw.crashcraft;

import android.app.Activity;
import android.graphics.Bitmap;
import android.os.SystemClock;
import android.view.ViewGroup;
import android.widget.ImageView;
import java.io.BufferedInputStream;
import java.io.DataInputStream;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.util.Arrays;

/** Shows the picture that Minecraft sends (its own hand, items and HUD) on top of the game. */
public final class CraftOverlay {
    private static volatile long wantedAt;
    private static Thread thread;
    private static ImageView view;

    /** Called by the game several times a second while the mod is playing. */
    public static synchronized void keep(final Activity activity) {
        wantedAt = SystemClock.uptimeMillis();
        if (thread == null || !thread.isAlive()) {
            thread = new Thread(() -> receive(activity), "craft-overlay");
            thread.setDaemon(true);
            thread.start();
        }
    }

    private static boolean wanted() {
        return SystemClock.uptimeMillis() - wantedAt < 800;
    }

    private static void receive(Activity activity) {
        activity.runOnUiThread(() -> {
            if (view == null) {
                view = new ImageView(activity);
                view.setScaleType(ImageView.ScaleType.FIT_XY);
                activity.addContentView(view, new ViewGroup.LayoutParams(-1, -1));
            }
            view.setVisibility(ImageView.VISIBLE);
        });
        try (Socket socket = new Socket()) {
            socket.connect(new InetSocketAddress("127.0.0.1", 25600), 500);
            socket.setSoTimeout(700);
            DataInputStream in = new DataInputStream(new BufferedInputStream(socket.getInputStream(), 1 << 16));
            Bitmap[] bitmaps = new Bitmap[2];
            int[] pixels = null;
            for (int n = 0; wanted(); n ^= 1) {
                int w = in.readInt(), h = in.readInt(), runs = in.readInt();
                if (w <= 0 || h <= 0 || w > 4096 || h > 4096) {
                    break;
                }
                if (pixels == null || pixels.length != w * h) {
                    pixels = new int[w * h];
                }
                int at = 0;
                for (int i = 0; i < runs; i++) {
                    int count = in.readInt(), argb = in.readInt();
                    Arrays.fill(pixels, at, at + count, argb);
                    at += count;
                }
                if (bitmaps[n] == null || bitmaps[n].getWidth() != w || bitmaps[n].getHeight() != h) {
                    bitmaps[n] = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
                }
                bitmaps[n].setPixels(pixels, 0, w, 0, 0, w, h);
                final Bitmap shown = bitmaps[n];
                activity.runOnUiThread(() -> view.setImageBitmap(shown));
            }
        } catch (Exception e) {
            // Minecraft is not sending yet: the next call to keep() tries again.
            SystemClock.sleep(500);
        }
        activity.runOnUiThread(() -> view.setVisibility(ImageView.GONE));
    }
}
