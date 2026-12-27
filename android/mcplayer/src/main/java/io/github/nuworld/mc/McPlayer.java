package io.github.nuworld.mc;

import com.mojang.authlib.GameProfile;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import net.minecraft.client.model.ModelPlayer;
import net.minecraft.client.model.ModelRenderer;
import net.minecraft.client.model.PositionTextureVertex;
import net.minecraft.client.model.TexturedQuad;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Iterator;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.Set;
import net.minecraft.block.state.IBlockState;
import net.minecraft.util.EnumFacing;
import net.minecraft.util.MovingObjectPosition;
import net.minecraft.util.Vec3;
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
            THING_SWING = 6, THING_FIRE = 7, THING_BURNING = 8;
    private static final int STRIDE = 8, FIRST = 8, THINGS = 64;

    /* Every block the game's code has put in the world, and the unseen stone put under the ones that
       stand on the Crash level, which the game's code cannot see as ground. */
    private static final Set<BlockPos> cells = new LinkedHashSet<BlockPos>();
    private static final Set<BlockPos> supports = new HashSet<BlockPos>();
    private static final Map<BlockPos, Double> floors = new HashMap<BlockPos, Double>();
    private static final Map<BlockPos, Block> due = new LinkedHashMap<BlockPos, Block>();
    private static final Map<BlockPos, Long> when = new HashMap<BlockPos, Long>();
    private static long time;
    private static final List<Flying> flying = new ArrayList<Flying>();
    private static final List<double[]> blasts = new ArrayList<double[]>();
    private static boolean held, attacked;
    private static BlockPos breaking;
    private static float broken;
    private static int age;
    private static ModelPlayer model;
    /* Where the pose begins in act's array: six parts of six quads of four x, y, z, u, v, and the hand. */
    private static final int POSE = FIRST + THINGS * STRIDE, POSE_SIZE = 6 * 6 * 4 * 5 + 3;
    private static int drawn;

    private McPlayer() {}

    public static void init() {
        if (player != null) {
            return;
        }
        Bootstrap.func_151354_b();
        world = new CrashWorld();
        model = new ModelPlayer(0.0F, false);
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
        for (BlockPos at : new ArrayList<BlockPos>(cells)) {
            world.func_175698_g(at);
        }
        for (BlockPos at : new ArrayList<BlockPos>(supports)) {
            world.func_175698_g(at);
        }
        cells.clear();
        supports.clear();
        floors.clear();
        due.clear();
        when.clear();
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
        player.func_70066_B(); // a new start is not on fire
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
        int chosen = Math.max(0, Math.min(ITEMS.length - 1, slot.intValue() & 0xFF));
        boolean attack = (slot.intValue() & 0x100) != 0; // the left button held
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
                if (drawn++ == 0) {
                    stack.func_77957_a(world, player); // the bow's own draw, counted by the player
                }
            } else if (released && drawn > 0) {
                player.field_70125_A = -4.0F; // a little above level
                player.func_71034_by(); // the bow's own release, with its own arrow
                player.field_70125_A = 0.0F;
                drawn = 0;
            }
        } else if (pressed && have) {
            if (chosen == SWORD) {
                player.func_71038_i();
                swung = true;
            } else {
                useOnGround(stack);
            }
        }
        if (attack(attack)) {
            swung = true;
        }
        blockTicks();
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
        if (player.func_70027_ad()) {
            n = thing(out, n, THING_BURNING, 0, player.field_70165_t, player.field_70163_u, player.field_70161_v, 0, 0, 0);
        }
        Block grass = Block.func_149684_b("grass"), tnt = Block.func_149684_b("tnt"), fire = Block.func_149684_b("fire");
        for (Iterator<BlockPos> it = cells.iterator(); it.hasNext();) {
            BlockPos at = it.next();
            Block there = world.func_180495_p(at).func_177230_c();
            int kind = there == tnt ? THING_TNT : there == grass ? THING_GRASS : there == fire ? THING_FIRE : 0;
            if (kind == 0) {
                it.remove(); // blown up or burnt out
                floors.remove(at);
                continue;
            }
            Double floor = kind == THING_FIRE ? floors.get(at) : null;
            n = thing(out, n, kind, 0, at.func_177958_n(), floor == null ? at.func_177956_o() : floor.doubleValue(),
                    at.func_177952_p(), 0, 0, 0);
        }
        out[7] = n;
        if (out.length >= POSE + POSE_SIZE) {
            pose(out, chosen, have && chosen == BOW && down);
        }
        if (out[0] <= 0.0F) {
            clear();
            newPlayer(); // the game is told once, and a fresh one is ready for the next life
        }
    }

    /* The block looked at, if it is one the game's code put there. */
    private static BlockPos lookedAt() {
        double yaw = Math.toRadians(player.field_70177_z), pitch = Math.toRadians(40.0);
        double x = player.field_70165_t, y = player.field_70163_u + 1.62, z = player.field_70161_v;
        MovingObjectPosition hit = world.func_72933_a(new Vec3(x, y, z), new Vec3(x - Math.sin(yaw) * Math.cos(pitch) * 4.5,
                y - Math.sin(pitch) * 4.5, z + Math.cos(yaw) * Math.cos(pitch) * 4.5));
        if (hit == null) {
            return null;
        }
        BlockPos at = hit.func_178782_a();
        return supports.contains(at) ? null : at;
    }

    /*
     * The left button. On a block it breaks it, at the speed the game's own code gives for that block and
     * what is held; on nothing it is one swing. True when it swung at nothing.
     */
    private static boolean attack(boolean down) {
        boolean pressed = down && !attacked;
        attacked = down;
        BlockPos at = down ? lookedAt() : null;
        if (at == null || !at.equals(breaking)) {
            breaking = at;
            broken = 0.0F;
        }
        if (at != null) {
            player.func_71038_i();
            broken += world.func_180495_p(at).func_177230_c().func_180647_a(player, world, at);
            if (broken >= 1.0F) {
                world.func_175698_g(at);
                breaking = null;
                broken = 0.0F;
            }
            return false;
        }
        if (pressed) {
            player.func_71038_i();
        }
        return pressed;
    }

    /*
     * The body as Minecraft's own player model has it: its boxes, its skin coordinates and its animation.
     * Only the drawing is left to the Crash engine. Written as pixels to his right, up from his feet, and
     * forward, with u and v from 0 to 1 over the skin.
     */
    private static void pose(float[] out, int chosen, boolean aiming) {
        model.field_78120_m = player.field_71071_by.field_70462_a[chosen] == null ? 0 : 1;
        model.field_78117_n = player.func_70093_af();
        model.field_78118_o = aiming;
        model.field_78093_q = false;
        model.field_78095_p = player.func_70678_g(1.0F);
        model.func_78087_a(player.field_70754_ba, player.field_70721_aZ, ++age, 0.0F, 0.0F, 0.0625F, player);
        ModelRenderer[] parts = { model.field_78116_c, model.field_78115_e, model.field_178723_h,
                model.field_178724_i, model.field_178721_j, model.field_178722_k };
        int n = POSE;
        for (ModelRenderer part : parts) {
            Object box = part.field_78804_l.get(0);
            for (TexturedQuad quad : (TexturedQuad[]) quads(box)) {
                for (PositionTextureVertex v : quad.field_78239_a) {
                    Vec3 p = v.field_78243_a;
                    n = turned(out, n, part, p.field_72450_a, p.field_72448_b, p.field_72449_c);
                    out[n++] = v.field_78241_b;
                    out[n++] = v.field_78242_c;
                }
            }
        }
        turned(out, n, model.field_178723_h, -1.0, 9.0, -1.0); // the right hand
    }

    /* A model's point as ModelRenderer places it: about x, then y, then z, then moved to the joint. */
    private static int turned(float[] out, int n, ModelRenderer part, double x, double y, double z) {
        double s = Math.sin(part.field_78795_f), c = Math.cos(part.field_78795_f);
        double y1 = y * c - z * s, z1 = y * s + z * c;
        s = Math.sin(part.field_78796_g);
        c = Math.cos(part.field_78796_g);
        double x2 = x * c + z1 * s, z2 = z1 * c - x * s;
        s = Math.sin(part.field_78808_h);
        c = Math.cos(part.field_78808_h);
        double x3 = x2 * c - y1 * s, y3 = x2 * s + y1 * c;
        /* The model's y is down from the neck and its front is -z. */
        out[n] = (float) -(x3 + part.field_78800_c);
        out[n + 1] = (float) (24.0 - (y3 + part.field_78797_d));
        out[n + 2] = (float) -(z2 + part.field_78798_e);
        return n + 3;
    }

    private static Object quads(Object box) {
        try {
            Field field = box.getClass().getDeclaredField("field_78254_i");
            field.setAccessible(true);
            return field.get(box);
        } catch (ReflectiveOperationException e) {
            throw new IllegalStateException(e);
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

    private static int down(double v) {
        return (int) Math.floor(v);
    }

    /*
     * Right click, in the order the game does it: the block looked at first, then the item on it. The Crash
     * ground is no block to the game, so where the look meets it, unseen stone goes under that spot.
     */
    private static void useOnGround(ItemStack stack) {
        double yaw = Math.toRadians(player.field_70177_z), pitch = Math.toRadians(40.0);
        double x = player.field_70165_t, y = player.field_70163_u + 1.62, z = player.field_70161_v;
        double dx = -Math.sin(yaw) * Math.cos(pitch) * 4.5, dy = -Math.sin(pitch) * 4.5,
                dz = Math.cos(yaw) * Math.cos(pitch) * 4.5;
        MovingObjectPosition hit = world.func_72933_a(new Vec3(x, y, z), new Vec3(x + dx, y + dy, z + dz));
        double blockAt = 2.0, groundAt = 2.0;
        if (hit != null) {
            double hx = hit.field_72307_f.field_72450_a - x, hy = hit.field_72307_f.field_72448_b - y,
                    hz = hit.field_72307_f.field_72449_c - z;
            blockAt = Math.sqrt(hx * hx + hy * hy + hz * hz) / 4.5;
        }
        groundAt = ray(x, y, z, dx, dy, dz);
        player.field_70125_A = 40.0F;
        BlockPos on = null, made = null;
        EnumFacing side = null;
        if (hit != null && blockAt <= 1.0 && blockAt < groundAt + 0.02 && !supports.contains(hit.func_178782_a())) {
            on = hit.func_178782_a();
            side = hit.field_178784_b;
        } else if (groundAt <= 1.0) {
            double sx = x + dx * groundAt, sy = y + dy * groundAt, sz = z + dz * groundAt;
            /* DOWN, UP, NORTH, SOUTH, WEST, EAST */
            BlockPos space;
            if (ray(sx - dx * 0.02, sy + 0.3, sz - dz * 0.02, 0.0, -0.45, 0.0) <= 1.0) {
                side = EnumFacing.values()[1];
                space = new BlockPos(down(sx), down(sy + 0.05), down(sz));
                on = new BlockPos(space.func_177958_n(), space.func_177956_o() - 1, space.func_177952_p());
            } else if (Math.abs(dx) > Math.abs(dz)) {
                side = EnumFacing.values()[dx > 0 ? 4 : 5];
                space = new BlockPos(down(sx - Math.signum(dx) * 0.05), down(sy), down(sz));
                on = new BlockPos(space.func_177958_n() + (dx > 0 ? 1 : -1), space.func_177956_o(), space.func_177952_p());
            } else {
                side = EnumFacing.values()[dz > 0 ? 2 : 3];
                space = new BlockPos(down(sx), down(sy), down(sz - Math.signum(dz) * 0.05));
                on = new BlockPos(space.func_177958_n(), space.func_177956_o(), space.func_177952_p() + (dz > 0 ? 1 : -1));
            }
            if (world.func_180495_p(on).func_177230_c() == Block.func_149684_b("air")) {
                supports.add(on);
                made = on;
                world.func_175656_a(on, Block.func_149684_b("stone").func_176223_P());
            }
            if (side == EnumFacing.values()[1]) {
                floors.put(space, sy);
            }
        }
        if (on != null) {
            int before = cells.size();
            IBlockState state = world.func_180495_p(on);
            boolean used = state.func_177230_c().func_180639_a(world, on, state, player, side, 0.5F, 1.0F, 0.5F);
            if (!used && (player.field_71071_by.field_70461_c == TNT || player.field_71071_by.field_70461_c == GRASS)) {
                place(on, side, stack);
            } else if (!used) {
                stack.func_179546_a(player, world, on, side, 0.5F, 1.0F, 0.5F); // flint and steel's own code
            }
            if (made != null && cells.size() == before && !used) {
                world.func_175698_g(made); // nothing took it
                supports.remove(made);
            }
        }
        player.field_70125_A = 0.0F;
    }

    /*
     * The block goes beside the face looked at. The game's own item does the same, but also asks the running
     * server about saved block data, and that class needs a desktop library Android does not have.
     */
    private static void place(BlockPos on, EnumFacing side, ItemStack stack) {
        int[][] step = { { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 }, { -1, 0, 0 }, { 1, 0, 0 } };
        int[] s = step[Arrays.asList(EnumFacing.values()).indexOf(side)];
        BlockPos at = new BlockPos(on.func_177958_n() + s[0], on.func_177956_o() + s[1], on.func_177952_p() + s[2]);
        boolean inside = at.func_177958_n() == down(player.field_70165_t) && at.func_177952_p() == down(player.field_70161_v)
                && at.func_177956_o() >= down(player.field_70163_u) && at.func_177956_o() <= down(player.field_70163_u + 1.8);
        if (!inside && world.func_180495_p(at).func_177230_c() == Block.func_149684_b("air")) {
            String name = player.field_71071_by.field_70461_c == TNT ? "tnt" : "grass";
            world.func_175656_a(at, Block.func_149684_b(name).func_176223_P());
            stack.field_77994_a--;
        }
    }

    /* What a server does for blocks that asked to be looked at again: fire burns, spreads and goes out. */
    private static void blockTicks() {
        time++;
        for (BlockPos at : new ArrayList<BlockPos>(due.keySet())) {
            if (when.get(at).longValue() > time) {
                continue;
            }
            Block block = due.remove(at);
            when.remove(at);
            IBlockState state = world.func_180495_p(at);
            if (state.func_177230_c() == block) {
                block.func_180650_b(world, at, state, world.field_73012_v);
            }
        }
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
            for (Iterator<AxisAlignedBB> it = found.iterator(); it.hasNext();) {
                AxisAlignedBB box = it.next(); // the unseen stone is walked through: the level is the floor
                if (supports.contains(new BlockPos(down(box.field_72340_a), down(box.field_72338_b), down(box.field_72339_c)))) {
                    it.remove();
                }
            }
            boxes(area, found);
            return found;
        }

        /* Every change to a block passes here. */
        @Override
        public boolean func_180501_a(BlockPos pos, IBlockState state, int flags) {
            boolean set = super.func_180501_a(pos, state, flags);
            BlockPos at = new BlockPos(pos.func_177958_n(), pos.func_177956_o(), pos.func_177952_p());
            if (set && state.func_177230_c() == Block.func_149684_b("air")) {
                supports.remove(at);
            } else if (set && !supports.contains(at)) {
                cells.add(at);
            }
            return set;
        }

        @Override
        public void func_175684_a(BlockPos pos, Block block, int delay) {
            BlockPos at = new BlockPos(pos.func_177958_n(), pos.func_177956_o(), pos.func_177952_p());
            due.put(at, block);
            when.put(at, time + Math.max(1, delay));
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
