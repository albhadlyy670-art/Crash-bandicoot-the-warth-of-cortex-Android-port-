package nw.crashbridge.mixin;

import net.minecraft.client.render.Camera;
import net.minecraft.client.render.GameRenderer;
import nw.crashbridge.Overlay;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

/** SkyCraft's idea: Minecraft draws its blocks, mobs, hand and HUD on a clear picture, Crash draws the level. */
@Mixin(GameRenderer.class)
public class GameRendererMixin {
    /* Just before the terrain: the sky is already drawn, so wipe it. */
    @Inject(method = "renderCenter", at = @At(value = "CONSTANT", args = "stringValue=terrain"))
    private void crashbridge$clearSky(float tickDelta, long endTime, CallbackInfo info) {
        Overlay.clearWorld();
    }

    @Inject(method = "renderAboveClouds", at = @At("HEAD"), cancellable = true)
    private void crashbridge$noClouds(CallbackInfo info) {
        if (Overlay.active()) {
            info.cancel();
        }
    }

    /* The same field of view as Crash's camera, so that blocks stay where they are put. */
    @Inject(method = "getFov", at = @At("HEAD"), cancellable = true)
    private void crashbridge$fov(Camera camera, float tickDelta, boolean changing, CallbackInfoReturnable<Double> info) {
        if (Overlay.active() && changing) {
            info.setReturnValue(Overlay.fov());
        }
    }

    @Inject(method = "render(FJZ)V", at = @At("TAIL"))
    private void crashbridge$capture(float tickDelta, long startTime, boolean tick, CallbackInfo info) {
        Overlay.capture();
    }
}
