#ifndef LIQUIDMASTER_FLOW_H
#define LIQUIDMASTER_FLOW_H
#include <stdbool.h>
#include <stdint.h>
#include "color.h"
#include "nozzles.h"

enum { LM_CAPACITY = 720 };

typedef struct {
    float x, y, vx, vy, radius, age, attached_age, contact_after;
    float runoff;
    int link;
    lm_rgb color;
    bool attached;
} lm_drop;

typedef struct {
    lm_drop drops[LM_CAPACITY];
    unsigned count;
    uint32_t rng;
    unsigned nozzle_cursor; /* rotating index for partial volleys */
    int aim; /* 0 auto, 1..101 maps to 0..100% */
} lm_flow;

typedef struct {
    const uint8_t *alpha;
    unsigned width, height;
    float x, y, dx, dy;
    bool valid;
} lm_mask;

void lm_burst(lm_flow *flow, const lm_mask *mask, unsigned limit, unsigned jets,
              unsigned edge, float volume, float spread, bool rainbow, lm_rgb color);
void lm_burst_at(lm_flow *flow, const lm_mask *mask, unsigned limit, unsigned jets,
                 unsigned edge, float volume, float spread, bool rainbow, lm_rgb color,
                 const lm_launch *launch);
void lm_step(lm_flow *flow, const lm_mask *mask, float dt, float viscosity,
             float flight, float hold, float fade);
float lm_opacity(const lm_drop *drop, float flight, float hold, float fade);
bool lm_inside(const lm_mask *mask, float x, float y);
#endif
