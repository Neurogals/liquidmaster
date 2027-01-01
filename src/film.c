#include "film.h"
#include <math.h>
#include <string.h>

static void deposit(lm_film *f, const lm_mask *m, const lm_drop *d)
{
    int cx = (int)(d->x * m->width), cy = (int)(d->y * m->height);
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            int x = cx + dx, y = cy + dy;
            if (x >= 0 && y >= 0 && x < (int)m->width && y < (int)m->height &&
                m->alpha[y * m->width + x] >= 80) {
                unsigned idx = y * m->width + x;
                lm_mix(&f->wet[idx], &f->color[idx],
                       (dx == 0 && dy == 0 ? 1.0f : 0.28f) * d->radius * 78, d->color);
            }
        }
}

/* Sample a stable, avatar-relative surface. Keeping the two scales separate
 * lets adjacent drainage points share some material properties. */
static float adhesion(float x, float y)
{
    return 0.5f + 0.29f * sinf(49 * x + 17 * y) + 0.21f * sinf(117 * x - 33 * y);
}

static lm_thread *thread_at(lm_film *f, float x, float y, float spacing, float grip, float slope)
{
    lm_thread *free_slot = NULL;
    for (unsigned i = 0; i < LM_THREADS; i++) {
        lm_thread *t = &f->threads[i];
        if (t->mass <= 0) {
            if (!free_slot)
                free_slot = t;
        } else if (fabsf(t->x - x) < spacing && fabsf(t->y - y) < spacing) {
            return t;
        }
    }
    if (free_slot)
        *free_slot = (lm_thread){
            .x = x, .y = y, .length = 0.002f, .id = ++f->next_id,
            .pin = 0.025f + 0.25f * grip,
            .extension = 0.58f + 0.92f * grip,
            .drift = slope * 0.06f + (grip - 0.5f) * 0.05f
        };
    return free_slot;
}

/* Move mass and its dye together. Normalize once after all contributions. */
static void transport(lm_film *f, unsigned idx, float mass, lm_rgb color)
{
    if (mass <= 0) return;
    f->next[idx] += mass;
    f->next_pigment[idx] = lm_rgb_add(f->next_pigment[idx], lm_rgb_scale(color, mass));
}

static void move_film(lm_film *f, const lm_mask *m, float dt, float viscosity, float extra, float drying)
{
    unsigned width = m->width, height = m->height;
    memset(f->next, 0, width * height * sizeof(float));
    memset(f->next_pigment, 0, width * height * sizeof(lm_rgb));
    const float shift_x = m->dx * width, shift_y = m->dy * height;
    for (unsigned y = 0; y < height; y++) {
        for (unsigned x = 0; x < width; x++) {
            float mass = f->wet[y * width + x] * drying;
            if (mass < 0.005f)
                continue;
            lm_rgb cell_color = f->color[y * width + x];
            float xx = x + shift_x, yy = y + shift_y;
            int ix = (int)floorf(xx), iy = (int)floorf(yy);
            float fx = xx - ix, fy = yy - iy;
            for (int dy = 0; dy <= 1; dy++)
                for (int dx = 0; dx <= 1; dx++) {
                    int px = ix + dx, py = iy + dy;
                    float part = mass * (dx ? fx : 1 - fx) * (dy ? fy : 1 - fy);
                    if (part < 0.0001f || px < 0 || py < 0 || px >= (int)width || py >= (int)height)
                        continue;
                    unsigned idx = py * width + px;
                    if (m->alpha[idx] < 80)
                        continue;
                    float u = (px + 0.5f) / width, v = (py + 0.65f) / height;
                    float grip = adhesion(u - m->x, v - m->y);
                    /* Thin residue remains pinned until fresh liquid mobilizes it. */
                    float retained = (0.03f + 0.24f * grip) * viscosity * (1 + .55f * extra);
                    float mobile = fmaxf(0, mass - retained);
                    float rate = (0.34f - 0.235f * viscosity) * (1.42f - 0.84f * grip);
                    /* Approximate shear thinning as local load grows. */
                    rate /= 1 + (.35f * viscosity + 1.7f * extra) / (1 + .8f * mobile);
                    float run = fminf(0.80f, dt * height * rate *
                                      fminf(2.2f, 0.48f + mobile * 0.39f)) * part * (mobile / mass);
                    if (py + 1 < (int)height && m->alpha[idx + width] >= 80) {
                        /* Concentrate a fraction of the runoff in adjacent existing channels. */
                        int side = 0;
                        float peak = f->wet[idx + width] + 0.12f;
                        if (px > 0 && m->alpha[idx + width - 1] >= 80 && f->wet[idx + width - 1] > peak) {
                            side = -1;
                            peak = f->wet[idx + width - 1];
                        }
                        if (px + 1 < (int)width && m->alpha[idx + width + 1] >= 80 && f->wet[idx + width + 1] > peak)
                            side = 1;
                        float diversion = side ? run * (0.15f + 0.32f * viscosity) : 0;
                        if (side)
                            transport(f, idx + width + side, diversion, cell_color);
                        transport(f, idx + width, run - diversion, cell_color);
                    } else if (dt > 0 && run > 0) {
                        /* Drain along a sloped edge before forming a pendant drop. */
                        bool left = px > 0 && py + 1 < (int)height && m->alpha[idx + width - 1] >= 80;
                        bool right = px + 1 < (int)width && py + 1 < (int)height && m->alpha[idx + width + 1] >= 80;
                        float slope = (float)right - (float)left;
                        if (left || right) {
                            float side = run * (0.88f - 0.22f * viscosity);
                            if (left)
                                transport(f, idx + width - 1, right ? side * 0.5f : side, cell_color);
                            if (right)
                                transport(f, idx + width + 1, left ? side * 0.5f : side, cell_color);
                            run -= side;
                            part -= side;
                        }
                        float threshold = 0.08f + grip * 0.17f + fabsf(slope) * 0.18f;
                        lm_thread *t = mass > threshold ?
                            thread_at(f, u, v, 2.4f / width, grip, slope) : NULL;
                        if (t) {
                            run = fminf(run, 8 - t->mass);
                            lm_mix(&t->mass, &t->color, run, cell_color);
                        } else {
                            run = 0;
                        }
                    } else {
                        run = 0;
                    }
                    transport(f, idx, part - run, cell_color);
                }
        }
    }
    for (unsigned i = 0; i < width * height; i++) {
        f->wet[i] = fminf(12, f->next[i]);
        /* Normalize with the actual mass before applying the existing cap. */
        f->color[i] = f->next[i] > 0 ? lm_rgb_scale(f->next_pigment[i], 1 / f->next[i]) : (lm_rgb){0};
        f->active |= f->wet[i] >= 0.005f;
    }
}

