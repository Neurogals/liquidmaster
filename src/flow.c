#include "flow.h"
#include <math.h>
#include <stddef.h>

static float sample(lm_flow *flow)
{
    uint32_t x = flow->rng ? flow->rng : 0x539f71du;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    flow->rng = x;
    return (float)(x >> 8) / 16777216.0f;
}

bool lm_inside(const lm_mask *mask, float x, float y)
{
    if (!mask->valid || x < 0 || x >= 1 || y < 0 || y >= 1)
        return false;
    return mask->alpha[(unsigned)(y * mask->height) * mask->width +
                       (unsigned)(x * mask->width)] >= 80;
}

void lm_burst_at(lm_flow *flow, const lm_mask *mask, unsigned limit, unsigned jets,
                 unsigned edge, float volume, float spread, bool rainbow, lm_rgb color,
                 const lm_launch *launch)
{
    if (limit > LM_CAPACITY)
        limit = LM_CAPACITY;
    if (flow->count >= limit)
        return;
    bool fixed = launch && launch->fixed;
    unsigned points = fixed ? launch->nozzles.count : 0;
    if (points > LM_NOZZLES_MAX) points = LM_NOZZLES_MAX;
    if (fixed && !points) return; /* Never silently shoot from random edges. */
    if (fixed && launch->all) jets = points;
    if (jets > limit - flow->count) jets = limit - flow->count;
    if (!jets) return;
    float edge_spread = launch ? fminf(1, fmaxf(0, launch->edge_spread)) : .64f;
    float distribution = launch ? fminf(1, fmaxf(0, launch->aim_distribution)) : 1;
    unsigned cursor = fixed ? flow->nozzle_cursor % points : 0;
    unsigned top = mask->height, bottom = 0;
    if (mask->valid)
        for (unsigned y = 0; y < mask->height; y++)
            for (unsigned x = 0; x < mask->width; x++)
                if (mask->alpha[y * mask->width + x] >= 80) {
                    if (y < top) top = y;
                    bottom = y;
                    break;
                }
    static const float zones[] = {.20f,.075f,.44f,.67f,.31f,.54f,.13f,.78f,.24f,.06f,.38f,.62f};
    for (unsigned jet = 0; jet < jets; jet++) {
        lm_rgb jet_color = rainbow ? lm_rgb_from_hue(sample(flow)) : color;
        float x, y;
        if (fixed) {
            lm_point origin = launch->nozzles.points[(cursor + jet) % points];
            x = origin.x;
            y = origin.y;
        } else {
            unsigned side = edge ? edge : 1 + (unsigned)(sample(flow) * 4);
            float lane = (1 - edge_spread) * .5f + edge_spread * sample(flow);
            x = side == 1 ? -0.02f : side == 2 ? 1.02f : lane;
            y = side == 3 ? -0.02f : side == 4 ? 1.02f : lane;
        }
        float target_x = mask->valid ? mask->x : 0.5f;
        float target_y = mask->valid ? mask->y : 0.5f;
        float span = 1;
        if (top <= bottom) {
            float zone = flow->aim ? (flow->aim - 1) * .01f : .20f + (zones[jet % 12] - .20f) * distribution;
            span = (bottom - top + 1.0f) / mask->height;
            float row = top + zone * (bottom - top);
            /* Center on the widest continuous segment of the nearest occupied row. */
            float best = 1e9f;
            unsigned widest = 0;
            for (unsigned y = top; y <= bottom; y++) {
                float dist = fabsf(y - row);
                if (dist > best) continue;
                unsigned run = 0;
                for (unsigned x = 0; x < mask->width; x++) {
                    run = mask->alpha[y * mask->width + x] >= 80 ? run + 1 : 0;
                    if (run && (dist < best || run > widest)) {
                        best = dist;
                        widest = run;
                        target_x = (x + 1 - .5f * run) / mask->width;
                        target_y = (y + .5f) / mask->height;
                    }
                }
            }
        }
        unsigned total = (unsigned)(volume * 26);
        unsigned available = (limit - flow->count) / (jets - jet);
        if (total > available)
            total = available;
        float aim_x = (sample(flow) - 0.5f) * spread * 0.78f * distribution;
        float aim_y = (sample(flow) - 0.5f) * span * spread * 0.14f * distribution;
        for (unsigned j = 0; j < 8 && !lm_inside(mask, target_x + aim_x, target_y + aim_y); j++) {
            aim_x *= 0.72f;
            aim_y *= 0.72f;
        }
        float travel = 0.32f + 0.08f * sample(flow);
        for (unsigned i = 0; i < total && flow->count < limit; i++) {
            bool core = (i % 5) != 0;
            float phase = (float)i / total;
            float t = core ? travel : 0.30f + 0.15f * sample(flow);
            float a = (sample(flow) - 0.5f) * spread;
            float b = (sample(flow) - 0.5f) * spread;
            if (core) {
                a = aim_x + spread * 0.11f * sinf(6 * phase) + a * 0.024f;
                b = aim_y + span * (spread * 0.065f * cosf(5 * phase) + b * 0.024f);
            }
            bool front = core && mask->valid;
            if (front) {
                for (unsigned attempt = 0; attempt < 12; attempt++) {
                    if (lm_inside(mask, target_x + a, target_y + b))
                        break;
                    a *= .64f;
                    b *= .64f;
                }
            }
            float lag = phase * (0.12f + volume * 0.065f);
            float radius = (0.003f + sample(flow) * 0.005f) * sqrtf(volume);
            radius *= core ? 1.3f - 0.55f * phase : 0.62f;
            flow->drops[flow->count++] = (lm_drop){
                .x = x, .y = y, .vx = (target_x + a - x) / t,
                .vy = (target_y + b - y) / t - 0.65f * t,
                .radius = radius, .age = -lag, .link = -1, .color = jet_color,
                .contact_after = front ? t * (0.978f + 0.02f * sample(flow)) : 0
            };
        }
    }
    if (fixed)
        flow->nozzle_cursor = (cursor + jets) % points;
}

