#include "film.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void check(unsigned fps)
{
    enum { W = 128, H = 72 };
    uint8_t alpha[W * H] = {0};
    memset(alpha + 19 * W + 36, 255, 13);
    memset(alpha + 30 * W + 34, 255, 18);
    lm_mask mask = {.alpha = alpha, .width = W, .height = H, .valid = true};
    lm_flow flow = {0};
    lm_film film = {0};
    float dt = 1.0f / fps;
    for (unsigned i = 0; i < 2; i++)
        film.threads[i] = (lm_thread){.x = (40.5f + 4 * i) / W, .y = 19.65f / H,
            .length = 0.03f + 0.01f * i, .extension = 1.5f, .mass = 1, .id = i + 1,
            .color = i ? (lm_rgb){.b=1} : (lm_rgb){.r=1}};
    lm_film_step(&film, &flow, &mask, dt, 0.96f, 4, 1, 200);
    assert(film.threads[0].partner == 2 && film.threads[0].sag > 0);
    assert(film.threads[0].mass < film.threads[1].mass);
    assert(film.threads[1].color.r > 0 && film.threads[1].color.b > 0);
    float red_mass = film.threads[0].mass * film.threads[0].color.r +
                     film.threads[1].mass * film.threads[1].color.r;
    assert(fabsf(red_mass - 1) < .0001f);
    bool contacted = false;
    for (unsigned i = 0; i < 2 * fps; i++) {
        lm_film_step(&film, &flow, &mask, dt, 0.96f, 4, 1, 200);
        contacted |= film.threads[0].contact_time > 0;
        if (contacted)
            break;
    }
    assert(contacted);
    unsigned wet = 0;
    for (int i = 34; i < 52; i++)
        wet += film.wet[30 * W + i] > 0;
    assert(wet > 1);

    film = (lm_film){0};
    film.threads[0] = (lm_thread){.x = 40.5f / W, .y = 19.65f / H, .length = 0.045f,
                                  .extension = 0.1f, .mass = 1};
    flow = (lm_flow){0};
    lm_film_step(&film, &flow, &mask, dt, 0.85f, 4, 1, 200);
    assert(flow.count == 1 && flow.drops[0].runoff > 0);
    for (unsigned i = 0; i < fps && flow.count; i++) {
        lm_step(&flow, &mask, dt, 0.85f, 2, 4, 1);
        lm_film_step(&film, &flow, &mask, dt, 0.85f, 4, 1, 200);
    }
    assert(flow.count == 0 && film.wet[30 * W + 40] > 0);
    printf("PASS %u fps: arch, load transfer, contact, spread, detached landing\n", fps);
}

int main(void)
{
    check(30);
    check(60);
    check(120);
}
