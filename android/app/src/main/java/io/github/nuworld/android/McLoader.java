package io.github.nuworld.android;

import android.app.Activity;
import android.net.Uri;
import android.util.Log;
import com.android.tools.r8.CompilationMode;
import com.android.tools.r8.D8;
import com.android.tools.r8.D8Command;
import com.android.tools.r8.OutputMode;
import dalvik.system.DexClassLoader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

/**
 * MC PLAYER mod: takes the user's own 1.8.9.jar, joined.srg and libraries, converts them to dex in the
 * app's private folder, and calls the player through io.github.nuworld.mc.McPlayer.
 */
final class McLoader {
    static final int IDLE = 0, WORKING = 1, READY = 2, FAILED = -1;
    private static final String TAG = "CrashWOC-MC";
    private static final String[] NEEDED = { "guava-", "gson-", "commons-lang3-", "commons-io-", "commons-codec-",
            "log4j-api-", "authlib-", "netty-", "netty-all-", "icu4j-core-mojang-" };

    private final Activity activity;
    private final File home, libraries;
    private volatile int state = IDLE;
    private volatile String status = "OFF";
    private Method surfaces, place, tick, act;

    McLoader(Activity activity) {
        this.activity = activity;
        home = new File(activity.getFilesDir(), "mcplayer");
        libraries = new File(home, "libraries");
    }

    int state() { return state; }

    String status() { return status; }

    boolean haveFiles() {
        return new File(home, "1.8.9.jar").isFile() && new File(home, "joined.srg").isFile() && missing() == null;
    }

    void cancelled() {
        fail("NO FILE CHOSEN");
    }

    /** Load on a thread of its own; `picked` is the zip to import first, or null. */
    synchronized void load(final Uri picked) {
        if (state == WORKING || state == READY) return;
        state = WORKING;
        status = "STARTING";
        new Thread(null, new Runnable() {
            @Override
            public void run() {
                try {
                    if (picked != null) importZip(picked);
                    start();
                } catch (Throwable e) { // errors too: out of memory, a class Android does not have
                    Log.e(TAG, "load failed", e);
                    fail(e.getClass().getSimpleName() + " " + e.getMessage());
                }
            }
        }, "mcplayer", 8 * 1024 * 1024).start();
    }

    private void fail(String why) {
        status = why;
        state = FAILED;
        Log.e(TAG, why);
    }

    private String missing() {
        String[] have = libraries.list();
        for (String prefix : NEEDED) {
            boolean found = false;
            for (int i = 0; have != null && i < have.length; i++) found |= named(have[i], prefix);
            if (!found) return prefix.substring(0, prefix.length() - 1);
        }
        return null;
    }

    /* "netty-1.8.8.jar" is netty, "authlib-injector.jar" is not authlib: a version must follow. */
    private static boolean named(String file, String prefix) {
        return file.startsWith(prefix) && file.length() > prefix.length() && Character.isDigit(file.charAt(prefix.length()));
    }

    private void importZip(Uri uri) throws IOException {
        status = "READING THE ZIP";
        libraries.mkdirs();
        try (InputStream in = activity.getContentResolver().openInputStream(uri)) {
            unpack(new ZipInputStream(in));
        }
    }

    /* Takes what it needs from the zip, and from zips inside it. */
    private void unpack(ZipInputStream zip) throws IOException {
        for (ZipEntry e; (e = zip.getNextEntry()) != null; ) {
            if (e.isDirectory()) continue;
            String name = e.getName().substring(e.getName().lastIndexOf('/') + 1);
            if (name.endsWith(".zip")) {
                unpack(new ZipInputStream(zip)); // not closed: that would close the outer one
            } else if (name.equals("1.8.9.jar") || name.equals("joined.srg")) {
                write(zip, new File(home, name));
            } else if (name.endsWith(".jar")) {
                for (String prefix : NEEDED) {
                    if (named(name, prefix)) {
                        write(zip, new File(libraries, name));
                        break;
                    }
                }
            }
        }
    }