/* Existing callers get the original directional behavior and default spread. */
void lm_burst(lm_flow *flow, const lm_mask *mask, unsigned limit, unsigned jets,
              unsigned edge, float volume, float spread, bool rainbow, lm_rgb color)
{
    lm_burst_at(flow, mask, limit, jets, edge, volume, spread, rainbow, color, NULL);
}

float lm_opacity(const lm_drop *d, float flight, float hold, float fade)
{
    if (d->age < 0)
        return 0;
    float left = d->attached ? hold + fade - d->attached_age : flight - d->age;
    return fmaxf(0, fminf(1, left / (d->attached ? fade : fminf(flight, 0.25f))));
}

static void integrate(lm_flow *flow, lm_drop *d, const lm_mask *mask,
                      float dt, float viscosity)
{
    if (d->attached) {
        d->attached_age += dt;
        float x = d->x + mask->dx + d->vx * dt;
        float y = d->y + mask->dy;
        d->vx *= fmaxf(0, 1 - dt * 10);
        float slide = dt * fmaxf(0.01f, 0.045f + 0.24f * (1 - viscosity) + d->vy);
        d->vy *= fmaxf(0, 1 - dt * 10);
        if (lm_inside(mask, x, y + slide)) {
            d->x = x;
            d->y = y + slide;
        } else if (lm_inside(mask, x, y) && viscosity > 0.38f) {
            d->x = x;
            d->y = y;
        } else {
            d->attached = false;
            d->age = 0;
            d->contact_after = 0;
            d->vx = 0;
            d->vy = 0.20f;
            d->y += slide;
        }
        return;
    }
    d->vy += 1.3f * dt;
    float dx = d->vx * dt;
    float dy = d->vy * dt;
    unsigned samples = (unsigned)fminf(24, 1 + ceilf(hypotf(dx * mask->width, dy * mask->height)));
    bool was_inside = lm_inside(mask, d->x, d->y);
    for (unsigned s = 1; s <= samples; s++) {
        float t = (float)s / (float)samples;
        float x = d->x + dx * t;
        float y = d->y + dy * t;
        bool inside = lm_inside(mask, x, y);
        float age_at_sample = d->age - dt * (1 - t);
        bool front_hit = d->contact_after > 0 && age_at_sample >= d->contact_after;
        bool edge_hit = d->contact_after <= 0 && !was_inside;
        if (inside && (front_hit || edge_hit)) {
            if (front_hit || d->runoff > 0 || sample(flow) < 0.32f + viscosity * 0.64f) {
                d->x = x;
                d->y = y;
                d->attached = true;
                d->attached_age = 0;
                d->vx = d->vy = 0;
            } else {
                d->vx = -d->vx * 0.22f + (sample(flow) - 0.5f) * 0.7f;
                d->vy = -fabsf(d->vy) * 0.28f - 0.12f;
                d->radius *= 0.72f;
                d->x += dx * (float)(s - 1) / (float)samples;
                d->y += dy * (float)(s - 1) / (float)samples;
            }
            return;
        }
        was_inside = inside;
    }
    d->x += dx;
    d->y += dy;
}

/* Each surface drop can form one short link. Local attraction and close-range
 * separation keep rivulets narrow without collapsing all their volume into a bead. */
static void connect_surface(lm_flow *flow, float dt, float viscosity)
{
    for (unsigned i = 0; i < flow->count; i++)
        flow->drops[i].link = -1;
    for (unsigned i = 0; i < flow->count; i++) {
        lm_drop *a = &flow->drops[i];
        if (!a->attached || a->link >= 0)
            continue;
        int closest = -1;
        float best = 1;
        for (unsigned j = i + 1; j < flow->count; j++) {
            lm_drop *b = &flow->drops[j];
            if (!b->attached || b->link >= 0)
                continue;
            float dx = b->x - a->x, dy = b->y - a->y;
            float reach = (a->radius + b->radius) * (1.5f + viscosity);
            float ratio = (dx * dx * 2.5f + dy * dy) / (reach * reach);
            if (ratio < best) {
                best = ratio;
                closest = (int)j;
            }
        }
        if (closest < 0)
            continue;
        lm_drop *b = &flow->drops[closest];
        a->link = closest;
        b->link = (int)i;
        float force = best < 0.12f ? -6 : 8 + 14 * viscosity;
        float impulse = (b->x - a->x) * force * dt;
        a->vx += impulse;
        b->vx -= impulse;
        float vertical_impulse = (b->y - a->y) * force * dt;
        a->vy += vertical_impulse;
        b->vy -= vertical_impulse;
    }
}

void lm_step(lm_flow *flow, const lm_mask *mask, float dt, float viscosity,
             float flight, float hold, float fade)
{
    for (unsigned i = 0; i < flow->count;) {
        lm_drop *d = &flow->drops[i];
        d->age += dt;
        if (d->age >= 0)
            integrate(flow, d, mask, fminf(dt, d->age), viscosity);
        bool expired = d->age >= 0 && lm_opacity(d, flight, hold, fade) <= 0;
        bool offscreen = d->x < -0.25f || d->x > 1.25f || d->y > 1.21f;
        if (expired || offscreen)
            *d = flow->drops[--flow->count];
        else
            i++;
    }
    connect_surface(flow, dt, viscosity);
}
