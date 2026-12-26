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
}
