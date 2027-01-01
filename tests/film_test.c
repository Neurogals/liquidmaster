#include "film.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void land(lm_film *film, lm_flow *flow, const lm_mask *mask, unsigned drops, float y)
{
    flow->count = drops;
    for (unsigned i = 0; i < drops; i++)
        flow->drops[i] = (lm_drop){.x = 0.5f, .y = y, .radius = 0.009f, .attached = true};
    lm_film_step(film, flow, mask, 1.0f / 60, 0.85f, 4, 0.5f, 200);
    assert(flow->count == 0 && film->active);
}

int main(void)
{
    enum { W = 80, H = 64 };
    uint8_t alpha[W * H] = {0};
    float rgba[W * H * 4];
    for (unsigned y = 8; y <= 35; y++)
        memset(alpha + y * W + 22, 255, 35);
    lm_mask mask = {.alpha = alpha, .width = W, .height = H, .valid = true};
    lm_film film = {0};
    lm_flow flow = {0};

    land(&film, &flow, &mask, 1, 0.36f);
    float first = film.wet[23 * W + 40];
    assert(first > 0);
    land(&film, &flow, &mask, 2, 0.36f);
    assert(film.wet[23 * W + 40] > first * 2);
    lm_density(&film, &flow, &mask, 1, 0.85f, 0, 0, rgba);
    assert(rgba[4 * (23 * W + 40) + 3] > 128.0f/255);
    assert(rgba[4 * (23 * W + 41) + 3] > 20.0f/255);
    assert(rgba[4 * (23 * W + 4) + 3] == 0);
    flow.count = 2;
    flow.drops[0] = (lm_drop){.x = 0.48f, .y = 0.3f, .vx = 1, .radius = 0.01f};
    flow.drops[1] = (lm_drop){.x = 0.52f, .y = 0.3f, .vx = 1, .radius = 0.01f};
    lm_density(&film, &flow, &mask, 1, 0.85f, 0, 0, rgba);
    assert(rgba[4 * (19 * W + 40) + 3] > 45.0f/255);
    flow.count = 0;

    land(&film, &flow, &mask, 12, 35.5f / H);
    bool stretched = false, broke = false;
    for (unsigned frame = 0; frame < 180; frame++) {
        lm_film_step(&film, &flow, &mask, 1.0f / 60, 0.85f, 4, 0.5f, 200);
        for (unsigned i = 0; i < LM_THREADS; i++)
            stretched |= film.threads[i].mass > 0 && film.threads[i].length > 0.025f;
        broke |= flow.count > 0;
    }
    assert(stretched && broke);
    for (unsigned frame = 0; frame < 120; frame++)
        lm_film_step(&film, &flow, &mask, 1.0f / 60, 0.85f, 0, 0.5f, 200);
    assert(!film.active);
    puts("PASS: stacked deposits, connected spray density, thread stretches and detaches, coating dries");
}
