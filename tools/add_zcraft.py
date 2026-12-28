#!/usr/bin/env python3
"""Adds the ZALITH CRAFT entry to the existing files. Safe to run twice."""
from pathlib import Path


def edit(path, old, new):
    file = Path(path)
    text = file.read_bytes().decode()
    eol = "\r\n" if "\r\n" in text else "\n"
    old, new = old.replace("\n", eol), new.replace("\n", eol)
    if new in text:
        return
    if text.count(old) != 1:
        raise SystemExit(f"{path}: expected exactly one {old!r}")
    file.write_bytes(text.replace(old, new).encode())


edit("src/gameplay/mods.h", "    NW_MODS_COUNT,\n",
     "    NW_MOD_ZALITH_CRAFT,  /* Minecraft in ZalithLauncher moves Crash (gameplay/zcraft.c) */\n"
     "    NW_MODS_COUNT,\n")
MODS = "src/gameplay/mods.c"
edit(MODS, '#include "gameplay/mario.h"\n', '#include "gameplay/mario.h"\n#include "gameplay/zcraft.h"\n')
edit(MODS, '    { "peach_castle", "PEACH CASTLE" },\n',
     '    { "peach_castle", "PEACH CASTLE" },\n    { "zalith_craft", "ZALITH CRAFT" },\n')
edit(MODS, "    nw_mods.combo_square = square_combo;\n",
     "    if (nw_mods_on[NW_MOD_ZALITH_CRAFT] && nw_mods.ride == NW_MODS_RIDE_NONE) {\n"
     "        nw_zc_move(c, pad);\n"
     "    } else {\n"
     "        nw_zc_off();\n"
     "    }\n"
     "    nw_mods.combo_square = square_combo;\n")
edit("CMakeLists.txt", "src/platform/touch.c src/platform/mcjni.c)",
     "src/platform/touch.c src/platform/mcjni.c src/platform/zclink.c)")
edit("cmake/decomp.cmake", "src/gameplay/mods.c ", "src/gameplay/mods.c src/gameplay/zcraft.c ")
edit(MODS, "bool nw_mods_camera(struct cammtx_s *cam)\n{\n",
     "bool nw_mods_camera(struct cammtx_s *cam)\n{\n    if (nw_zc_camera(cam)) {\n        return true;\n    }\n")
edit(MODS, "void nw_mods_draw(void)\n{\n", "void nw_mods_draw(void)\n{\n    nw_zc_draw();\n")
MARIO = "src/gameplay/mario.c"
edit(MARIO, '#include "gameplay/mario.h"\n', '#include "gameplay/mario.h"\n#include "gameplay/zcraft.h"\n')
edit(MARIO, "    m.mtl_colour = m.mtl_decal = NULL;\n", "    m.mtl_colour = m.mtl_decal = NULL;\n    nw_zc_release();\n")
edit("src/platform/touch_hud.h", "    const uint32_t *art;",
     "    int no_bar; /* slots still take touches, but something else draws them */\n    const uint32_t *art;")
edit("src/platform/touch.c", "        nw_hotbar.visible--;\n        draw_bar(w, h);\n",
     "        nw_hotbar.visible--;\n        if (!nw_hotbar.no_bar) draw_bar(w, h);\n")
print("ZALITH CRAFT added")
