#ifndef DGR_TROPHIES_H
#define DGR_TROPHIES_H
#include <stdint.h>
/* Trophies of the console, through the NoTrpDrm plugin. Without the plugin or the package nothing happens and the game plays as usual.
   Call once after vita2d is ready: the first time it shows the system's window that installs the set. */
void trophies_init(void);
/* Bit n: trophy n is unlocked in the game. Can be called again and again: only the missing ones are given. */
void trophies_unlocked(uint64_t mask);
void trophies_fini(void);
#endif
