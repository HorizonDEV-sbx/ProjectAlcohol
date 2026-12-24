#ifndef DGR_QUICK_H
#define DGR_QUICK_H
/* The quick start button of the LiveArea: opens the bubble and goes to the game, without the menu. */
void quick_init(int on); /* also starts AppUtil, which the trophies need */
void quick_show(int on); /* shows it in the LiveArea, or takes it away */
int quick_pressed(void); /* 1 once for each press. Cheap: call it all the time */
#endif
