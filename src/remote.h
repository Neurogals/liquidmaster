#ifndef LM_REMOTE_H
#define LM_REMOTE_H
#include <stdbool.h>
#include <math.h>
/* Only accessed on OBS's video thread. Rewards have a separate FIFO. */
typedef struct {
    float wait, chat_ttl, rewards[5], gap;
    unsigned count;
    bool enabled;
} lm_remote;

static inline void lm_receive(lm_remote *r, bool enabled, float gap, bool chat, bool reward)
{
    if (!enabled) {
        *r = (lm_remote){0};
        return;
    }
    r->enabled = true;
    r->gap = fminf(10, fmaxf(1, gap));
    if (reward && r->count < 5)
        r->rewards[r->count++] = 15;
    if (chat && !reward && !r->count && r->wait <= 0)
        r->chat_ttl = 1;
    if (reward)
        r->chat_ttl = 0;
}

static inline void lm_remote_tick(lm_remote *r, float dt)
{
    r->wait = fmaxf(0, r->wait - dt);
    r->chat_ttl = fmaxf(0, r->chat_ttl - dt);
    unsigned n = 0;
    for (unsigned i = 0; i < r->count; i++)
        if (r->rewards[i] > dt)
            r->rewards[n++] = r->rewards[i] - dt;
    r->count = n;
}

static inline bool lm_take(lm_remote *r, bool busy)
{
    if (!r->enabled || busy || r->wait > 0 || (!r->count && r->chat_ttl <= 0))
        return false;
    if (r->count) {
        r->count--;
        for (unsigned i = 0; i < r->count; i++)
            r->rewards[i] = r->rewards[i+1];
    }
    r->chat_ttl = 0;
    r->wait = r->gap;
    return true;
}
#endif
