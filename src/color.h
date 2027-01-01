#ifndef LIQUIDMASTER_COLOR_H
#define LIQUIDMASTER_COLOR_H
#include <stdint.h>
#include <math.h>

/* RGB in the same display-referred color space as the OBS color picker.
 * A color describes the concentration of dye, independent of liquid mass. */
typedef struct { float r, g, b; } lm_rgb;

static inline lm_rgb lm_rgb_add(lm_rgb a, lm_rgb b)
{
    return (lm_rgb){a.r + b.r, a.g + b.g, a.b + b.b};
}
static inline lm_rgb lm_rgb_scale(lm_rgb c, float k)
{
    return (lm_rgb){c.r * k, c.g * k, c.b * k};
}
static inline lm_rgb lm_rgb_lerp(lm_rgb a, lm_rgb b, float t)
{
    return lm_rgb_add(lm_rgb_scale(a, 1 - t), lm_rgb_scale(b, t));
}
static inline lm_rgb lm_rgb_from_obs(uint32_t c)
{
    return (lm_rgb){(c & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, ((c >> 16) & 255) / 255.0f};
}
static inline uint32_t lm_rgb_to_obs(lm_rgb c)
{
    return (uint32_t)(255 * fminf(1, fmaxf(0, c.r)) + .5f) |
           ((uint32_t)(255 * fminf(1, fmaxf(0, c.g)) + .5f) << 8) |
           ((uint32_t)(255 * fminf(1, fmaxf(0, c.b)) + .5f) << 16);
}
static inline float lm_hue_chan(float h, float offset)
{
    return fminf(1, fmaxf(0, fabsf(fmodf(h + offset, 1.0f) * 6.0f - 3.0f) - 1.0f));
}
static inline lm_rgb lm_rgb_from_hue(float hue)
{
    return (lm_rgb){lm_hue_chan(hue, 0), lm_hue_chan(hue, 2.0f/3), lm_hue_chan(hue, 1.0f/3)};
}

/* Mixing is independent of order and never changes the color of a zero-mass
 * receiver unless actual liquid arrives. */
static inline void lm_mix(float *mass, lm_rgb *color, float amount, lm_rgb incoming)
{
    if (amount <= 0) return;
    float total = *mass + amount;
    *color = *mass > 0 ? lm_rgb_lerp(*color, incoming, amount / total) : incoming;
    *mass = total;
}
#endif
