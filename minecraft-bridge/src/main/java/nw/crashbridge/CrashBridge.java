package nw.crashbridge;

import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.nio.charset.StandardCharsets;
import java.util.Locale;
import java.util.HashMap;
import java.util.Map;
import net.fabricmc.api.ClientModInitializer;
import net.minecraft.block.BlockState;
import net.minecraft.block.Blocks;
import net.minecraft.client.MinecraftClient;
import net.minecraft.server.MinecraftServer;
import net.minecraft.server.network.ServerPlayerEntity;
import net.minecraft.server.world.ServerWorld;
import net.minecraft.util.math.BlockPos;
import net.minecraft.world.dimension.DimensionType;
import net.minecraft.client.gui.screen.GameMenuScreen;
import net.minecraft.client.network.ClientPlayerEntity;
import net.minecraft.client.options.GameOptions;
import net.minecraft.client.options.KeyBinding;
import nw.crashbridge.mixin.KeyBindingAccessor;
import org.apache.logging.log4j.LogManager;
import org.apache.logging.log4j.Logger;

/**
 * Listens for the Crash game on this phone only. Crash sends the stick and buttons, the Minecraft
 * player moves with them, and its position goes back.
 *   in:  "HI"  or  "T place px py pz forward yaw jump sprint sneak"
 *   out: "HI ready"  or  "P place x y z onGround"
 *   in:  "S place batch part parts cx cy cz triangles..." : the level, built here out of barriers and slabs
 */
public class CrashBridge implements ClientModInitializer {
    private static final int PORT = 25599;
    private static final Logger LOG = LogManager.getLogger("crashbridge");
    private static boolean heardHello, heardMove;

    private static volatile String[] input;
    private static volatile long inputAt;
    private static volatile String state = "HI 0";
    private static volatile String position;

    private static int place = -1;
    private static double offX, offZ;
    private static volatile Level level;
    private static Level built;
    private static boolean arrived;
    private static final Map<BlockPos, BlockState> placed = new HashMap<>(); // server thread only

    private static class Level {
        int place, batch;
        double cx, cy, cz;
        String[][] parts;
    }
    private static boolean driving, attacked, used;
    static volatile double fov = 70;

    @Override
    public void onInitializeClient() {
        Thread net = new Thread(CrashBridge::listen, "crashbridge-net");
        net.setDaemon(true);
        net.start();
        Overlay.start();
    }

    private static void listen() {
        try (DatagramSocket socket = new DatagramSocket(PORT, InetAddress.getByName("127.0.0.1"))) {
            LOG.info("listening for Crash on port " + PORT);
            socket.setReceiveBufferSize(1 << 20);
            byte[] buffer = new byte[8192];
            Level next = null;
            while (true) {
                DatagramPacket in = new DatagramPacket(buffer, buffer.length);
                socket.receive(in);
                String[] part = new String(in.getData(), 0, in.getLength(), StandardCharsets.US_ASCII).split(" ");
                if (part[0].equals("HI") && !heardHello) {
                    heardHello = true;
                    LOG.info("Crash said hello, answering: " + state);
                }
                if (part[0].equals("T") && part.length == 16) {
                    if (!heardMove) {
                        heardMove = true;
                        LOG.info("Crash is sending movement");
                    }
                    input = part;
                    inputAt = System.currentTimeMillis();
                }
                if (part[0].equals("S") && part.length >= 8) {
                    int place = Integer.parseInt(part[1]), batch = Integer.parseInt(part[2]);
                    if (next == null || next.place != place || next.batch != batch) {
                        next = new Level();
                        next.place = place;
                        next.batch = batch;
                        next.cx = Double.parseDouble(part[5]);
                        next.cy = Double.parseDouble(part[6]);
                        next.cz = Double.parseDouble(part[7]);
                        next.parts = new String[Integer.parseInt(part[4])][];
                    }
                    next.parts[Integer.parseInt(part[3])] = part;
                    boolean whole = true;
                    for (String[] p : next.parts) {
                        whole &= p != null;
                    }
                    if (whole) {
                        level = next;
                        next = null;
                    }
                    continue;
                }
                String reply = part[0].equals("T") ? position : state;
                if (reply != null) {
                    byte[] out = reply.getBytes(StandardCharsets.US_ASCII);
                    socket.send(new DatagramPacket(out, out.length, in.getSocketAddress()));
                }
            }
        } catch (Exception e) {
            LOG.error("bridge stopped", e);
        }
    }

