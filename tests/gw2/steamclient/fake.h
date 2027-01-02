/* gw2 (jdrly/gw2-on-mac#627): what the fixtures tell the made-up Steam library, and what it saw */
#include <pthread.h>
#include <stdint.h>

#define FAKE_PIPE    0x5a5a01
#define FAKE_USER    0x5a5a77
#define FAKE_STEAMID 0x0110000105f5e0ffull
#define FAKE_TICKET  "NOT-A-REAL-TICKET-"

enum fake_ticket
{
    TICKET_OK, TICKET_DELAYED, TICKET_LOST, TICKET_LATE, TICKET_WRONG_USER, TICKET_REFUSED, TICKET_SHORT_DATA,
    TICKET_LONG_DATA, TICKET_NO_DATA, TICKET_STALE_FIRST, TICKET_STALE_ONLY, TICKET_NO_HANDLE, TICKET_EMPTY,
    TICKET_TOO_LONG, TICKET_DISCONNECT, TICKET_STALL, TICKET_FLOOD,
};

struct fake
{
    pthread_mutex_t lock;
    /* set by the fixture */
    enum fake_ticket mode;
    int delay_ms;
    int no_client, no_pipe, no_user, no_apps, wrong_handle, wrong_app, signed_out, no_licence, stall;
    char missing[64];           /* a version the library doesn't have */
    /* what the library saw */
    int errors, pipes, users, tickets, cancels, fetches, frees, frames;
    uint32_t last_handle, last_cancel;
    uint64_t owner;
};

/* the library's exports for the fixtures */
typedef struct fake *(*fake_state_fn)(void);
typedef void (*fake_post_fn)( int user, int id, const void *data, int size );
