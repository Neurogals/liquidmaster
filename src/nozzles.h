#ifndef LIQUIDMASTER_NOZZLES_H
#define LIQUIDMASTER_NOZZLES_H

#include <stdbool.h>
#include <math.h>

enum { LM_NOZZLES_MAX = 64 };
typedef struct { float x, y; } lm_point;
typedef struct {
    lm_point points[LM_NOZZLES_MAX];
    unsigned count, invalid, overflow;
} lm_nozzles;
typedef struct {
    bool fixed, all;
    float edge_spread, aim_distribution; /* 0..1 */
    lm_nozzles nozzles;
} lm_launch;

static inline bool lm_horizontal_space(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\r';
}

/* Decimal point is locale independent; the comma separates the axes.
 * Read only within this line, so a partially typed entry never consumes the next. */
static inline bool lm_coordinate(const char **cursor, const char *end, double *out)
{
    const char *p = *cursor;
    while (p < end && lm_horizontal_space(*p)) p++;
    double sign = 1, n = 0, scale = 1;
    if (p < end && (*p == '-' || *p == '+')) {
        if (*p == '-') sign = -1;
        p++;
    }
    bool digit = false;
    while (p < end && *p >= '0' && *p <= '9') {
        digit = true;
        n = n * 10 + (*p++ - '0');
    }
    if (p < end && *p == '.') {
        p++;
        while (p < end && *p >= '0' && *p <= '9') {
            digit = true;
            scale *= .1;
            n += scale * (*p++ - '0');
        }
    }
    while (p < end && lm_horizontal_space(*p)) p++;
    *cursor = p;
    *out = sign * n;
    return digit && isfinite(n);
}

/* One X,Y pair per line. Either percent of the source or source pixels.
 * A small off-canvas margin is supported without escaping the simulator's bounds. */
static inline lm_nozzles lm_parse_nozzles(const char *text, bool pixels, unsigned width, unsigned height)
{
    lm_nozzles r = {0};
    if (!text || (pixels && (!width || !height))) return r;
    const char *p = text;
    while (*p) {
        const char *end = p;
        while (*end && *end != '\n') end++;
        while (p < end && lm_horizontal_space(*p)) p++;
        if (p < end && *p != '#') {
            double x, y;
            bool ok = lm_coordinate(&p, end, &x) && p < end && *p++ == ',' &&
                      lm_coordinate(&p, end, &y) && (p == end || *p == '#');
            if (ok) {
                x /= pixels ? width : 100.0;
                y /= pixels ? height : 100.0;
                ok = x >= -.20 && x <= 1.20 && y >= -.20 && y <= 1.20;
            }
            if (!ok) r.invalid++;
            else if (r.count == LM_NOZZLES_MAX) r.overflow++;
            else r.points[r.count++] = (lm_point){(float)x, (float)y};
        }
        p = *end ? end + 1 : end;
    }
    return r;
}
#endif
