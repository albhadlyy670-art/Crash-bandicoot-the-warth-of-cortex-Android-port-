package net.minecraft.entity.player;
import com.mojang.authlib.GameProfile;
import net.minecraft.entity.EntityLivingBase;
import net.minecraft.world.World;

public abstract class EntityPlayer extends EntityLivingBase {
    public EntityPlayer(World world, GameProfile profile) {}
    public abstract boolean func_175149_v();
    public void func_71034_by() {}
    public InventoryPlayer field_71071_by;
    public net.minecraft.util.FoodStats func_71024_bL() { return null; }
}
