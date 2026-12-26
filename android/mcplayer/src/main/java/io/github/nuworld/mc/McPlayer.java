package io.github.nuworld.mc;

import com.mojang.authlib.GameProfile;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.UUID;
import net.minecraft.entity.Entity;
import net.minecraft.entity.player.EntityPlayer;
import net.minecraft.init.Bootstrap;
import net.minecraft.profiler.Profiler;
import net.minecraft.util.AxisAlignedBB;
import net.minecraft.world.World;
import net.minecraft.world.WorldProviderSurface;
import net.minecraft.world.WorldSettings;
import net.minecraft.world.WorldType;
import net.minecraft.world.chunk.Chunk;
import net.minecraft.world.chunk.IChunkProvider;
import net.minecraft.world.storage.WorldInfo;

/**
 * The real 1.8.9 player in a world whose only floors and walls are triangles handed in by the Crash
 * game. Public methods use JDK types only: the app calls them by reflection. Coordinates are blocks.
 */
public final class McPlayer {
    private static final double CELL = 0.25;

    private static float[] tris = new float[0];
    private static int count;
    private static Player player;

    private McPlayer() {}

    public static void init() {
        if (player != null) {
            return;
        }
        Bootstrap.func_151354_b();
        player = new Player(new CrashWorld());
    }

    /** Nine floats a triangle, wound so that its normal points out of the solid side. */
    public static void surfaces(float[] triangles, Integer n) {
        tris = triangles.clone();
        count = Math.min(n.intValue(), triangles.length / 9);
    }

    public static void place(Double x, Double y, Double z) {
        player.func_70107_b(x.doubleValue(), y.doubleValue(), z.doubleValue());
        player.field_70159_w = player.field_70181_x = player.field_70179_y = 0.0;
    }

    /** One game tick, a twentieth of a second. out: x, y, z (feet), 1 on the ground. */
    public static void tick(Float forward, Float yaw, Boolean jump, Boolean sprint, Boolean sneak, float[] out) {
        float ahead = forward.floatValue() * (sneak.booleanValue() ? 0.3F : 1.0F);
        player.field_70177_z = yaw.floatValue();
        player.func_70095_a(sneak.booleanValue());
        player.func_70031_b(sprint.booleanValue() && ahead > 0.0F && !sneak.booleanValue());
        player.input(ahead, jump.booleanValue());
        player.func_70071_h_();
        out[0] = (float) player.field_70165_t;
        out[1] = (float) player.field_70163_u;
        out[2] = (float) player.field_70161_v;
        out[3] = player.field_70122_E ? 1.0F : 0.0F;
    }

    /** Stand, walk and jump on a flat floor; the numbers go to the log, to compare with the game's. */
    public static String selfTest() {
        float[] floor = { -20, 64, -20, -20, 64, 40, 40, 64, -20, 40, 64, -20, -20, 64, 40, 40, 64, 40 };
        float[] out = new float[4];
        surfaces(floor, 2);
        place(0.5, 65.0, 0.5);
        for (int i = 0; i < 60; i++) {
            tick(i < 20 ? 0.0F : 1.0F, 0.0F, false, false, false, out);
        }
        float z = out[2];
        for (int i = 0; i < 20; i++) {
            tick(1.0F, 0.0F, false, false, false, out);
        }
        float walk = out[2] - z;
        for (int i = 0; i < 20; i++) {
            tick(0.0F, 0.0F, false, false, false, out);
        }
        float ground = out[1], top = ground;
        for (int i = 0; i < 20; i++) {
            tick(0.0F, 0.0F, i == 0, false, false, out);
            top = Math.max(top, out[1]);
        }
        surfaces(new float[0], 0);
        return "walk " + Math.round(walk * 1000) / 1000.0 + " jump " + Math.round((top - ground) * 1000) / 1000.0;
    }

