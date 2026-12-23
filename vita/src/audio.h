#ifndef DGR_AUDIO_H
#define DGR_AUDIO_H
#include <stddef.h>
#include <stdint.h>
int audio_init(void);
/* Called from the network thread with one 20 ms Opus packet. */
void audio_push_opus(const uint8_t *data, size_t len);
/* How many times the store ran empty, and how many packets were skipped to catch up. */
void audio_stats(unsigned *times_empty, unsigned *packets_skipped);
/* The menu's music: Opus packets of 20 ms, each after its length (u16, big endian), played again and again.
   The memory must stay valid until audio_fini. */
void audio_song(const uint8_t *packets, size_t len);
/* volume: 1 to 10. Starts and stops fade; a stopped song begins again from the start. */
void audio_song_play(int on, int volume);
/* Forgets the packets still waiting: a new stream begins. */
void audio_reset(void);
void audio_fini(void);
#endif
