/* When Femme writes and what: no system calls, so vita/tests/test_femme.c can try every day on a computer.
 *
 * The app writes femme.txt: "1 20261224" (messages on, last day the bubble was open) and then FEMME_LINES lines, in the chosen language.
 * The plugin keeps femme-state.txt: "I 20261225 0003" (how the last sending went, its day, how many so far). */
#ifndef DGR_FEMME_H
#define DGR_FEMME_H
#include <stdint.h>

enum { FEMME_LINES = 12, FEMME_CHARACTERS = 62, FEMME_STATE = 16,
       FEMME_BLOCK = 0x470 }; /* what the system reads: with less, the Home screen crashes */
typedef struct { int on, played; const char *line[FEMME_LINES]; int bytes[FEMME_LINES]; } femme_list;

static inline int femme_number(const char *p, int digits) {
    int v = 0;
    for (int i = 0; i < digits; i++) { if (p[i] < '0' || p[i] > '9') return -1; v = v * 10 + p[i] - '0'; }
    return v;
}
/* 20261224 -> a count of days, to subtract dates. */
static inline int femme_days(int date) {
    int y = date / 10000, m = date / 100 % 100, d = date % 100;
    if (m < 3) { y--; m += 12; }
    return 365 * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + d;
}
/* 0 unless the file is whole: the app may have been stopped while writing. */
static inline int femme_read(femme_list *l, const char *p, int n) {
    const char *end = p + n;
    if (n < 11 || (p[0] != '0' && p[0] != '1') || p[1] != ' ' || p[10] != '\n' || (l->played = femme_number(p + 2, 8)) < 0) return 0;
    l->on = p[0] == '1'; p += 11;
    for (int i = 0; i < FEMME_LINES; i++) {
        l->line[i] = p;
        while (p < end && *p != '\n') p++;
        if (p == end) return 0;
        l->bytes[i] = (int)(p++ - l->line[i]);
    }
    return 1;
}
/* How many messages are due in this many days away: on days 1, 3, 5 and 7, then every third day for three weeks, then once a week. */
static inline int femme_due(int away) {
    int n = 0;
    for (int d = 1; d <= away && d < 3660; d++) n += d <= 7 ? d % 2 : d <= 28 ? (d - 7) % 3 == 0 : (d - 28) % 7 == 0;
    return n;
}
/* The hour changes from day to day, between 12 and 20. */
static inline int femme_hour(int today) { return 12 + (int)((uint32_t)femme_days(today) * 2654435761u >> 16) % 9; }
/* The line to send now, or -1. sent: day of the last message (0: none); count: how many so far, to vary. */
static inline int femme_choose(const femme_list *l, int today, int hour, int sent, int count) {
    int played = femme_days(l->played), away = femme_days(today) - played;
    if (!l->on || away < 1 || sent == today || hour < femme_hour(today) || hour >= 23) return -1;
    if (femme_due(away) <= (sent > l->played ? femme_due(femme_days(sent) - played) : 0)) return -1;
    return (away < 3 ? 0 : away < 7 ? 4 : 8) + count % 4;
}
/* UTF-8 to the block the system wants. Returns the characters, 0 if the text cannot be sent. */
static inline int femme_block(uint16_t block[FEMME_BLOCK / 2], const char *text, int bytes) {
    const uint8_t *p = (const uint8_t *)text, *end = p + bytes; int n = 0;
    for (int i = 0; i < FEMME_BLOCK / 2; i++) block[i] = 0;
    while (p < end) {
        uint32_t c = *p++; int more = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : -1;
        if (more) c &= 0x3f >> (more & 3);
        int bad = n == FEMME_CHARACTERS || (!more && c < 0x20) || more < 0 || end - p < more;
        for (; !bad && more; more--) { bad = (*p & 0xc0) != 0x80; c = c << 6 | (*p++ & 0x3f); }
        if (bad) { block[0] = 0; return 0; }
        block[n++] = (uint16_t)c;
    }
    return n;
}
static inline void femme_state(char out[FEMME_STATE], char letter, int day, int count) {
    out[0] = letter; out[1] = out[10] = ' '; out[15] = '\n';
    for (int i = 9; i > 1; i--, day /= 10) out[i] = (char)('0' + day % 10);
    for (int i = 14; i > 10; i--, count /= 10) out[i] = (char)('0' + count % 10);
}
#endif
