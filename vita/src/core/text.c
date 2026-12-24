#include "text.h"
#include <stdlib.h>
#include <string.h>

const char *const dgr_language_names[DGR_LANGUAGES] = {"English", "Italiano", "Español", "Français", "Deutsch", "Português"};
const char *const dgr_language_codes[DGR_LANGUAGES] = {"en", "it", "es", "fr", "de", "pt"};
static const char *const texts[DGR_T_COUNT][DGR_LANGUAGES] = {
#define X(id, ...) {__VA_ARGS__},
#include "text.inc"
#undef X
};

int dgr_language(const char *code) {
    for (int i = 0; code && i < DGR_LANGUAGES; i++) if (!strcmp(code, dgr_language_codes[i])) return i;
    return 0;
}
const char *dgr_text(int language, dgr_text_id id) {
    if ((unsigned)id >= DGR_T_COUNT) return "";
    return texts[id][language < 0 || language >= DGR_LANGUAGES ? 0 : language];
}
const char *dgr_text_received(int language, const char *text) {
    if (text[0] != '#') return text;
    char *end; long n = strtol(text + 1, &end, 10);
    return end == text + 1 || *end || n < 0 || n >= DGR_T_COUNT ? "" : dgr_text(language, (dgr_text_id)n);
}