static void release_tip(lm_thread *t, lm_flow *flow, unsigned limit)
{
    if (flow->count < limit && flow->count < LM_CAPACITY)
        flow->drops[flow->count++] = (lm_drop){
            .x = t->x + t->offset, .y = t->y + t->length, .vy = t->speed, .vx = t->drift,
            .radius = 0.003f + 0.006f * sqrtf(t->mass), .runoff = t->mass,
            .link = -1, .color = t->color
        };
    t->mass = 0;
}

/* Search only nearby lower contours. Do not jump to a distant body part. */
static bool follow_edge(lm_thread *t, const lm_mask *m)
{
    float x = (t->x + m->dx) * m->width - 0.5f;
    float y = (t->y + m->dy) * m->height - 0.65f;
    int cx = (int)roundf(x), cy = (int)roundf(y);
    int radius = 2 + (int)(m->width / 48);
    float best = radius * radius + 0.01f;
    int bx = -1, by = -1;
    for (int j = cy - radius; j <= cy + radius; j++) {
        if (j < 0 || j >= (int)m->height)
            continue;
        for (int i = cx - radius; i <= cx + radius; i++) {
            if (i < 0 || i >= (int)m->width)
                continue;
            unsigned cell = j * m->width + i;
            if (m->alpha[cell] < 80 || (j + 1 < (int)m->height && m->alpha[cell + m->width] >= 80))
                continue;
            float cost = (i - x) * (i - x) + (j - y) * (j - y);
            if (cost < best) {
                best = cost;
                bx = i;
                by = j;
            }
        }
    }
    if (bx < 0)
        return false;
    float next_x = (bx + 0.5f) / m->width;
    t->offset = fmaxf(-0.08f, fminf(0.08f, t->offset - (next_x - t->x) * fminf(1, t->length * 9)));
    t->x = next_x;
    t->y = (by + 0.65f) / m->height;
    return true;
}

/* A nearby pair forms a suspended meniscus. Keep the partner while the
 * bridge stretches, and transfer part of the load towards the lower tip. */
