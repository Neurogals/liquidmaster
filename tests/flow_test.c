#include "flow.h"
#include <assert.h>
#include <stdio.h>

static void fill_mask(uint8_t *alpha, unsigned offset)
{
    for (unsigned y = 0; y < 64; y++)
        for (unsigned x = 0; x < 64; x++)
            alpha[y * 64 + x] = x >= 23 + offset && x < 42 + offset && y >= 12 && y < 52 ? 255 : 0;
}

int main(void)
{
    uint8_t alpha[64 * 64];
    fill_mask(alpha, 0);
    lm_mask mask = {.alpha = alpha, .width = 64, .height = 64, .x = 0.5f, .y = 0.5f, .valid = true};
    assert(lm_inside(&mask, 0.5f, 0.5f));
    assert(!lm_inside(&mask, -0.5f, 0.5f));
    assert(!lm_inside(&mask, 0.2f, 0.5f));

    lm_flow flow = {0};
    lm_burst(&flow, &mask, 96, 6, 1, 3, 0.03f, false, (lm_rgb){.r=1});
    lm_burst(&flow, &mask, 96, 6, 1, 3, 0.03f, false, (lm_rgb){.r=1});
    assert(flow.count == 96);
    unsigned attached = 0;
    for (unsigned frame = 0; frame < 60; frame++)
        lm_step(&flow, &mask, 1.0f / 60, 0.98f, 2, 1, 0.6f);
    for (unsigned i = 0; i < flow.count; i++)
        attached += flow.drops[i].attached;
    assert(attached > 0);

    flow = (lm_flow){.count = 1, .drops = {{
        .x = 0.1f, .y = 0.4f, .vx = 1, .vy = -0.3f,
        .radius = 0.01f, .contact_after = 0.40f
    }}};
    for (unsigned frame = 0; frame < 60 && !flow.drops[0].attached; frame++)
        lm_step(&flow, &mask, 1.0f / 60, 0.9f, 2, 1, 0.6f);
    assert(flow.count == 1 && flow.drops[0].attached && flow.drops[0].x > 0.48f);

    flow = (lm_flow){.count = 3, .drops = {
        {.x = 0.5f, .y = 0.5f, .radius = 0.01f, .attached = true},
        {.x = 0.515f, .y = 0.51f, .radius = 0.01f, .attached = true},
        {.x = 0.60f, .y = 0.54f, .radius = 0.01f, .attached = true}
    }};
    lm_step(&flow, &mask, 1.0f / 60, 0.9f, 2, 1, 0.6f);
    assert(flow.count == 3 && flow.drops[0].link == 1 && flow.drops[1].link == 0);
    assert(flow.drops[2].link == -1 && flow.drops[0].vx > 0 && flow.drops[1].vx < 0);

    flow = (lm_flow){.count = 1, .drops = {{.x = 0.5f, .y = 0.5f, .attached = true}}};
    fill_mask(alpha, 4);
    mask.dx = 4.0f / 64;
    lm_step(&flow, &mask, 1.0f / 60, 0.9f, 2, 1, 0.6f);
    assert(flow.drops[0].x > 0.56f);
    mask.dx = 0;
    for (unsigned frame = 0; frame < 300; frame++)
        lm_step(&flow, &mask, 1.0f / 60, 0.9f, 2, 1, 0.6f);
    assert(flow.count == 0);
    puts("PASS: alpha silhouette, edge and interior hits, localized cohesion, cap, translation, expiration");
}
