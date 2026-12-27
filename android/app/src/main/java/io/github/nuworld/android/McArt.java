package io.github.nuworld.android;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/**
 * MC PLAYER mod: reads the textures the mod draws out of the user's own 1.8.9.jar, on the phone, into one
 * 256x256 picture. The places here are the ones gameplay/mcplayer.c and platform/touch.c read.
 */
final class McArt {
    static final int SIZE = 256;

    static int[] read(File jar) throws IOException {
        Bitmap atlas = Bitmap.createBitmap(SIZE, SIZE, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(atlas);
        try (ZipFile zip = new ZipFile(jar)) {
            Bitmap skin = load(zip, "entity/steve");
            put(canvas, skin, 0, 0, skin.getWidth(), skin.getHeight(), 0, 0);
            String[] items = { "diamond_sword", "bow_standby", "arrow", "flint_and_steel", "bow_pulling_0",
                    "bow_pulling_1", "bow_pulling_2" };
            for (int i = 0; i < items.length; i++) {
                put(canvas, load(zip, "items/" + items[i]), 0, 0, 16, 16, i * 16, 64);
            }
            // The game colours grass by biome: these are the plains.
            Paint plains = new Paint();
            plains.setColorFilter(new android.graphics.PorterDuffColorFilter(0xFF91BD59,
                    android.graphics.PorterDuff.Mode.MULTIPLY));
            canvas.drawBitmap(load(zip, "blocks/grass_top"), 0, 80, plains);
            put(canvas, load(zip, "blocks/grass_side"), 0, 0, 16, 16, 16, 80);
            canvas.drawBitmap(load(zip, "blocks/grass_side_overlay"), 16, 80, plains);
            String[] blocks = { "dirt", "tnt_top", "tnt_side", "tnt_bottom" };
            for (int i = 0; i < blocks.length; i++) {
                put(canvas, load(zip, "blocks/" + blocks[i]), 0, 0, 16, 16, 32 + i * 16, 80);
            }
            Bitmap widgets = load(zip, "gui/widgets");
            put(canvas, widgets, 0, 0, 182, 22, 0, 96);
            put(canvas, widgets, 0, 22, 24, 24, 0, 120);
            Bitmap icons = load(zip, "gui/icons");
            put(canvas, icons, 16, 0, 9, 9, 32, 120); // an empty heart
            put(canvas, icons, 52, 0, 9, 9, 48, 120); // a full one
            put(canvas, icons, 61, 0, 9, 9, 64, 120); // half
            put(canvas, load(zip, "font/ascii"), 0, 24, 80, 8, 0, 152); // the digits
            Bitmap fire = load(zip, "blocks/fire_layer_0");
            for (int i = 0; i < 8; i++) {
                put(canvas, fire, 0, i * 16, 16, 16, i * 16, 168);
            }
            put(canvas, load(zip, "particle/particles"), 0, 0, 64, 8, 0, 192); // smoke puffs, small to big
        }
        int[] pixels = new int[SIZE * SIZE];
        atlas.getPixels(pixels, 0, SIZE, 0, 0, SIZE, SIZE);
        return pixels;
    }

    private static void put(Canvas canvas, Bitmap from, int x, int y, int w, int h, int toX, int toY) {
        canvas.drawBitmap(from, new Rect(x, y, x + w, y + h), new Rect(toX, toY, toX + w, toY + h), null);
    }

    private static Bitmap load(ZipFile zip, String name) throws IOException {
        ZipEntry entry = zip.getEntry("assets/minecraft/textures/" + name + ".png");
        if (entry == null) throw new IOException("1.8.9.jar has no " + name);
        BitmapFactory.Options options = new BitmapFactory.Options();
        options.inScaled = false;
        try (InputStream in = zip.getInputStream(entry)) {
            Bitmap picture = BitmapFactory.decodeStream(in, null, options);
            if (picture == null) throw new IOException("could not read " + name);
            return picture;
        }
    }
}
