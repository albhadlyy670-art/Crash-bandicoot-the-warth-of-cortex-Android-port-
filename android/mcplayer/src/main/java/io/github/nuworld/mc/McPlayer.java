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
import net.minecraft.block.Block;
import net.minecraft.entity.Entity;
import net.minecraft.entity.item.EntityItem;
import net.minecraft.entity.item.EntityTNTPrimed;
import net.minecraft.entity.item.EntityXPOrb;
import net.minecraft.entity.projectile.EntityArrow;
import net.minecraft.item.Item;
import net.minecraft.item.ItemStack;
import net.minecraft.util.BlockPos;
import net.minecraft.world.EnumDifficulty;
import net.minecraft.world.Explosion;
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
    private static CrashWorld world;

    /* The item bar, in this order. */
    private static final String[] ITEMS = { "diamond_sword", "bow", "arrow", "tnt", "flint_and_steel", "grass" };
    private static final int[] AMOUNTS = { 1, 1, 64, 64, 1, 64 };
    private static final int SWORD = 0, BOW = 1, TNT = 3, FLINT = 4, GRASS = 5;
    /* What the game is told to draw or act on. */
    private static final int THING_GRASS = 1, THING_TNT = 2, THING_PRIMED = 3, THING_ARROW = 4, THING_BLAST = 5,
            THING_SWING = 6;
    private static final int STRIDE = 8, FIRST = 8, THINGS = 64;

    private static final List<int[]> placed = new ArrayList<int[]>();
    private static final List<Flying> flying = new ArrayList<Flying>();
    private static final List<double[]> blasts = new ArrayList<double[]>();
    private static boolean held;
    private static int drawn;

    private McPlayer() {}

    public static void init() {
        if (player != null) {
            return;
        }
        Bootstrap.func_151354_b();
        world = new CrashWorld();
        newPlayer();
    }

    private static void newPlayer() {
        player = new Player(world);
        for (int i = 0; i < ITEMS.length; i++) {
            player.field_71071_by.field_70462_a[i] = new ItemStack(Item.func_111206_d(ITEMS[i]), AMOUNTS[i]);
        }
    }

    /* Placed blocks, lit TNT and arrows belong to where they were made. */
    private static void clear() {
        for (int[] at : placed) {
            world.func_175698_g(new BlockPos(at[0], at[1], at[2]));
        }
        placed.clear();
        for (Flying f : flying) {
            remove(f.entity);
        }
        flying.clear();
        blasts.clear();
        held = false;
        drawn = 0;
    }

    /** Nine floats a triangle, wound so that its normal points out of the solid side. */
    public static void surfaces(float[] triangles, Integer n) {
        tris = triangles.clone();
        count = Math.min(n.intValue(), triangles.length / 9);
    }

    public static void place(Double x, Double y, Double z) {
        clear();
        player.field_70143_R = 0.0F;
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
        player.func_71024_bL().func_75114_a(20); // there is no food to eat here
        world.func_72866_a(player, true);
        out[0] = (float) player.field_70165_t;
        out[1] = (float) player.field_70163_u;
        out[2] = (float) player.field_70161_v;
        out[3] = player.field_70122_E ? 1.0F : 0.0F;
    }

    /**
     * After each tick: use the chosen item and move what it made. out: health, the six counts, the number
     * of things, then eight floats each: kind, id, x, y, z and a direction or a time.
     */
    public static void act(Integer slot, Boolean use, float[] out) {
        int chosen = Math.max(0, Math.min(ITEMS.length - 1, slot.intValue()));
        player.field_71071_by.field_70461_c = chosen;
        ItemStack stack = player.field_71071_by.field_70462_a[chosen];
        boolean down = use.booleanValue(), pressed = down && !held, released = !down && held;
        held = down;
        boolean swung = false;
        boolean have = stack != null && stack.field_77994_a > 0;
        if (chosen != BOW) {
            drawn = 0;
        }
        if (chosen == BOW && have) {
            if (down) {
                drawn++;
            } else if (released && drawn > 0) {
                player.field_70125_A = -4.0F; // a little above level
                stack.func_77974_b(world, player, 72000 - drawn); // the bow's own code, with its own arrow
                player.field_70125_A = 0.0F;
                drawn = 0;
            }
        } else if (pressed && have) {
            if (chosen == SWORD) {
                player.func_71038_i();
                swung = true;
            } else if (chosen == TNT || chosen == GRASS) {
                if (put(chosen == TNT ? "tnt" : "grass")) {
                    stack.field_77994_a--;
                }
            } else if (chosen == FLINT && light()) {
                stack.func_77972_a(1, player);
            }
        }
        moveThings();

        out[0] = player.func_110143_aJ();
        for (int i = 0; i < ITEMS.length; i++) {
            ItemStack s = player.field_71071_by.field_70462_a[i];
            out[1 + i] = s == null ? 0 : s.field_77994_a;
        }
        int n = 0;
        for (double[] b : blasts) {
            n = thing(out, n, THING_BLAST, 0, b[0], b[1], b[2], 0, 0, 0);
        }
        blasts.clear();
        if (swung) {
            n = thing(out, n, THING_SWING, 0, player.field_70165_t, player.field_70163_u, player.field_70161_v, 0, 0, 0);
        }
        for (Flying f : flying) {
            Entity e = f.entity;
            if (e instanceof EntityTNTPrimed) {
                n = thing(out, n, THING_PRIMED, e.func_145782_y(), e.field_70165_t, e.field_70163_u, e.field_70161_v,
                        ((EntityTNTPrimed) e).field_70516_a, 0, 0);
            } else {
                n = thing(out, n, THING_ARROW, e.func_145782_y(), e.field_70165_t, e.field_70163_u, e.field_70161_v,
                        f.dx, f.dy, f.dz);
            }
        }
        Block grass = Block.func_149684_b("grass"), tnt = Block.func_149684_b("tnt");
        for (int i = placed.size() - 1; i >= 0; i--) {
            int[] at = placed.get(i);
            Block there = world.func_180495_p(new BlockPos(at[0], at[1], at[2])).func_177230_c();
            if (there != grass && there != tnt) {
                placed.remove(i); // blown up
            } else {
                n = thing(out, n, there == tnt ? THING_TNT : THING_GRASS, 0, at[0], at[1], at[2], 0, 0, 0);
            }
        }
        out[7] = n;
        if (out[0] <= 0.0F) {
            clear();
            newPlayer(); // the game is told once, and a fresh one is ready for the next life
        }
    }

    private static int thing(float[] out, int n, int kind, int id, double x, double y, double z, double a, double b,
            double c) {
        if (n >= THINGS) {
            return n;
        }
        int at = FIRST + n * STRIDE;
        out[at] = kind;
        out[at + 1] = id;
        out[at + 2] = (float) x;
        out[at + 3] = (float) y;
        out[at + 4] = (float) z;
        out[at + 5] = (float) a;
        out[at + 6] = (float) b;
        out[at + 7] = (float) c;
        return n + 1;
    }

    private static boolean air(BlockPos pos) {
        Block there = world.func_180495_p(pos).func_177230_c();
        return there != Block.func_149684_b("grass") && there != Block.func_149684_b("tnt");
    }

    /* A block in front of him, on top of those already there. */
    private static boolean put(String name) {
        double yaw = Math.toRadians(player.field_70177_z);
        int x = (int) Math.floor(player.field_70165_t - Math.sin(yaw) * 1.4);
        int z = (int) Math.floor(player.field_70161_v + Math.cos(yaw) * 1.4);
        int y = (int) Math.floor(player.field_70163_u + 0.1);
        if (x == (int) Math.floor(player.field_70165_t) && z == (int) Math.floor(player.field_70161_v)) {
            return false;
        }
        for (int up = 0; up < 3; up++) {
            BlockPos pos = new BlockPos(x, y + up, z);
            if (air(pos)) {
                world.func_175656_a(pos, Block.func_149684_b(name).func_176223_P());
                placed.add(new int[] { x, y + up, z });
                return true;
            }
        }
        return false;
    }

    /* Flint and steel: the nearest TNT block within reach becomes the real lit TNT. */
    private static boolean light() {
        int[] best = null;
        double nearest = 16.0;
        Block tnt = Block.func_149684_b("tnt");
        for (int[] at : placed) {
            double dx = at[0] + 0.5 - player.field_70165_t, dy = at[1] - player.field_70163_u,
                    dz = at[2] + 0.5 - player.field_70161_v, d = dx * dx + dy * dy + dz * dz;
            if (d < nearest && world.func_180495_p(new BlockPos(at[0], at[1], at[2])).func_177230_c() == tnt) {
                best = at;
                nearest = d;
            }
        }
        if (best == null) {
            return false;
        }
        world.func_175698_g(new BlockPos(best[0], best[1], best[2]));
        placed.remove(best);
        world.func_72838_d(new EntityTNTPrimed(world, best[0] + 0.5, best[1], best[2] + 0.5, player));
        return true;
    }

    private static void remove(Entity e) {
        world.func_72964_e((int) Math.floor(e.field_70165_t) >> 4, (int) Math.floor(e.field_70161_v) >> 4).func_76622_b(e);
        world.field_72996_f.remove(e);
    }

    private static void moveThings() {
        for (Flying f : new ArrayList<Flying>(flying)) {
            Entity e = f.entity;
            f.age++;
            if (f.stuck) {
                if (f.age > 60) {
                    remove(e);
                    flying.remove(f);
                }
                continue;
            }
            if (f.rest != null) {
                /* Held where it landed: the floor under it is only known while the player is near. */
                e.func_70107_b(f.rest[0], f.rest[1], f.rest[2]);
                e.field_70159_w = e.field_70181_x = e.field_70179_y = 0.0;
            }
            double x = e.field_70165_t, y = e.field_70163_u, z = e.field_70161_v;
            world.func_72866_a(e, true);
            double dx = e.field_70165_t - x, dy = e.field_70163_u - y, dz = e.field_70161_v - z;
            if (dx * dx + dy * dy + dz * dz > 1e-6) {
                f.dx = dx;
                f.dy = dy;
                f.dz = dz;
            }
            if (e instanceof EntityTNTPrimed) {
                if (f.rest == null && e.field_70122_E) {
                    f.rest = new double[] { e.field_70165_t, e.field_70163_u, e.field_70161_v };
                }
            } else {
                /* The arrow knows nothing of the level's triangles. */
                double hit = ray(x, y, z, dx, dy, dz);
                if (hit <= 1.0) {
                    e.func_70107_b(x + dx * hit, y + dy * hit, z + dz * hit);
                    f.stuck = true;
                    f.age = 0;
                }
            }
            if (e.field_70128_L || f.age > 200) {
                remove(e);
                flying.remove(f);
            }
        }
    }

    /* How far along (x, y, z) + t (dx, dy, dz) the first triangle is; more than 1 for none. */
    private static double ray(double x, double y, double z, double dx, double dy, double dz) {
        double best = 2.0;
        for (int i = 0; i < count; i++) {
            int o = i * 9;
            double ax = tris[o], ay = tris[o + 1], az = tris[o + 2];
            double ux = tris[o + 3] - ax, uy = tris[o + 4] - ay, uz = tris[o + 5] - az;
            double vx = tris[o + 6] - ax, vy = tris[o + 7] - ay, vz = tris[o + 8] - az;
            double px = dy * vz - dz * vy, py = dz * vx - dx * vz, pz = dx * vy - dy * vx;
            double det = ux * px + uy * py + uz * pz;
            if (Math.abs(det) < 1e-9) {
                continue;
            }
            double sx = x - ax, sy = y - ay, sz = z - az;
            double s = (sx * px + sy * py + sz * pz) / det;
            double qx = sy * uz - sz * uy, qy = sz * ux - sx * uz, qz = sx * uy - sy * ux;
            double r = (dx * qx + dy * qy + dz * qz) / det;
            double t = (vx * qx + vy * qy + vz * qz) / det;
            if (s >= 0 && r >= 0 && s + r <= 1 && t >= 0 && t < best) {
                best = t;
            }
        }
        return best;
    }

    private static final class Flying {
        final Entity entity;
        double[] rest;
        double dx, dy, dz = 1.0;
        boolean stuck;
        int age;

        Flying(Entity entity) {
            this.entity = entity;
        }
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
                    WorldType.field_77138_c), "crash"), new WorldProviderSurface(), new Profiler(), false);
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
            List<AxisAlignedBB> found = super.func_72945_a(entity, area); // placed blocks
            boxes(area, found);
            return found;
        }

        @Override
        public EnumDifficulty func_175659_aa() {
            return EnumDifficulty.NORMAL;
        }

        /* Lit TNT and arrows are moved here; dropped items and experience are not wanted. */
        @Override
        public boolean func_72838_d(Entity entity) {
            if (entity instanceof EntityItem || entity instanceof EntityXPOrb) {
                return false;
            }
            boolean added = super.func_72838_d(entity);
            if (added && (entity instanceof EntityTNTPrimed || entity instanceof EntityArrow)) {
                flying.add(new Flying(entity));
            }
            return added;
        }

        @Override
        public Explosion func_72885_a(Entity by, double x, double y, double z, float size, boolean fire, boolean smoke) {
            blasts.add(new double[] { x, y, z });
            return super.func_72885_a(by, x, y, z, size, fire, smoke);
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

        /* The game's own version wants a server world for its dust; only the damage is kept. */
        @Override
        protected void func_180433_a(double y, boolean onGround, Block block, BlockPos pos) {
            if (onGround) {
                if (field_70143_R > 0.0F) {
                    func_180430_e(field_70143_R, 1.0F);
                }
                field_70143_R = 0.0F;
            } else if (y < 0.0) {
                field_70143_R -= (float) y;
            }
        }

        /* A change of held item is sent to other players through a server world there is none of. */
        @Override
        public ItemStack func_71124_b(int slot) {
            return null;
        }

        void input(float forward, boolean jump) {
            field_70701_bs = forward;
            field_70702_br = 0.0F;
            field_70703_bu = jump;
        }
    }
}
