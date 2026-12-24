/* The messages of Femme: length in every language, days and hours, damaged files. */
#include "../plugin/femme.h"
#include "../src/core/text.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static int bad;
static void ok(int c, const char *what) { printf("%s   %s\n", c ? "ok" : "FAIL", what); bad |= !c; }
static int date_after(int days) { struct tm t = {0}; t.tm_year = 126; t.tm_mon = 11; t.tm_mday = 24 + days; t.tm_hour = 12; mktime(&t); return (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday; }

int main(void) {
    uint16_t block[FEMME_BLOCK / 2]; char file[4096]; femme_list l; int fits = 1;
    for (int g = 0; g < DGR_LANGUAGES; g++) for (int i = 0; i < FEMME_LINES; i++) {
        const char *t = dgr_text(g, (dgr_text_id)(DGR_T_FEMME_1 + i));
        if (!femme_block(block, t, (int)strlen(t))) { fits = 0; printf("     too long or damaged: %s\n", t); }
    }
    ok(fits, "every line fits in a notification, in every language");
    ok(femme_block(block, "è♥", 5) == 2 && block[0] == 0xe8 && block[1] == 0x2665 && !block[2], "accents and hearts are converted");
    ok(!femme_block(block, "\xe2\x99", 2) && !femme_block(block, "a\n", 2) && !femme_block(block, "", 0), "damaged text is refused");

    int n = snprintf(file, sizeof file, "1 20261224\n");
    for (int i = 0; i < FEMME_LINES; i++) n += snprintf(file + n, sizeof file - (size_t)n, "%s\n", dgr_text(1, (dgr_text_id)(DGR_T_FEMME_1 + i)));
    ok(femme_read(&l, file, n) && l.on && l.played == 20261224 && !memcmp(l.line[11], "Santo", 5), "the app's file is read");
    int cut = 0; for (int k = 0; k < n; k++) { char *c = malloc((size_t)k + 1); memcpy(c, file, (size_t)k); femme_list x; cut += femme_read(&x, c, k); free(c); }
    ok(!cut, "a file written halfway is ignored");

    int days = 1, sane = 1, sent = 0, count = 0, got = 0, stage = 1; char when[200] = "";
    for (int d = 0; d < 800; d++) days &= femme_days(date_after(d)) == femme_days(20261224) + d;
    ok(days, "days are counted across months, years and leap years");
    for (int d = 0; d <= 60; d++) for (int m = 0; m < 1440; m++) {
        int today = date_after(d), pick = femme_choose(&l, today, m / 60, sent, count);
        if (pick < 0) continue;
        sane &= sent != today && m >= 12 * 60 && m < 23 * 60 && d > 0; stage &= pick / 4 == (d < 3 ? 0 : d < 7 ? 1 : 2);
        sent = today; count++; got++; snprintf(when + strlen(when), sizeof when - strlen(when), " %d", d);
    }
    printf("     sixty days away, messages on days%s\n", when);
    ok(sane && got == 15, "one a day at most, only between 12 and 23, never on the day the bubble was open");
    ok(stage, "sweet, then jealous, then theatrical");
    ok(femme_choose(&l, date_after(4), 22, 0, 0) >= 0 && femme_choose(&l, date_after(4), 23, 0, 0) < 0, "a console switched on later still gets it, but not at night");
    l.played = date_after(9); ok(femme_choose(&l, date_after(9), 22, date_after(7), 3) < 0 && femme_choose(&l, date_after(10), 22, date_after(7), 3) >= 0, "opening the bubble starts from the beginning");
    ok(femme_choose(&l, date_after(2), 22, 0, 0) < 0, "a clock set back sends nothing");
    l.on = 0; ok(femme_choose(&l, date_after(12), 22, 0, 0) < 0, "off means off");
    char s[FEMME_STATE + 1] = {0}; femme_state(s, 'K', 20261225, 7); ok(!strcmp(s, "K 20261225 0007\n"), "the state is written as expected");
    puts(bad ? "FEMME TESTS FAILED" : "all Femme tests passed"); return bad;
}
