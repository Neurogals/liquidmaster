#include "film.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    uint8_t alpha[80 * 64] = {0};
    lm_mask mask = {.alpha = alpha, .width = 80, .height = 64, .valid = true};
    lm_film film = {0};
    lm_flow flow = {0};
    lm_thread *t = &film.threads[0];
    *t = (lm_thread){.mass = 1, .x = 20.5f / 80, .y = 23.65f / 64, .extension = 1};
    alpha[24 * 80 + 22] = 255;
    lm_film_step(&film, &flow, &mask, 1.0f / 60, 0.9f, 4, 1, 200);
    assert(t->mass > 0 && lm_inside(&mask, t->x, t->y));
    memset(alpha, 0, sizeof alpha);
    alpha[52 * 80 + 60] = 255;
    lm_film_step(&film, &flow, &mask, 1.0f / 60, 0.9f, 4, 1, 200);
    assert(t->mass == 0 && flow.count == 1 && !flow.drops[0].attached);
    puts("PASS: follows local shift and releases when support disappears");
}
