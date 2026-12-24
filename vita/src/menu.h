#ifndef DGR_MENU_H
#define DGR_MENU_H
#include <psp2/ctrl.h>
#include "core/text.h"
/* Kept in ux0:data/DGRS00001/settings.txt. find: 1 to look for the computer, 0 to use the address in host.txt. */
typedef struct { int language, music, volume, find, stats, femme, quick; } dgr_settings;
enum { MENU_PLAY, MENU_QUIT, MENU_PAIR };

void settings_load(dgr_settings *s);
/* Leaves today's date and the lines of Femme for the plugin (see plugin/femme.h). Cheap: call it all the time, it writes when the day changes, or now if asked. */
void femme_note(const dgr_settings *s, int now);
/* Loads pictures, font and music from the package. Whatever is missing is simply not shown. */
void menu_init(void);
/* The menu before the game. has_address: host.txt exists. After MENU_PAIR call it again with in_options = 1. */
int menu_run(dgr_settings *s, int has_address, int in_options);
void menu_fini(void);
/* Reads the buttons. In a build with DGR_TEST_KEYS they come from test-keys.txt: "milliseconds hexadecimal-buttons" on each line. */
void pad_read(SceCtrlData *pad);
#endif
