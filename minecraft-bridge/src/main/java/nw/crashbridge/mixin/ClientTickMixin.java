package nw.crashbridge.mixin;

import net.minecraft.client.MinecraftClient;
import nw.crashbridge.CrashBridge;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(MinecraftClient.class)
public class ClientTickMixin {
    @Inject(method = "tick", at = @At("HEAD"))
    private void crashbridge$count(CallbackInfo info) {
        // Keep the game from opening the pause menu when another app is in front.
        ((MinecraftClient) (Object) this).options.pauseOnLostFocus = false;
        CrashBridge.TICKS.incrementAndGet();
    }
}
