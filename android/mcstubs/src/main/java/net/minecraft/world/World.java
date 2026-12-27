package net.minecraft.world;
import java.util.List;
import net.minecraft.entity.Entity;
import net.minecraft.profiler.Profiler;
import net.minecraft.util.AxisAlignedBB;
import net.minecraft.world.chunk.IChunkProvider;
import net.minecraft.world.storage.ISaveHandler;
import net.minecraft.world.storage.WorldInfo;

public abstract class World {
    public final WorldProvider field_73011_w = null;
    protected IChunkProvider field_73020_y;
    protected World(ISaveHandler save, WorldInfo info, WorldProvider provider, Profiler profiler, boolean client) {}
    protected abstract IChunkProvider func_72970_h();
    protected abstract int func_152379_p();
    public List<AxisAlignedBB> func_72945_a(Entity entity, AxisAlignedBB area) { return null; }
    public final List<Entity> field_72996_f = null;
    public boolean func_175656_a(net.minecraft.util.BlockPos pos, net.minecraft.block.state.IBlockState state) { return false; }
    public net.minecraft.block.state.IBlockState func_180495_p(net.minecraft.util.BlockPos pos) { return null; }
    public boolean func_175698_g(net.minecraft.util.BlockPos pos) { return false; }
    public boolean func_72838_d(Entity entity) { return false; }
    public void func_72866_a(Entity entity, boolean force) {}
    public net.minecraft.world.chunk.Chunk func_72964_e(int x, int z) { return null; }
    public Explosion func_72885_a(Entity by, double x, double y, double z, float size, boolean fire, boolean smoke) { return null; }
    public EnumDifficulty func_175659_aa() { return null; }
    public final java.util.Random field_73012_v = null;
    public boolean func_180501_a(net.minecraft.util.BlockPos pos, net.minecraft.block.state.IBlockState state, int flags) { return false; }
    public void func_175684_a(net.minecraft.util.BlockPos pos, net.minecraft.block.Block block, int delay) {}
    public net.minecraft.util.MovingObjectPosition func_72933_a(net.minecraft.util.Vec3 from, net.minecraft.util.Vec3 to) { return null; }
}