    /** Called on the game thread, before every client tick. */
    public static void tick(MinecraftClient client) {
        client.options.pauseOnLostFocus = false;
        ClientPlayerEntity player = client.player;
        state = player == null ? "HI 0" : "HI ready";
        String[] in = input;
        boolean live = player != null && in != null && System.currentTimeMillis() - inputAt < 500;
        if (!live) {
            if (driving) {
                keys(client.options, false, false, false, false);
                press(client.options.keyBack, false);
                press(client.options.keyLeft, false);
                press(client.options.keyRight, false);
                press(client.options.keyAttack, false);
                press(client.options.keyUse, false);
                attacked = used = false;
                driving = false;
            }
            position = null;
            return;
        }
        driving = true;
        // A pause menu would freeze the single-player world while Crash is playing.
        if (client.currentScreen instanceof GameMenuScreen) {
            client.openScreen(null);
        }
        try {
            int wanted = Integer.parseInt(in[1]);
            if (wanted != place) {
                // Crash's starting point is wherever the Minecraft player is standing now.
                place = wanted;
                // Whole blocks, so the level stays lined up with Minecraft's grid. Height is not shifted.
                offX = Math.floor(Double.parseDouble(in[2]) - player.x);
                offZ = Math.floor(Double.parseDouble(in[4]) - player.z);
                arrived = false;
                built = null;
            }
            Level now = level;
            MinecraftServer server = client.getServer();
            if (server != null && now != null && now != built && now.place == place) {
                boolean first = built == null;
                built = now;
                double ox = offX, oz = offZ;
                double x = Double.parseDouble(in[2]) - ox, y = Double.parseDouble(in[3]), z = Double.parseDouble(in[4]) - oz;
                server.execute(() -> build(server, now, ox, oz, first, x, y, z));
            }
            // Wait until the teleport has reached this side.
            if (!arrived) {
                arrived = built != null && Math.abs(player.x - (Double.parseDouble(in[2]) - offX)) < 2
                        && Math.abs(player.y - Double.parseDouble(in[3])) < 3
                        && Math.abs(player.z - (Double.parseDouble(in[4]) - offZ)) < 2;
                if (!arrived) {
                    position = null;
                    return;
                }
            }
            player.yaw = Float.parseFloat(in[6]);
            player.pitch = Float.parseFloat(in[12]);
            player.stepHeight = 1.0f; // Crash's slopes become whole-block steps
            player.abilities.flying = false; // two taps on jump would start creative flight
            if (server0(client) != null) {
                MinecraftServer running = server0(client);
                // The server checks every step the player takes, so it must be able to take the same ones.
                running.execute(() -> {
                    for (ServerPlayerEntity p : running.getPlayerManager().getPlayerList()) {
                        p.stepHeight = 1.0f;
                        p.abilities.flying = false;
                    }
                });
            }
            fov = Double.parseDouble(in[13]);
            client.options.bobView = false; // it would slide the blocks against Crash's picture
            float ahead = Float.parseFloat(in[5]), side = Float.parseFloat(in[11]);
            keys(client.options, ahead > 0, in[7].equals("1"), in[8].equals("1"), in[9].equals("1"));
            press(client.options.keyBack, ahead < 0);
            press(client.options.keyLeft, side < 0);
            press(client.options.keyRight, side > 0);
            boolean attack = in[14].equals("1"), use = in[15].equals("1");
            click(client.options.keyAttack, attack, attacked);
            click(client.options.keyUse, use, used);
            attacked = attack;
            used = use;
            player.inventory.selectedSlot = Math.max(0, Math.min(8, Integer.parseInt(in[10])));
            position = String.format(Locale.ROOT, "P %d %.4f %.4f %.4f %d %.0f", place,
                    player.x + offX, player.y, player.z + offZ, player.onGround ? 1 : 0, player.getHealth());
        } catch (NumberFormatException ignored) {
            // a damaged packet
        }
    }

    /** On the server thread: makes the blocks near the player match Crash's triangles. */
    private static void build(MinecraftServer server, Level data, double ox, double oz, boolean first,
            double x, double y, double z) {
        ServerWorld world = server.getWorld(DimensionType.OVERWORLD);
        Map<BlockPos, BlockState> wanted = new HashMap<>();
        for (String[] p : data.parts) {
            for (int i = 8; i + 8 < p.length; i += 9) {
                double[] v = new double[9];
                for (int k = 0; k < 9; k++) {
                    v[k] = Double.parseDouble(p[i + k]) - (k % 3 == 0 ? ox : k % 3 == 2 ? oz : 0);
                }
                voxels(wanted, v, data.cx - ox, data.cy, data.cz - oz);
            }
        }
        // Only the barriers are ours: blocks that the player has built stay.
        for (BlockPos pos : placed.keySet()) {
            if (!wanted.containsKey(pos) && world.getBlockState(pos).getBlock() == Blocks.BARRIER) {
                world.setBlockState(pos, Blocks.AIR.getDefaultState(), 2);
            }
        }
        for (Map.Entry<BlockPos, BlockState> e : wanted.entrySet()) {
            if (world.getBlockState(e.getKey()).isAir() && !inside(server, e.getKey())) {
                world.setBlockState(e.getKey(), e.getValue(), 2);
            }
        }
        placed.clear();
        placed.putAll(wanted);
        if (first) {
            LOG.info("built " + wanted.size() + " blocks, moving the player there");
            for (ServerPlayerEntity p : server.getPlayerManager().getPlayerList()) {
                p.abilities.invulnerable = true;
                p.networkHandler.requestTeleport(x, y, z, p.yaw, p.pitch);
            }
        }
    }

