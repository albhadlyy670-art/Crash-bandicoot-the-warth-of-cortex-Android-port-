#!/usr/bin/env python3
"""Adds the ZALITH CRAFT hooks to the existing files. Safe to run again, also after other mods are
added: each change is recognised by its own marker, and doubled ones are taken out."""
from pathlib import Path


def load(path):
    text = Path(path).read_bytes().decode()
    return text, "\r\n" if "\r\n" in text else "\n"


def save(path, text):
    Path(path).write_bytes(text.encode())


def once(path, block):
    """Takes out every copy of `block` after the first."""
    text, eol = load(path)
    block = block.replace("\n", eol)
    first = text.find(block)
    if first < 0:
        return
    end = first + len(block)
    save(path, text[:end] + text[end:].replace(block, ""))


def edit(path, marker, old, new):
    text, eol = load(path)
    if marker.replace("\n", eol) in text:
        return
    old, new = old.replace("\n", eol), new.replace("\n", eol)
    if text.count(old) != 1:
        raise SystemExit(f"{path}: expected exactly one {old!r}")
    save(path, text.replace(old, new))


H = "src/gameplay/mods.h"
MODS = "src/gameplay/mods.c"
MARIO = "src/gameplay/mario.c"

ENTRY = "    NW_MOD_ZALITH_CRAFT,  /* Minecraft in ZalithLauncher moves Crash (gameplay/zcraft.c) */\n"
INCLUDE = '#include "gameplay/zcraft.h"\n'
NAME = '    { "zalith_craft", "ZALITH CRAFT" },\n'
MOVE = ("    if (nw_mods_on[NW_MOD_ZALITH_CRAFT] && nw_mods.ride == NW_MODS_RIDE_NONE) {\n"
        "        nw_zc_move(c, pad);\n"
        "    } else {\n"
        "        nw_zc_off();\n"
        "    }\n")

once(H, ENTRY)
once(MODS, INCLUDE)
once(MODS, NAME)
once(MODS, MOVE)

edit(H, "NW_MOD_ZALITH_CRAFT,", "    NW_MODS_COUNT,\n", ENTRY + "    NW_MODS_COUNT,\n")
edit(MODS, INCLUDE, '#include "gameplay/mario.h"\n', '#include "gameplay/mario.h"\n' + INCLUDE)
edit(MODS, '"zalith_craft"', '    { "peach_castle", "PEACH CASTLE" },\n',
     '    { "peach_castle", "PEACH CASTLE" },\n' + NAME)
edit(MODS, "nw_zc_move(c, pad);", "    nw_mods.combo_square = square_combo;\n",
     MOVE + "    nw_mods.combo_square = square_combo;\n")
edit(MODS, "nw_zc_camera(cam)", "bool nw_mods_camera(struct cammtx_s *cam)\n{\n",
     "bool nw_mods_camera(struct cammtx_s *cam)\n{\n    if (nw_zc_camera(cam)) {\n        return true;\n    }\n")
edit(MODS, "nw_zc_draw();", "void nw_mods_draw(void)\n{\n", "void nw_mods_draw(void)\n{\n    nw_zc_draw();\n")
edit("CMakeLists.txt", "src/platform/zclink.c", "src/platform/mcjni.c",
     "src/platform/mcjni.c src/platform/zclink.c")
edit("cmake/decomp.cmake", "src/gameplay/zcraft.c", "src/gameplay/mods.c ",
     "src/gameplay/mods.c src/gameplay/zcraft.c ")
edit(MARIO, INCLUDE, '#include "gameplay/mario.h"\n', '#include "gameplay/mario.h"\n' + INCLUDE)
edit(MARIO, "nw_zc_release();", "    m.mtl_colour = m.mtl_decal = NULL;\n",
     "    m.mtl_colour = m.mtl_decal = NULL;\n    nw_zc_release();\n")
edit("src/platform/touch_hud.h", "int no_bar;", "    const uint32_t *art;",
     "    int no_bar; /* slots still take touches, but something else draws them */\n    const uint32_t *art;")
edit("src/platform/touch.c", "nw_hotbar.no_bar", "        nw_hotbar.visible--;\n        draw_bar(w, h);\n",
     "        nw_hotbar.visible--;\n        if (!nw_hotbar.no_bar) draw_bar(w, h);\n")
print("ZALITH CRAFT added")
