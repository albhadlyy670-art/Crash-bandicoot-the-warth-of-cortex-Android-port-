package nw.crashbridge.mixin;

import net.minecraft.client.options.KeyBinding;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.gen.Accessor;

@Mixin(KeyBinding.class)
public interface KeyBindingAccessor {
    @Accessor("pressed")
    void crashbridge$setPressed(boolean pressed);

    @Accessor("timesPressed")
    int crashbridge$getTimesPressed();

    @Accessor("timesPressed")
    void crashbridge$setTimesPressed(int times);
}
