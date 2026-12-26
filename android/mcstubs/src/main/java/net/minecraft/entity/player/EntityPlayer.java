package net.minecraft.entity.player;
import com.mojang.authlib.GameProfile;
import net.minecraft.entity.EntityLivingBase;
import net.minecraft.world.World;

public abstract class EntityPlayer extends EntityLivingBase {
    public EntityPlayer(World world, GameProfile profile) {}
    public abstract boolean func_175149_v();
}
