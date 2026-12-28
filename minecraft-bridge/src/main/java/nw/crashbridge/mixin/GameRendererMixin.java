package nw.crashbridge.mixin;

import net.minecraft.client.render.GameRenderer;
import nw.crashbridge.Overlay;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** SkyCraft's idea: Minecraft draws its own hand and HUD on a clear picture, the other game draws the world. */
@Mixin(GameRenderer.class)
public class GameRendererMixin {
    @Inject(method = "renderCenter", at = @At(value = "INVOKE",
            target = "Lnet/minecraft/client/render/GameRenderer;renderHand(Lnet/minecraft/client/render/Camera;F)V"))
    private void crashbridge$clearWorld(float tickDelta, long endTime, CallbackInfo info) {
        Overlay.clearWorld();
    }

    @Inject(method = "render(FJZ)V", at = @At("TAIL"))
    private void crashbridge$capture(float tickDelta, long startTime, boolean tick, CallbackInfo info) {
        Overlay.capture();
    }
}
