#ifndef DGR_FINDER_H
#define DGR_FINDER_H
#include <stddef.h>
#include <stdint.h>

/* Lets the Mac and the Vita find each other on the internet with no server of ours: both look each other up in the
   public BitTorrent DHT (BEP 5), under two identifiers derived from the pairing key. No file is shared, and the DHT
   only learns "this address is under this random-looking number". The packets must leave from the same socket as the
   stream, so that the address the DHT sees is the one the other side can reach through the router.
   No I/O and no clock in here: the caller sends, receives and passes the time (microseconds). */
typedef struct { uint32_t ip; uint16_t port; } dgr_addr; /* ip in network order, port in host order */

enum { DGR_ROLE_HOST = 0, DGR_ROLE_VITA = 1 };
/* Public entry points of the DHT, "name:port name:port". */
extern const char *const dgr_default_routers;
#define DGR_FIND_NODES 48
#define DGR_FIND_CLOSE 16
#define DGR_FIND_SEEN 8

typedef struct {
    uint8_t id[20], token[64];
    dgr_addr addr;
    uint8_t state, tries, token_len;
    uint16_t tx;
    uint64_t asked;
} dgr_find_node;

typedef struct {
    uint8_t topic[20];
    dgr_find_node nodes[DGR_FIND_NODES];
    int count, done;
    uint64_t next;
} dgr_search;

typedef struct {
    void *user;
    void (*send)(void *user, dgr_addr to, const uint8_t *data, size_t len);
    /* The other side may be here. Not verified: anybody can write in the DHT. */
    void (*found)(void *user, dgr_addr peer);
} dgr_find_callbacks;

typedef struct {
    dgr_find_callbacks cb;
    uint8_t id[20];
    dgr_search mine, theirs;
    uint16_t tx, mapped_port;
    int allow_local, role;
    /* Host only. A Vita behind a phone's hotspot often leaves from a different port for each destination, so the port that the nodes
       report is not the one it uses with us. It then opens many sockets, and we try many ports: soon two of them meet. */
    struct { uint32_t ip; uint16_t ports[3]; int count; } distant[DGR_FIND_SEEN];
    int far_next;
    uint32_t guess_ip, guess_sent, random;
    uint16_t guess_near;
    uint64_t guess_start;
    dgr_addr seen[DGR_FIND_SEEN];  /* our address as the last nodes reported it */
    int seen_count;
    dgr_addr external;
    unsigned announced;             /* confirmations received */
    unsigned confirmed;             /* times another node told us our own address under our identifier: we can be found */
} dgr_finder;

/* seed: 20 random bytes. allow_local: accept private addresses too (tests). */
void dgr_finder_init(dgr_finder *f, const uint8_t key[32], int role, const uint8_t seed[20], int allow_local, dgr_find_callbacks cb);
/* A first node to ask, for example a public router of the DHT. */
void dgr_finder_bootstrap(dgr_finder *f, dgr_addr node);
/* 1 while there is nobody to ask: resolve the public routers and call dgr_finder_bootstrap. */
int dgr_finder_needs_bootstrap(const dgr_finder *f);
/* Call about every 50-250 ms. look: also search for the other side. */
void dgr_finder_tick(dgr_finder *f, uint64_t now, int look);
/* Returns 1 if the packet was for the finder. */
int dgr_finder_packet(dgr_finder *f, dgr_addr from, const uint8_t *data, size_t len, uint64_t now);
/* Port opened on the router, 0 if none: it is then announced instead of the one the nodes see. */
void dgr_finder_set_port(dgr_finder *f, uint16_t port);
/* The port of this side as the other nodes see it, 0 while unknown. */
uint16_t dgr_finder_external_port(const dgr_finder *f);
/* 1 if the router gives a different port for each destination, which blocks direct connections. */
int dgr_finder_symmetric(const dgr_finder *f);
#endif