    private void start() throws Exception {
        if (!haveFiles()) {
            String lib = missing();
            fail("MISSING " + (!new File(home, "1.8.9.jar").isFile() ? "1.8.9.jar"
                    : !new File(home, "joined.srg").isFile() ? "joined.srg" : lib));
            return;
        }
        // Converted once, and again after the app is updated.
        long stamp = activity.getPackageManager().getPackageInfo(activity.getPackageName(), 0).lastUpdateTime;
        File ready = new File(home, "player-" + stamp + ".zip");
        if (!ready.isFile()) convert(ready);
        status = "LOADING THE PLAYER";
        ClassLoader loader = new DexClassLoader(ready.getPath(), null, null, activity.getClassLoader());
        Class<?> player = loader.loadClass("io.github.nuworld.mc.McPlayer");
        player.getMethod("init").invoke(null);
        String test = (String) player.getMethod("selfTest").invoke(null);
        surfaces = player.getMethod("surfaces", float[].class, Integer.class);
        place = player.getMethod("place", Double.class, Double.class, Double.class);
        tick = player.getMethod("tick", Float.class, Float.class, Boolean.class, Boolean.class, Boolean.class,
                float[].class);
        act = player.getMethod("act", Integer.class, Boolean.class, float[].class);
        Log.i(TAG, "self test: " + test);
        status = test;
        state = READY;
    }

    private void convert(File ready) throws Exception {
        File[] old = home.listFiles();
        for (int i = 0; old != null && i < old.length; i++) {
            if (old[i].getName().startsWith("player-")) old[i].delete();
        }
        File extra = new File(home, "mcplayer.jar");
        try (InputStream in = activity.getAssets().open("mcplayer.jar")) {
            write(in, extra);
        }
        status = "CONVERTING 1 OF 2";
        File all = new File(home, "all.jar");
        List<File> jars = new ArrayList<>();
        for (File f : libraries.listFiles()) jars.add(f);
        McTranslator.translate(new File(home, "1.8.9.jar"), new File(home, "joined.srg"), jars, extra, all);
        status = "CONVERTING 2 OF 2 (SLOW ONCE)";
        File dex = new File(home, "dex.zip");
        D8.run(D8Command.builder().addProgramFiles(all.toPath()).setMinApiLevel(28).setMode(CompilationMode.RELEASE)
                .setDisableDesugaring(true).setOutput(dex.toPath(), OutputMode.DexIndexed).build());
        // The dex files and the one resource the game reads while it starts.
        File part = new File(home, "player.part");
        try (ZipOutputStream out = new ZipOutputStream(new FileOutputStream(part))) {
            try (ZipFile zip = new ZipFile(dex)) {
                for (java.util.Enumeration<? extends ZipEntry> e = zip.entries(); e.hasMoreElements(); ) {
                    copy(zip, e.nextElement(), out);
                }
            }
            try (ZipFile zip = new ZipFile(all)) {
                copy(zip, zip.getEntry("assets/minecraft/lang/en_US.lang"), out);
            }
        }
        dex.delete();
        all.delete();
        part.setReadOnly(); // Android refuses to load code that can still be written
        if (!part.renameTo(ready)) throw new IOException("could not keep the converted player");
    }

    private static void copy(ZipFile from, ZipEntry entry, ZipOutputStream to) throws IOException {
        if (entry == null) throw new IOException("1.8.9.jar has no language file");
        to.putNextEntry(new ZipEntry(entry.getName()));
        try (InputStream in = from.getInputStream(entry)) {
            pipe(in, to);
        }
        to.closeEntry();
    }

    private static void write(InputStream in, File file) throws IOException {
        try (OutputStream out = new FileOutputStream(file)) {
            pipe(in, out);
        }
    }

    private static void pipe(InputStream in, OutputStream out) throws IOException {
        byte[] buffer = new byte[65536];
        for (int n; (n = in.read(buffer)) > 0; ) out.write(buffer, 0, n);
    }

    /** The textures, from the same jar; null if they cannot be read. */
    int[] art() {
        if (state != READY) return null;
        try {
            return McArt.read(new File(home, "1.8.9.jar"));
        } catch (Throwable e) {
            Log.e(TAG, "textures failed", e);
            return null;
        }
    }

    /* The game thread's calls. A failure turns the mod off rather than closing the game. */
    private boolean call(Method method, Object... args) {
        if (state != READY) return false;
        try {
            method.invoke(null, args);
            return true;
        } catch (Exception e) {
            Log.e(TAG, "player failed", e);
            fail("PLAYER ERROR, SEE THE LOG");
            return false;
        }
    }

    void surfaces(float[] triangles, int count) { call(surfaces, triangles, count); }

    void place(float x, float y, float z) { call(place, (double) x, (double) y, (double) z); }

    boolean tick(float forward, float yaw, boolean jump, boolean sprint, boolean sneak, float[] out) {
        return call(tick, forward, yaw, jump, sprint, sneak, out);
    }

    boolean act(int slot, boolean use, float[] out) { return call(act, slot, use, out); }
}
