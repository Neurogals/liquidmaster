#ifndef LIQUIDMASTER_FILM_H
#define LIQUIDMASTER_FILM_H
#include "flow.h"

enum { LM_GRID = 128, LM_THREADS = 32 };
typedef struct {
    float x, y, length, mass, speed;
    float pin, extension, offset, drift, stretch;
    float bond, sag, contact_time;
    unsigned id, peer_id, partner;
    uint8_t hue;
} lm_thread;

typedef struct {
    float wet[LM_GRID * LM_GRID], next[LM_GRID * LM_GRID];
    uint8_t hue[LM_GRID * LM_GRID], next_hue[LM_GRID * LM_GRID];
    lm_thread threads[LM_THREADS];
    unsigned next_id;
    float dry_age;
    bool active;
} lm_film;

void lm_film_step(lm_film *film, lm_flow *flow, const lm_mask *mask,
                  float dt, float viscosity, float hold, float fade, unsigned limit);
void lm_density(const lm_film *film, const lm_flow *flow, const lm_mask *mask,
                float flight, float viscosity, float lead_x, float lead_y, uint8_t *rgba);
#endif
