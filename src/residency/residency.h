#ifndef RAY_RESIDENCY_H
#define RAY_RESIDENCY_H
/* Decides which tiles stay in memory. A trial that Ray does not use yet. See
 * docs/research/residency-in-rust.md. This is the interface of residency.cpp.
 * residency.rs implements the one of commit ac7f848, before there were pools.
 *
 * Only plain data crosses this boundary. The table knows keys and numbers. It
 * holds no tile, starts no thread, reads no clock, and allocates only in create.
 *
 * A frame goes like this:
 *   begin
 *   made    for each tile that is finished
 *   plan    to send them, by what the last frame wanted. They can be drawn at once
 *   ...     the caller walks through its trees and draws what is RES_VIDEO
 *   want    in every frame, also when it wants nothing
 *   plan    to make what is missing
 * One plan after want can do both. Then a tile is drawn a frame later.
 *
 * All calls on one table come from one thread at a time. Threads that make tiles
 * hand them to that thread, which calls made. */
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Names a tile in one table. Once the tile is dropped or invalidated, its
 * version differs from that of the entry, and each call that gets the old
 * handle says so. A version of 0 names nothing. */
typedef struct {
    uint32_t place;   /* the index in the low 24 bits, the number of the table above */
    uint32_t version;
} ResHandle;

typedef struct ResTable ResTable;

/* Video memory is divided into pools with a budget each, since a slot for ground
 * is of no use to Gaussians. A pool counts in units of its own, such as slots or
 * pages, and each tile takes its units from one pool. System memory is shared and
 * counts in bytes. */
enum { RES_POOLS = 4 };

typedef struct {
    uint32_t entries;  /* room in the table, less than 1 << 24 */
    uint32_t number;   /* of this table, below 256, so that a handle of another one is noticed */
    uint64_t video[RES_POOLS]; /* units in each pool */
    uint64_t system;   /* bytes in system memory. A tile in video memory also has its copy here */
    uint32_t first;    /* version of a new entry, or 0 for 1. Tests start close to the end */
} ResSetup;

enum { RES_SHOWN = 1, RES_ROOT = 2 };

typedef struct {
    uint64_t key;
    ResHandle at;      /* what an earlier call wrote here, or 0. Written by want */
    ResHandle parent;  /* the coarser tile that stands in for it, or 0 */
    float rank;        /* size on the screen times uncertainty */
    uint32_t pool;     /* these three hold for a new entry. Later ones are ignored */
    uint32_t bytes;    /* in system memory, as a guess until it is made */
    uint32_t units;    /* in its pool, as a guess until it is made. 0 needs no place */
    uint32_t flags;
    uint32_t state;    /* written by want */
} ResWant;

enum {
    RES_STALE,         /* no such tile: dropped, invalidated, or of another table */
    RES_ASKED,         /* it has an entry and waits for room or for its turn */
    RES_MAKING,        /* ordered, with room in system memory */
    RES_SYSTEM,        /* made, and in system memory */
    RES_LEAVING,       /* as RES_SYSTEM. An earlier frame may still read its old place in video
                        * memory, but no new one may */
    RES_VIDEO,         /* in both, and may be drawn in this frame, also if plan drops it then */
};

enum {
    RES_MAKE,          /* start to make it, then call made */
    RES_SEND,          /* copy it to video memory now. There is room */
    RES_LEAVE,         /* its place in video memory is free from now on. No frame reads it any more */
    RES_FORGET,        /* delete the copy in system memory, or stop making it. The handle is stale */
};

typedef struct {
    uint64_t key;
    ResHandle at;
    uint32_t what;
    uint32_t pool;
    uint32_t bytes;
    uint32_t units;
} ResOrder;

typedef struct {
    uint64_t video[RES_POOLS];       /* units in use, those included that are leaving */
    uint64_t leaving[RES_POOLS];
    uint64_t system;                 /* bytes in use */
    uint32_t entries;                /* in use, those included whose place a frame may still read */
    uint32_t making;                 /* tiles */
} ResTotals;

typedef struct {
    ResTable* (*create)(const ResSetup* setup); /* null if the setup makes no sense */
    void (*destroy)(ResTable* table);
    /* `now` counts frames from 1 and grows, up to 2^31. `done` is the last frame
     * that the card has finished. Returns 0 and changes nothing if the numbers
     * go backward. */
    uint32_t (*begin)(ResTable* table, uint64_t now, uint64_t done);
    /* The tiles that this frame asks for. Returns how many found no entry, or
     * name a pool that does not exist. */
    uint32_t (*want)(ResTable* table, ResWant* wants, uint32_t count);
    /* Decides, and writes at most `room` orders. At most `sends`
     * of them say to send, and at most `makes` tiles are being made at a time.
     * What finds no room among the orders waits for the next call. Tiles are
     * dropped for another one only if that makes enough room for it. Each of
     * them can take two orders, so leave ample room, and at least 3. */
    uint32_t (*plan)(ResTable* table, uint32_t sends, uint32_t makes, ResOrder* orders, uint32_t room);
    /* A tile is made, and takes this much. Returns 0 if nobody waits for it
     * any more. */
    uint32_t (*made)(ResTable* table, ResHandle at, uint32_t bytes, uint32_t units);
    /* What was made of it is no longer right. Raises the version. Returns 0 if
     * the handle was stale already. */
    uint32_t (*invalidate)(ResTable* table, ResHandle at);
    uint32_t (*state)(const ResTable* table, ResHandle at);
    ResTotals (*totals)(const ResTable* table);
} ResApi;

const ResApi* residency_cpp(void);

#ifdef __cplusplus
}
#endif
#endif
