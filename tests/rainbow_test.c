#include "film.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    uint8_t alpha[64 * 64];
    memset(alpha, 255, sizeof alpha);
    lm_mask mask = {.alpha = alpha, .width = 64, .height = 64, .valid = true, .x = .5f, .y = .5f};

    lm_flow mono = {0};
    lm_burst(&mono, &mask, 720, 6, 1, 3, 0.5f, false);
    assert(mono.count > 0);
    for (unsigned i = 0; i < mono.count; i++)
        assert(mono.drops[i].hue == 0);

    lm_flow multi = {0};
    lm_burst(&multi, &mask, 720, 6, 1, 3, 0.5f, true);
    assert(multi.count > 0);
    unsigned distinct = 0;
    for (unsigned i = 0; i < multi.count; i++) {
        bool seen = false;
        for (unsigned j = 0; j < i; j++)
            seen |= multi.drops[j].hue == multi.drops[i].hue;
        distinct += !seen;
    }
    assert(distinct >= 2);

    lm_flow again = {.rng = 12345};
    lm_burst(&again, &mask, 720, 6, 1, 3, 0.5f, true);
    assert(again.count == multi.count);
    bool any_diff = false;
    for (unsigned i = 0; i < multi.count; i++)
        any_diff |= again.drops[i].hue != multi.drops[i].hue;
    assert(any_diff);
    puts("PASS: mono burst keeps one color, rainbow burst draws a random hue per jet");

    lm_film film = {0};
    lm_flow drip = {0};
    drip.count = 1;
    drip.drops[0] = (lm_drop){.x = .5f, .y = .5f, .radius = .01f, .hue = 120, .link = -1, .attached = true};
    for (unsigned i = 0; i < 30; i++)
        lm_film_step(&film, &drip, &mask, 1.f / 60, 0.9f, 4, 1, 200);
    unsigned wet = 0;
    int film_hue = -1;
    for (unsigned i = 0; i < 64 * 64; i++)
        if (film.wet[i] > 0) {
            wet++;
            if (film_hue < 0)
                film_hue = film.hue[i];
        }
    assert(wet > 0 && film_hue == 120);

    uint8_t rgba[LM_GRID * LM_GRID * 4] = {0};
    lm_density(&film, &drip, &mask, 15, 0.9f, 0, 0, rgba);
    bool encoded = false;
    for (unsigned i = 0; i < 64 * 64; i++)
        encoded |= rgba[4 * i] > 0 && rgba[4 * i + 2] == 120;
    assert(encoded);
    puts("PASS: surface film keeps the drop hue and encodes it into the density map");
    return 0;
}
