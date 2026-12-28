package nw.crashbridge;

import java.io.BufferedOutputStream;
import java.io.DataOutputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.ByteBuffer;
import org.apache.logging.log4j.LogManager;
import org.apache.logging.log4j.Logger;
import org.lwjgl.BufferUtils;
import org.lwjgl.opengl.GL11;

/**
 * Sends the game's own picture of the hand and HUD to Crash, over TCP on this phone only.
 * One frame: width, height, number of runs, then (length, ARGB) for each run of equal pixels.
 */
public final class Overlay {
    private static final int PORT = 25600;
    private static final Logger LOG = LogManager.getLogger("crashbridge");
    private static final Object LOCK = new Object();

    private static volatile boolean connected;
    private static int[] frame; // width, height, runs, then the pairs
    private static int length;
    private static long serial, lastCapture;
    private static ByteBuffer pixels;

    static void start() {
        Thread thread = new Thread(Overlay::serve, "crashbridge-overlay");
        thread.setDaemon(true);
        thread.start();
    }

    private static void serve() {
        try (ServerSocket server = new ServerSocket(PORT, 1, InetAddress.getByName("127.0.0.1"))) {
            while (true) {
                try (Socket socket = server.accept();
                        DataOutputStream out = new DataOutputStream(new BufferedOutputStream(socket.getOutputStream()))) {
                    LOG.info("Crash is showing Minecraft's picture");
                    connected = true;
                    long sent = 0;
                    while (true) {
                        int[] copy;
                        synchronized (LOCK) {
                            while (serial == sent) {
                                LOCK.wait();
                            }
                            sent = serial;
                            copy = java.util.Arrays.copyOf(frame, length);
                        }
                        for (int value : copy) {
                            out.writeInt(value);
                        }
                        out.flush();
                    }
                } catch (java.io.IOException e) {
                    LOG.info("Crash stopped showing the hand and HUD");
                } finally {
                    connected = false;
                }
            }
        } catch (Exception e) {
            LOG.error("overlay stopped", e);
        }
    }

    public static boolean active() {
        return connected;
    }

    public static double fov() {
        return CrashBridge.fov;
    }

    public static void clearWorld() {
        if (connected) {
            GL11.glClearColor(0, 0, 0, 0);
            GL11.glClear(GL11.GL_COLOR_BUFFER_BIT | GL11.GL_DEPTH_BUFFER_BIT);
        }
    }

    public static void capture() {
        long now = System.nanoTime();
        if (!connected || now - lastCapture < 45_000_000L) { // about 20 pictures a second
            return;
        }
        lastCapture = now;
        int[] view = new int[4];
        GL11.glGetIntegerv(GL11.GL_VIEWPORT, view);
        int width = view[2], height = view[3];
        if (width <= 0 || height <= 0 || width > 4096 || height > 4096) {
            return;
        }
        if (pixels == null || pixels.capacity() < width * height * 4) {
            pixels = BufferUtils.createByteBuffer(width * height * 4);
        }
        GL11.glReadPixels(0, 0, width, height, GL11.GL_RGBA, GL11.GL_UNSIGNED_BYTE, pixels);
        int step = width > 900 ? 2 : 1, w = width / step, h = height / step;
        synchronized (LOCK) {
            if (frame == null || frame.length < 3 + 2 * w * h) {
                frame = new int[3 + 2 * w * h];
            }
            int at = 3, run = 0, previous = 0;
            for (int y = 0; y < h; y++) {
                int row = (height - 1 - y * step) * width * 4; // GL's first row is the bottom one
                for (int x = 0; x < w; x++) {
                    int i = row + x * step * 4;
                    int r = pixels.get(i) & 255, g = pixels.get(i + 1) & 255;
                    int b = pixels.get(i + 2) & 255, a = pixels.get(i + 3) & 255;
                    if (a == 0) {
                        a = Math.max(r, Math.max(g, b)); // the crosshair leaves alpha at zero
                    }
                    int argb = a == 0 ? 0 : a << 24 | r << 16 | g << 8 | b;
                    if (run > 0 && argb == previous) {
                        run++;
                        continue;
                    }
                    if (run > 0) {
                        frame[at++] = run;
                        frame[at++] = previous;
                    }
                    previous = argb;
                    run = 1;
                }
            }
            frame[at++] = run;
            frame[at++] = previous;
            frame[0] = w;
            frame[1] = h;
            frame[2] = (at - 3) / 2;
            length = at;
            serial++;
            LOCK.notifyAll();
        }
    }
}
