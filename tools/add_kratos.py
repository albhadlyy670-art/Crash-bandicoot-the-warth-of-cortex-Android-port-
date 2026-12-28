#!/usr/bin/env python3
"""Run from the repository root, after copying kratos.c/.h into src/gameplay/."""
import re, sys
edits = {}
def sub(path, old, new, count=1):
    text = edits.get(path) or open(path, encoding="utf-8", newline="").read()
    if "\r\n" in text: old, new = old.replace("\n", "\r\n"), new.replace("\n", "\r\n")
    if old not in text: sys.exit(f"{path}: cannot find {old!r}; nothing was changed")
    edits[path] = text.replace(old, new, count)

if "NW_MOD_KRATOS" in open("src/gameplay/mods.h").read(): sys.exit("already added")
h, c, m = "src/gameplay/mods.h", "src/gameplay/mods.c", "src/gameplay/mario.c"
sub(h, "    NW_MODS_COUNT,", "    NW_MOD_KRATOS,        /* gameplay/kratos.c */\n    NW_MODS_COUNT,")
sub(c, '#include "gameplay/mario.h"', '#include "gameplay/mario.h"\n#include "gameplay/kratos.h"')
sub(c, '{ "zalith_craft", "ZALITH CRAFT" },', '{ "zalith_craft", "ZALITH CRAFT" },\n    { "kratos", "KRATOS" },')
sub(c, "nw_mario_set_root(root);", "nw_mario_set_root(root);\n    nw_kratos_set_root(root);")
sub(c, "char text[384];", "char text[512];")
sub(c, "    nw_mods.combo_square = square_combo;", "    nw_kratos_move(c, pad);\n    nw_mods.combo_square = square_combo;")
# Kratos shares Mario's hooks, so the decompiled game code needs no new patch.
sub(m, '#include "gameplay/mods.h"', '#include "gameplay/mods.h"\n#include "gameplay/kratos.h"')
sub(m, "bool nw_mario_active(const struct creature_s *c)", "static bool nw_m_active(const struct creature_s *c)")
sub(m, "!nw_mario_active(c) || nw_m_scripted(c)", "!nw_m_active(c) || nw_m_scripted(c)")
sub(m, "struct nupad_s *nw_mario_pad(", "bool nw_mario_active(const struct creature_s *c)\n{\n    return nw_m_active(c) || nw_kratos_active(c);\n}\n\nstruct nupad_s *nw_mario_pad(")
sub(m, "    static uint8_t white[8 * 8 * 4];\n    if (!nw_mario_active(c)", "    static uint8_t white[8 * 8 * 4];\n    if (nw_kratos_active(c)) {\n        nw_kratos_draw(c);\n        return;\n    }\n    if (!nw_m_active(c)")
cm = open("CMakeLists.txt", encoding="utf-8").read()
hit = re.search(r"^.*gameplay/mario\.c.*$", cm, re.M)
if hit: edits["CMakeLists.txt"] = cm[:hit.end()] + "\n" + hit.group().replace("mario.c", "kratos.c") + cm[hit.end():]
else: print("CMakeLists.txt: mario.c is not listed by name; check that kratos.c gets built")
for p, t in edits.items(): open(p, "w", encoding="utf-8", newline="").write(t)
print("KRATOS added:", ", ".join(edits))
