#ifndef NUWORLD_GAMEPLAY_KRATOS_H
#define NUWORLD_GAMEPLAY_KRATOS_H
#include <stdbool.h>
struct creature_s;
struct nupad_s;
void nw_kratos_set_root(const char *root);
bool nw_kratos_active(const struct creature_s *c); /* true only with kratos.nwm loaded */
void nw_kratos_move(struct creature_s *c, struct nupad_s *pad);
void nw_kratos_draw(struct creature_s *c);
#endif
