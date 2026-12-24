#ifndef DGR_TEXT_H
#define DGR_TEXT_H
/* Every text shown to the player, on the Vita and on the computer, in all the languages. English is the default. */
enum { DGR_LANGUAGES = 6 };
typedef enum {
#define X(id, ...) DGR_T_##id,
#include "text.inc"
#undef X
    DGR_T_COUNT
} dgr_text_id;

extern const char *const dgr_language_names[DGR_LANGUAGES]; /* in their own language */
extern const char *const dgr_language_codes[DGR_LANGUAGES]; /* en, it... */
/* 0, English, if the code is unknown or NULL. */
int dgr_language(const char *code);
const char *dgr_text(int language, dgr_text_id id);
/* The computer sends "#" and a number, and the Vita shows that text in its own language. Any other text is returned as it is. */
const char *dgr_text_received(int language, const char *text);
#endif
