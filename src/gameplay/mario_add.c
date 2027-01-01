
/* --- for the CJ mod: paste this at the very end of mario.c ------------------------------------- */

/* The level's collision round `at` as triangles, 9 numbers each, in world units. */
int nw_terrain_tris(struct nuvec_s at, float *out, int max)
{
    m.origin = at;
    nw_m_surfaces(at);
    int count = nw_m_nsurf < max ? nw_m_nsurf : max;
    for (int i = 0; i < count; i++) {
        for (int k = 0; k < 3; k++) {
            struct nuvec_s w = nw_m_to_world((float)nw_m_surf[i].vertices[k][0], (float)nw_m_surf[i].vertices[k][1],
                                             (float)nw_m_surf[i].vertices[k][2]);
            *out++ = w.x;
            *out++ = w.y;
            *out++ = w.z;
        }
    }
    return count;
}
