#ifndef DGR_AUDIO_H
#define DGR_AUDIO_H
#include <stddef.h>
#include <stdint.h>
int audio_init(void);
/* Called from the network thread with one 20 ms Opus packet. */
void audio_push_opus(const uint8_t *data, size_t len);
/* How many times the store ran empty, and how many packets were skipped to catch up. */
void audio_stats(unsigned *times_empty, unsigned *packets_skipped);
void audio_fini(void);
#endif
