package nw.crashbridge;

import java.util.concurrent.atomic.AtomicInteger;
import net.fabricmc.api.ClientModInitializer;
import org.apache.logging.log4j.LogManager;
import org.apache.logging.log4j.Logger;

/** Writes to the log, once a second, how fast the client is really ticking. */
public class CrashBridge implements ClientModInitializer {
    public static final AtomicInteger TICKS = new AtomicInteger();
    private static final Logger LOG = LogManager.getLogger("crashbridge");

    @Override
    public void onInitializeClient() {
        Thread reporter = new Thread(() -> {
            long last = System.nanoTime();
            while (true) {
                try {
                    Thread.sleep(1000);
                } catch (InterruptedException e) {
                    return;
                }
                long now = System.nanoTime();
                double seconds = (now - last) / 1e9;
                last = now;
                LOG.info(String.format("ticks per second: %.1f (over %.1f s)",
                        TICKS.getAndSet(0) / seconds, seconds));
            }
        }, "crashbridge-report");
        reporter.setDaemon(true);
        reporter.start();
    }
}
