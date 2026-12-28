package nw.crashbridge;

import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.nio.charset.StandardCharsets;
import java.util.Locale;
import net.fabricmc.api.ClientModInitializer;
import net.minecraft.client.MinecraftClient;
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
    private static double offX, offY, offZ;
    private static boolean driving;

    @Override
    public void onInitializeClient() {
        Thread net = new Thread(CrashBridge::listen, "crashbridge-net");
        net.setDaemon(true);
        net.start();
    }

    private static void listen() {
        try (DatagramSocket socket = new DatagramSocket(PORT, InetAddress.getByName("127.0.0.1"))) {
            LOG.info("listening for Crash on port " + PORT);
            byte[] buffer = new byte[512];
            while (true) {
                DatagramPacket in = new DatagramPacket(buffer, buffer.length);
                socket.receive(in);
                String[] part = new String(in.getData(), 0, in.getLength(), StandardCharsets.US_ASCII).split(" ");
                if (part[0].equals("HI") && !heardHello) {
                    heardHello = true;
                    LOG.info("Crash said hello, answering: " + state);
                }
                if (part[0].equals("T") && part.length == 10) {
                    if (!heardMove) {
                        heardMove = true;
                        LOG.info("Crash is sending movement");
                    }
                    input = part;
                    inputAt = System.currentTimeMillis();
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
                offX = Double.parseDouble(in[2]) - player.x;
                offY = Double.parseDouble(in[3]) - player.y;
                offZ = Double.parseDouble(in[4]) - player.z;
            }
            player.yaw = Float.parseFloat(in[6]);
            keys(client.options, Float.parseFloat(in[5]) > 0, in[7].equals("1"), in[8].equals("1"), in[9].equals("1"));
            position = String.format(Locale.ROOT, "P %d %.4f %.4f %.4f %d", place,
                    player.x + offX, player.y + offY, player.z + offZ, player.onGround ? 1 : 0);
        } catch (NumberFormatException ignored) {
            // a damaged packet
        }
    }

    private static void keys(GameOptions options, boolean forward, boolean jump, boolean sprint, boolean sneak) {
        press(options.keyForward, forward);
        press(options.keyJump, jump);
        press(options.keySprint, sprint);
        press(options.keySneak, sneak);
    }

    private static void press(KeyBinding key, boolean down) {
        ((KeyBindingAccessor) key).crashbridge$setPressed(down);
    }
}
