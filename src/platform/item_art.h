/* BLOCK BUILD's own 8x8 item art, for the item bar and the held item. */
#ifndef NUWORLD_PLATFORM_ITEM_ART_H
#define NUWORLD_PLATFORM_ITEM_ART_H

#define NW_ITEMS 5 /* ember blade, spring bow, bolts, boom crate, sparker */

static const char *const nw_item_art[NW_ITEMS][8] = {
    { "......bb", ".....bab", "....bab.", "...bab..", "g.bab...", ".gab....", ".cg.....", "c..g...." },
    { "..ffff..", ".f...e..", "f....e..", "g....e..", "g....e..", "f....e..", ".f...e..", "..ffff.." },
    { ".....aaa", "......aa", ".....d.a", "....d...", "...d....", "g.d.....", ".g......", "g.g....." },
    { "cccccccc", "cffffffc", "cggggggc", "cgcgcgcc", "cggggggc", "cffffffc", "cffffffc", "cccccccc" },
    { "....b...", "...bgb..", "...ggb..", "....g...", "..aaaa..", "..affa..", "..affa..", "..aaaa.." },
};

static inline void nw_item_colour(char k, unsigned char rgb[3])
{
    static const unsigned char pal[][4] = {
        { 'a', 205, 212, 228 }, { 'b', 255, 112, 40 }, { 'c', 56, 46, 64 }, { 'd', 160, 108, 58 },
        { 'e', 235, 235, 235 }, { 'f', 126, 72, 178 }, { 'g', 255, 190, 44 },
    };
    for (int i = 0; i < 7; i++) {
        if (pal[i][0] == (unsigned char)k) {
            rgb[0] = pal[i][1], rgb[1] = pal[i][2], rgb[2] = pal[i][3];
            return;
        }
    }
}

#endif