static void join_threads(lm_film *film, const lm_mask *m, float dt, float viscosity)
{
    float aspect = (float)m->width / m->height;
    bool used[LM_THREADS] = {false};
    for (unsigned i = 0; i < LM_THREADS; i++) {
        lm_thread *a = &film->threads[i];
        if (used[i] || a->mass <= 0.025f || viscosity < 0.24f) {
            a->partner = 0;
            a->bond = 0;
            continue;
        }
        float reach = 0.024f + 0.068f * viscosity;
        float best = reach;
        unsigned choice = 0;
        for (unsigned j = i + 1; j < LM_THREADS; j++) {
            lm_thread *b = &film->threads[j];
            if (used[j] || b->mass <= 0.025f)
                continue;
            float dx = (b->x + b->offset - a->x - a->offset) * aspect;
            float dy = b->y + b->length - a->y - a->length;
            float gap = hypotf(dx, dy);
            if (fabsf(dx) < 0.004f || fabsf(b->x - a->x) * aspect > reach * 1.6f)
                continue;
            bool retained = a->partner == j + 1 && a->peer_id == b->id;
            float score = retained ? gap * 0.60f : gap;
            if (score < best) {
                best = score;
                choice = j + 1;
            }
        }
        if (!choice) {
            a->partner = 0;
            a->bond = 0;
            continue;
        }
        lm_thread *b = &film->threads[choice - 1];
        if (a->partner != choice || a->peer_id != b->id)
            a->bond = 0;
        a->partner = choice;
        a->peer_id = b->id;
        used[choice - 1] = true;
        a->bond += (1 - a->bond) * (1 - expf(-dt * 10));
        float dx = b->x + b->offset - a->x - a->offset;
        float dy = b->y + b->length - a->y - a->length;
        float cohesion = dt * a->bond * viscosity;
        a->offset += dx * cohesion;
        b->offset -= dx * cohesion;
        float transfer = fminf(0.18f, fabsf(dy) * 24 * cohesion);
        lm_thread *upper = dy > 0 ? a : b;
        lm_thread *lower = dy > 0 ? b : a;
        float volume = fminf(8 - lower->mass, transfer * upper->mass);
        upper->mass -= volume;
        lm_mix(&lower->mass, &lower->color, volume, upper->color);
        float sag = (0.008f + 0.029f * sqrtf(fminf(a->mass, b->mass))) * a->bond;
        a->sag += (sag - a->sag) * (1 - expf(-dt * 7));
    }
}

/* Find the first opaque surface after the air gap below a hair tip.
 * Walk the whole length so a thin shoulder cannot be skipped at low fps. */
static bool touches_surface(lm_thread *t, const lm_mask *m)
{
    float span = t->length * m->height;
    if (span < 1)
        return false;
    unsigned steps = (unsigned)ceilf(2 * (span + fabsf(t->offset) * m->width));
    bool crossed_air = false;
    for (unsigned k = 1; k <= steps; k++) {
        float u = (float)k / steps;
        float x = t->x + t->offset * u * (1.65f - 0.65f * u);
        float y = t->y + t->length * u;
        if (!lm_inside(m, x, y)) {
            crossed_air = true;
        } else if (crossed_air) {
            t->length = y - t->y;
            t->offset = x - t->x;
            return true;
        }
    }
    return false;
}

static void spread_impact(lm_film *f, const lm_mask *m, float x, float y, float amount, lm_rgb color)
{
    int cx = (int)(x * m->width), cy = (int)(y * m->height);
    if (!lm_inside(m, x, y))
        return;
    unsigned cells[7], count = 0;
    float weights[7], sum = 0;
    for (int dx = -3; dx <= 3; dx++) {
        int col = cx + dx;
        if (col < 0 || col >= (int)m->width)
            continue;
        for (int row = cy > 0 ? cy - 1 : 0; row <= cy + 2 && row < (int)m->height; row++) {
            unsigned idx = row * m->width + col;
            if (m->alpha[idx] < 80)
                continue;
            cells[count] = idx;
            weights[count] = 1.0f / (1 + 0.8f * dx * dx);
            sum += weights[count++];
            break;
        }
    }
    for (unsigned i = 0; i < count; i++) {
        lm_mix(&f->wet[cells[i]], &f->color[cells[i]], amount * weights[i] / sum, color);
    }
    f->active = true;
}

