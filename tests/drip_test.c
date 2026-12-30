#include "film.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void check_drips(unsigned fps)
{
    enum { W = 80, H = 64 };
    uint8_t alpha[W * H] = {0};
    memset(alpha, 255, 32 * W);
    lm_mask mask = {.alpha = alpha, .width = W, .height = H, .valid = true, .x = .5f, .y = .25f};
    lm_flow flow = {0};
    lm_film film = {0};
    float first = 0, last = 0;
    for (unsigned i = 0; i < 6; i++)
        film.wet[31 * W + 10 + 11 * i] = 1.3f;
    for (unsigned frame = 1; frame <= 4 * fps; frame++) {
        unsigned before = flow.count;
        lm_film_step(&film, &flow, &mask, 1.0f / fps, 0.88f, 4, 0.9f, 200);
        if (flow.count > before) {
            last = (float)frame / fps;
            if (!first)
                first = last;
        }
    }
    printf("%u fps, %u detached, first %.3f s last %.3f s\n", fps, flow.count, first, last);
    assert(flow.count >= 4 && last - first > 0.15f);

    memset(&film, 0, sizeof film);
    alpha[32 * W + 41] = 255;
    film.wet[31 * W + 40] = 1;
    lm_film_step(&film, &flow, &mask, 1.0f / fps, 0.88f, 4, 0.9f, 200);
    assert(film.wet[32 * W + 41] > 0);
}

int main(void)
{
    check_drips(30);
    check_drips(60);
    check_drips(120);
}