    /** Points all over one triangle, each turned into the block just behind the surface. */
    private static void voxels(Map<BlockPos, BlockState> out, double[] v, double cx, double cy, double cz) {
        double ux = v[3] - v[0], uy = v[4] - v[1], uz = v[5] - v[2];
        double wx = v[6] - v[0], wy = v[7] - v[1], wz = v[8] - v[2];
        double nx = uy * wz - uz * wy, ny = uz * wx - ux * wz, nz = ux * wy - uy * wx;
        double length = Math.sqrt(nx * nx + ny * ny + nz * nz);
        if (length < 1e-6) {
            return;
        }
        nx /= length;
        ny /= length;
        nz /= length;
        double longest = Math.max(Math.sqrt(ux * ux + uy * uy + uz * uz), Math.sqrt(wx * wx + wy * wy + wz * wz));
        int steps = (int) Math.min(400, Math.ceil(longest * 3) + 1);
        if (ny < -0.5) {
            return; // undersides and ceilings only leave unseen blocks in the way
        }
        boolean floor = ny > 0.45;
        // A crate comes as a sliver at its centre; a real wall is wide, and its blocks go wholly behind it.
        boolean wide = Math.max(Math.max(Math.abs(ux), Math.abs(uz)), Math.max(Math.abs(wx), Math.abs(wz))) > 0.2;
        double back = !floor && wide ? 0.5 : 0.05;
        for (int a = 0; a <= steps; a++) {
            for (int b = 0; a + b <= steps; b++) {
                double s = (double) a / steps, t = (double) b / steps;
                double x = v[0] + ux * s + wx * t - nx * back;
                double y = v[1] + uy * s + wy * t;
                double z = v[2] + uz * s + wz * t - nz * back;
                if (Math.abs(x - cx) > 12 || Math.abs(y - cy) > 12 || Math.abs(z - cz) > 12) {
                    continue;
                }
                int by;
                BlockState block = Blocks.BARRIER.getDefaultState(); // invisible: Crash draws the level
                // A floor goes under its surface, to the nearest whole block.
                // A wall stops at its top edge instead of standing a block above it.
                by = floor ? (int) Math.round(y) - 1 : (int) Math.floor(y - (wide ? 0.5 : ny * 0.05));
                BlockPos pos = new BlockPos((int) Math.floor(x), by, (int) Math.floor(z));
                if (out.get(pos) != Blocks.BARRIER.getDefaultState()) {
                    out.put(pos, block);
                }
                if (floor) { // two thick, so that there is always something underfoot
                    out.put(pos.down(), block);
                }
            }
        }
    }

    private static MinecraftServer server0(MinecraftClient client) {
        return client.getServer();
    }

    /** Is this block where a player's body is now? A barrier put there traps him or drops him through. */
    private static boolean inside(MinecraftServer server, BlockPos pos) {
        for (ServerPlayerEntity p : server.getPlayerManager().getPlayerList()) {
            if (pos.getX() + 1 > p.x - 0.35 && pos.getX() < p.x + 0.35 && pos.getZ() + 1 > p.z - 0.35
                    && pos.getZ() < p.z + 0.35 && pos.getY() + 1 > p.y + 0.05 && pos.getY() < p.y + 1.8) {
                return true;
            }
        }
        return false;
    }

    private static void keys(GameOptions options, boolean forward, boolean jump, boolean sprint, boolean sneak) {
        press(options.keyForward, forward);
        press(options.keyJump, jump);
        press(options.keySprint, sprint);
        press(options.keySneak, sneak);
    }

    /** Holding is not enough for a first hit or placement: the game also counts the clicks. */
    private static void click(KeyBinding key, boolean down, boolean wasDown) {
        press(key, down);
        if (down && !wasDown) {
            KeyBindingAccessor counter = (KeyBindingAccessor) key;
            counter.crashbridge$setTimesPressed(counter.crashbridge$getTimesPressed() + 1);
        }
    }

    private static void press(KeyBinding key, boolean down) {
        ((KeyBindingAccessor) key).crashbridge$setPressed(down);
    }
}