void lm_film_step(lm_film *f, lm_flow *flow, const lm_mask *m,
                  float dt, float thickness, float hold, float fade, unsigned limit)
{
    float viscosity = fminf(1, thickness);
    float extra = thickness - viscosity;
    f->dry_age += dt;
    f->active = false;
    if (!m->valid) {
        memset(f, 0, sizeof *f);
        return;
    }
    for (unsigned i = 0; i < LM_THREADS; i++) {
        lm_thread *t = &f->threads[i];
        if (t->mass > 0 && !follow_edge(t, m))
            release_tip(t, flow, limit);
    }
    for (unsigned i = 0; i < flow->count; i++)
        if (flow->drops[i].attached && flow->drops[i].runoff == 0) {
            f->dry_age = 0;
            break;
        }
    float previous = fmaxf(0, f->dry_age - dt - hold);
    float elapsed = fmaxf(0, f->dry_age - hold);
    float drying = elapsed >= fade ? 0 : (fade - elapsed) / fmaxf(0.001f, fade - previous);
    move_film(f, m, dt, viscosity, extra, drying);
    for (unsigned i = 0; i < flow->count;) {
        const lm_drop *d = &flow->drops[i];
        if (d->attached) {
            if (d->runoff > 0)
                spread_impact(f, m, d->x, d->y, d->runoff, d->color);
            else
                deposit(f, m, d);
            f->active = true;
            flow->drops[i] = flow->drops[--flow->count];
        } else {
            i++;
        }
    }
    for (unsigned i = 0; i < LM_THREADS; i++) {
        lm_thread *t = &f->threads[i];
        t->mass *= drying;
        if (t->mass < 0.012f) {
            t->mass = 0;
            continue;
        }
        float load = fmaxf(0, t->mass - t->pin * (0.45f + viscosity));
        float pull = load / (load + 0.48f);
        float terminal = (0.14f + 0.72f * pull) / (0.7f + thickness * t->extension);
        float drive = pull * terminal + 0.009f * t->mass;
        t->speed += (drive - t->speed) * (1 - expf(-dt * (4 + 8 * pull)));
        t->length += dt * t->speed;
        t->offset += dt * (t->drift * pull - t->offset * (2 + 5 * pull));
        float breaking_length = (0.035f + 0.255f * viscosity + .085f * extra) * t->extension /
                                (1 + 0.31f * t->mass);
        t->stretch = hypotf(t->length, t->offset) / breaking_length;
        if (touches_surface(t, m)) {
            t->contact_time += dt;
            float drain = 1 - expf(-dt * (14 - 9 * viscosity) / (1 + extra));
            if (t->contact_time > 0.10f + 0.38f * thickness || t->stretch >= 1)
                drain = 1;
            float amount = t->mass * drain;
            spread_impact(f, m, t->x + t->offset, t->y + t->length, amount, t->color);
            t->mass -= amount;
            t->speed = 0;
            continue;
        }
        t->contact_time = 0;
        if (t->stretch >= 1 || t->y + t->length > 1.05f) {
            release_tip(t, flow, limit);
        } else {
            f->active = true;
        }
    }
    join_threads(f, m, dt, viscosity);
}

/* Shared optical field: RGB is the weighted sum of dye; A is density.
 * The shader filters these together, then divides RGB by A. */
static void optical_add(float *pixel, float density, lm_rgb color)
{
    pixel[0] += density * color.r;
    pixel[1] += density * color.g;
    pixel[2] += density * color.b;
    pixel[3] += density;
}

void lm_density(const lm_film *f, const lm_flow *flow, const lm_mask *m,
                float flight, float viscosity, float lead_x, float lead_y, float *rgba)
{
    unsigned w = m->width, h = m->height;
    memset(rgba, 0, w * h * 4 * sizeof(float));
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++) {
            int sx = (int)floorf(x - lead_x * w + 0.5f);
            int sy = (int)floorf(y - lead_y * h + 0.5f);
            if (sx >= 0 && sy >= 0 && sx < (int)w && sy < (int)h) {
                unsigned cell = sy * w + sx;
                optical_add(&rgba[4 * (y * w + x)], f->wet[cell] * 0.52f, f->color[cell]);
            }
        }
    for (unsigned i = 0; i < flow->count; i++) {
        const lm_drop *d = &flow->drops[i];
        float strength = lm_opacity(d, flight, 0, 1);
        if (strength <= 0)
            continue;
        float wx = d->vx * w, wy = d->vy * h;
        float speed = hypotf(wx, wy);
        float ux = speed > 1 ? wx / speed : 1, uy = speed > 1 ? wy / speed : 0;
        float short_r = fmaxf(0.92f, d->radius * fminf(w, h) * 1.65f);
        float long_r = short_r + fminf(12, speed * (0.014f + 0.016f * viscosity));
        float dx = d->x * w - 0.5f, dy = d->y * h - 0.5f;
        int left = (int)fmaxf(0, floorf(dx - long_r)), right = (int)fminf(w - 1, ceilf(dx + long_r));
        int top = (int)fmaxf(0, floorf(dy - long_r)), bottom = (int)fminf(h - 1, ceilf(dy + long_r));
        for (int y = top; y <= bottom; y++)
            for (int x = left; x <= right; x++) {
                float ax = x - dx, ay = y - dy;
                float along = (ax * ux + ay * uy) / long_r;
                float across = (ay * ux - ax * uy) / short_r;
                float kernel = 1 - along * along - across * across;
                if (kernel > 0) {
                    optical_add(&rgba[4 * (y * w + x)], kernel * kernel * strength * 0.68f, d->color);
                }
            }
    }
    for (unsigned i = 0; i < w * h; i++) {
        float *p = &rgba[4 * i];
        if (p[3] > 1) {
            float scale = 1 / p[3];
            p[0] *= scale;
            p[1] *= scale;
            p[2] *= scale;
            p[3] = 1;
        }
    }
}
