#ifndef DGR_CLIENT_H
#define DGR_CLIENT_H
#include <stddef.h>
#include <stdint.h>

/* Client side of docs/protocol.md. Callbacks run on the client's network thread. */
enum { DGR_STATUS_LAUNCHING = 1, DGR_STATUS_WAITING = 2, DGR_STATUS_STREAMING = 3, DGR_STATUS_LAUNCH_DISABLED = 4,
       DGR_STATUS_PERMISSION = 5, DGR_STATUS_FAILED = 6,
       /* local states, never sent by the host */
       DGR_STATUS_CONNECTING = 100, DGR_STATUS_RECONNECTING = 101, DGR_STATUS_SEARCHING = 102, DGR_STATUS_CONNECTED = 103 };

enum { DGR_UP = 1, DGR_DOWN = 2, DGR_LEFT = 4, DGR_RIGHT = 8, DGR_CROSS = 16, DGR_CIRCLE = 32, DGR_SQUARE = 64,
       DGR_TRIANGLE = 128, DGR_L = 256, DGR_R = 512, DGR_START = 1024, DGR_SELECT = 2048 };

typedef struct { uint32_t buttons; int8_t lx, ly, rx, ry; } dgr_pad;

typedef struct {
    void *user;
    void (*on_frame)(void *user, const uint8_t *annexb, size_t len, int is_key, uint64_t capture_us);
    void (*on_audio)(void *user, const uint8_t *opus, size_t len);
    void (*on_status)(void *user, int code, const char *text);
    void (*on_trophies)(void *user, uint64_t unlocked); /* may be NULL; bit n: trophy n */
} dgr_callbacks;

typedef struct dgr_client dgr_client;

/* host: dotted IPv4 address, or NULL to find the Mac alone, first on this network and then on the internet
   (port is then the one used on this network). Returns NULL on failure. */
dgr_client *dgr_client_start(const uint8_t psk[32], const char *host, uint16_t port, dgr_callbacks cb);
void dgr_client_send_pad(dgr_client *c, const dgr_pad *pad);
/* Ask for a new keyframe, for example after a decoder error. */
void dgr_client_request_keyframe(dgr_client *c);
/* goodbye != 0 tells the host to close the game. */
void dgr_client_stop(dgr_client *c, int goodbye);
uint64_t dgr_now_us(void);
void dgr_random(uint8_t *p, size_t n);
/* For the tests: other first nodes ("ip:port ip:port"), and local addresses instead of the broadcast. */
extern const char *dgr_find_routers;
extern int dgr_find_test;

/* Counters for diagnosis, read with dgr_client_stats. */
typedef struct { uint32_t packets, rejected, frames, lost, recv_errors, resets; int last_errno;
    /* the search on the internet: nodes that answered, confirmations, addresses found, own port, 1 if it changes with the destination, extra sockets */
    int nodes, announced, confirmed, places, port, symmetric, extra; } dgr_stats;
void dgr_client_stats(dgr_client *c, dgr_stats *out);
#endif