    /**
     * Boxes for the parts of the triangles inside `area`. A triangle is cut into cells across the two
     * axes it faces most; a cell whose middle is on the triangle gets a thin box behind the surface.
     */
    static void boxes(AxisAlignedBB area, List<AxisAlignedBB> into) {
        double[] lo = { area.field_72340_a, area.field_72338_b, area.field_72339_c };
        double[] hi = { area.field_72336_d, area.field_72337_e, area.field_72334_f };
        double[][] p = new double[3][3];
        for (int t = 0; t < count; t++) {
            boolean outside = false;
            for (int k = 0; k < 3; k++) {
                for (int v = 0; v < 3; v++) {
                    p[v][k] = tris[t * 9 + v * 3 + k];
                }
                double min = Math.min(p[0][k], Math.min(p[1][k], p[2][k]));
                double max = Math.max(p[0][k], Math.max(p[1][k], p[2][k]));
                outside |= min > hi[k] + 0.5 || max < lo[k] - 0.5;
            }
            if (outside) {
                continue;
            }
            double ux = p[1][0] - p[0][0], uy = p[1][1] - p[0][1], uz = p[1][2] - p[0][2];
            double vx = p[2][0] - p[0][0], vy = p[2][1] - p[0][1], vz = p[2][2] - p[0][2];
            double[] n = { uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx };
            double length = Math.sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (!(length > 1e-6)) {
                continue;
            }
            /* k: the axis the box is thin in. Slopes up to about 53 degrees are floors. */
            int k = Math.abs(n[1]) / length > 0.6 ? 1 : Math.abs(n[0]) > Math.abs(n[2]) ? 0 : 2;
            int a = k == 0 ? 1 : 0, b = k == 2 ? 1 : 2;
            double det = (p[1][a] - p[0][a]) * (p[2][b] - p[0][b]) - (p[2][a] - p[0][a]) * (p[1][b] - p[0][b]);
            if (Math.abs(det) < 1e-9) {
                continue;
            }
            double deep = k == 1 ? 0.4 : 0.2;
            double aMin = Math.max(Math.min(p[0][a], Math.min(p[1][a], p[2][a])), lo[a]);
            double aMax = Math.min(Math.max(p[0][a], Math.max(p[1][a], p[2][a])), hi[a]);
            double bMin = Math.max(Math.min(p[0][b], Math.min(p[1][b], p[2][b])), lo[b]);
            double bMax = Math.min(Math.max(p[0][b], Math.max(p[1][b], p[2][b])), hi[b]);
            for (double i = Math.floor(aMin / CELL); i * CELL < aMax; i++) {
                for (double j = Math.floor(bMin / CELL); j * CELL < bMax; j++) {
                    double ca = (i + 0.5) * CELL - p[0][a], cb = (j + 0.5) * CELL - p[0][b];
                    double s = (ca * (p[2][b] - p[0][b]) - cb * (p[2][a] - p[0][a])) / det;
                    double r = (cb * (p[1][a] - p[0][a]) - ca * (p[1][b] - p[0][b])) / det;
                    if (s < -0.02 || r < -0.02 || s + r > 1.02) {
                        continue;
                    }
                    double at = p[0][k] + s * (p[1][k] - p[0][k]) + r * (p[2][k] - p[0][k]);
                    double[] from = new double[3], to = new double[3];
                    from[a] = i * CELL;
                    to[a] = from[a] + CELL;
                    from[b] = j * CELL;
                    to[b] = from[b] + CELL;
                    from[k] = n[k] > 0 ? at - deep : at;
                    to[k] = n[k] > 0 ? at : at + deep;
                    AxisAlignedBB box = new AxisAlignedBB(from[0], from[1], from[2], to[0], to[1], to[2]);
                    if (box.func_72326_a(area)) {
                        into.add(box);
                    }
                }
            }
        }
    }

    private static final class CrashWorld extends World {
        CrashWorld() {
            super(null, new WorldInfo(new WorldSettings(0L, WorldSettings.GameType.SURVIVAL, false, false,
                    WorldType.field_77138_c), "crash"), new WorldProviderSurface(), new Profiler(), true);
            field_73011_w.func_76558_a(this);
            field_73020_y = func_72970_h();
        }

        @Override
        protected IChunkProvider func_72970_h() {
            /* Empty chunks on request. A proxy, so the interface's other methods need no stubs. */
            final Map<Long, Chunk> chunks = new HashMap<Long, Chunk>();
            final World world = this;
            return (IChunkProvider) Proxy.newProxyInstance(McPlayer.class.getClassLoader(),
                    new Class<?>[] { IChunkProvider.class }, new InvocationHandler() {
                        @Override
                        public Object invoke(Object proxy, Method method, Object[] args) {
                            Class<?> type = method.getReturnType();
                            if (type == Chunk.class && args != null && args.length == 2) {
                                int x = (Integer) args[0], z = (Integer) args[1];
                                Long key = ((long) x << 32) ^ (z & 0xffffffffL);
                                Chunk chunk = chunks.get(key);
                                if (chunk == null) {
                                    chunk = new Chunk(world, x, z);
                                    chunk.func_177417_c(true);
                                    chunks.put(key, chunk);
                                }
                                return chunk;
                            }
                            return type == boolean.class ? (Object) true : type == int.class ? (Object) 0 : null;
                        }
                    });
        }

        @Override
        protected int func_152379_p() {
            return 8;
        }

        @Override
        public List<AxisAlignedBB> func_72945_a(Entity entity, AxisAlignedBB area) {
            List<AxisAlignedBB> found = new ArrayList<AxisAlignedBB>();
            boxes(area, found);
            return found;
        }
    }

    private static final class Player extends EntityPlayer {
        Player(World world) {
            super(world, new GameProfile(UUID.nameUUIDFromBytes("crash".getBytes()), "Player"));
        }

        @Override
        public boolean func_175149_v() {
            return false;
        }

        /* Move here: there is no server to do it. */
        @Override
        public boolean func_70613_aW() {
            return true;
        }

        void input(float forward, boolean jump) {
            field_70701_bs = forward;
            field_70702_br = 0.0F;
            field_70703_bu = jump;
        }
    }
}
