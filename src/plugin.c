#include <obs-module.h>
#include <util/bmem.h>
#include <math.h>
#include <stdatomic.h>
#include "film.h"
#include "remote.h"
#include "liquid_effect.h"
#include <string.h>
#include <stdio.h>

void lm_register_sound(void);
void lm_sound_trigger(long long bus);
OBS_DECLARE_MODULE()
MODULE_EXPORT const char *obs_module_name(void) { return "Liquidmaster"; }
MODULE_EXPORT const char *obs_module_description(void) { return "Liquid bursts for transparent sources"; }

enum { MASK_MAX = 128 };
typedef struct { unsigned mask_size, particles; float hz; } budget;
static const budget budgets[] = {{48, 144, 24}, {80, 360, 40}, {128, 720, 60}};

typedef struct {
    obs_source_t *context;
    obs_hotkey_id hotkey;
    atomic_bool fire;
    lm_remote remote;
    bool pending;
    gs_texrender_t *source_capture, *mask_capture;
    gs_stagesurf_t *stage[2];
    unsigned slot, staged, width, height, size;
    uint8_t alpha[MASK_MAX * MASK_MAX];
    lm_mask mask;
    lm_flow flow;
    lm_film film;
    float density[LM_GRID * LM_GRID * 4];
    gs_texture_t *density_texture;
    gs_effect_t *liquid_shader;
    bool shader_attempted;
    float elapsed, mask_timer, render_time, staged_at, mask_at, velocity_x, velocity_y;
} liquid_filter;

static const char *name(void *unused) { (void)unused; return "Liquidmaster"; }
static void fire_hotkey(void *data, obs_hotkey_id id, obs_hotkey_t *key, bool pressed)
{
    (void)id;
    (void)key;
    if (pressed)
        atomic_store(&((liquid_filter *)data)->fire, true);
}

static bool fire_button(obs_properties_t *props, obs_property_t *property, void *data)
{
    (void)props;
    (void)property;
    atomic_store(&((liquid_filter *)data)->fire, true);
    return false;
}

typedef struct {
    uint32_t color;
    float viscosity, opacity, hold, fade;
} material;

static bool apply_material(void *data, material preset)
{
    liquid_filter *f = data;
    obs_data_t *s = obs_source_get_settings(f->context);
    obs_data_set_int(s, "color", preset.color);
    obs_data_set_double(s, "viscosity", preset.viscosity);
    obs_data_set_double(s, "opacity", preset.opacity);
    obs_data_set_double(s, "hold", preset.hold);
    obs_data_set_double(s, "fade", preset.fade);
    obs_source_update(f->context, s);
    obs_data_release(s);
    return true;
}

static bool water_button(obs_properties_t *props, obs_property_t *property, void *data)
{
    (void)props;
    (void)property;
    return apply_material(data, (material){0xf3b250, 0.12f, 0.59f, 0.42f, 0.35f});
}

static bool slime_button(obs_properties_t *props, obs_property_t *property, void *data)
{
    (void)props;
    (void)property;
    return apply_material(data, (material){0x45ce6f, 0.88f, 0.91f, 2.8f, 0.9f});
}

static bool clear_slime_button(obs_properties_t *props, obs_property_t *property, void *data)
{
    (void)props;
    (void)property;
    return apply_material(data, (material){0xfff7ee, 0.95f, 0.35f, 4.0f, 1.15f});
}

bool lm_copy_request(const char *text);

static bool copy_request(obs_properties_t *props, obs_property_t *property, void *data)
{
    (void)props;
    liquid_filter *f = data;
    obs_source_t *parent = f ? obs_filter_get_parent(f->context) : NULL;
    if (!parent) return false;
    bool reward = strcmp(obs_property_name(property), "copy_reward") == 0;
    obs_data_t *root = obs_data_create(), *args = obs_data_create(), *pulse = obs_data_create();
    obs_data_set_string(root, "requestType", "SetSourceFilterSettings");
    obs_data_set_string(args, "sourceName", obs_source_get_name(parent));
    obs_data_set_string(args, "filterName", obs_source_get_name(f->context));
    obs_data_set_bool(args, "overlay", true);
    obs_data_set_bool(pulse, reward ? "lm_reward" : "lm_chat", true);
    obs_data_set_obj(args, "filterSettings", pulse);
    obs_data_set_obj(root, "requestData", args);
    bool ok = lm_copy_request(obs_data_get_json(root));
    obs_data_release(pulse);
    obs_data_release(args);
    obs_data_release(root);
    obs_property_set_description(property, reward ?
        (ok ? "Reward copied! Click to copy again" : "Reward copy failed - retry") :
        (ok ? "Chat copied! Click to copy again" : "Chat copy failed - retry"));
    return true;
}

static void update(void *data, obs_data_t *s)
{
    liquid_filter *f = data;
    bool chat = obs_data_get_bool(s, "lm_chat");
    bool reward = obs_data_get_bool(s, "lm_reward");
    if (chat) obs_data_erase(s, "lm_chat");
    if (reward) obs_data_erase(s, "lm_reward");
    lm_receive(&f->remote, obs_data_get_bool(s, "lm_enabled"),
               (float)obs_data_get_double(s, "lm_gap"), chat, reward);
}

static void *create(obs_data_t *settings, obs_source_t *context)
{
    /* Never replay a transient command from a scene collection. */
    obs_data_erase(settings, "lm_chat");
    obs_data_erase(settings, "lm_reward");
    liquid_filter *f = bzalloc(sizeof *f);
    f->context = context;
    atomic_init(&f->fire, false);
    f->hotkey = obs_hotkey_register_source(context, "liquidmaster.fire", "Liquidmaster: fire", fire_hotkey, f);
    f->mask.alpha = f->alpha;
    return f;
}

static void release_staging(liquid_filter *f)
{
    for (unsigned i = 0; i < 2; i++) {
        if (f->stage[i])
            gs_stagesurface_destroy(f->stage[i]);
        f->stage[i] = NULL;
    }
    f->staged = f->slot = 0;
    f->mask.valid = false;
    f->velocity_x = f->velocity_y = 0;
}

static void destroy(void *data)
{
    liquid_filter *f = data;
    obs_hotkey_unregister(f->hotkey);
    obs_enter_graphics();
    release_staging(f);
    if (f->density_texture)
        gs_texture_destroy(f->density_texture);
    if (f->liquid_shader)
        gs_effect_destroy(f->liquid_shader);
    if (f->source_capture)
        gs_texrender_destroy(f->source_capture);
    if (f->mask_capture)
        gs_texrender_destroy(f->mask_capture);
    obs_leave_graphics();
    bfree(f);
}

static void tick(void *data, float seconds)
{
    liquid_filter *f = data;
    lm_remote_tick(&f->remote, seconds);
    f->elapsed = fminf(0.10f, f->elapsed + seconds);
}

static void defaults(obs_data_t *s)
{
    obs_data_set_default_int(s, "sound_bus", 1);
    obs_data_set_default_bool(s, "lm_enabled", false);
    obs_data_set_default_double(s, "lm_gap", 2);
    obs_data_set_default_int(s, "quality", 1);
    obs_data_set_default_int(s, "edge", 0);
    obs_data_set_default_int(s, "launch_mode", 0);
    obs_data_set_default_int(s, "nozzle_units", 0);
    obs_data_set_default_string(s, "nozzle_points", "5,20\n95,20");
    obs_data_set_default_bool(s, "nozzle_all", true);
    obs_data_set_default_bool(s, "nozzle_guides", false);
    obs_data_set_default_double(s, "edge_spread", 64);
    obs_data_set_default_double(s, "aim_distribution", 100);
    obs_data_set_default_int(s, "aim", -1);
    obs_data_set_default_int(s, "jets", 2);
    obs_data_set_default_int(s, "color", 0xe9a33c);
    obs_data_set_default_bool(s, "rainbow", false);
    obs_data_set_default_double(s, "opacity", 0.80);
    obs_data_set_default_double(s, "volume", 1.2);
    obs_data_set_default_double(s, "spread", 0.24);
    obs_data_set_default_double(s, "viscosity", 0.42);
    obs_data_set_default_double(s, "flight", 1.4);
    obs_data_set_default_double(s, "hold", 1.8);
    obs_data_set_default_double(s, "fade", 0.65);
}

static lm_nozzles nozzle_settings(obs_data_t *s, unsigned w, unsigned h)
{
    return lm_parse_nozzles(obs_data_get_string(s, "nozzle_points"),
                            obs_data_get_int(s, "nozzle_units") == 1, w, h);
}

static bool launch_ui(void *data, obs_properties_t *p, obs_property_t *prop, obs_data_t *s)
{
    (void)prop;
    bool fixed = obs_data_get_int(s, "launch_mode") == 1;
    obs_property_set_visible(obs_properties_get(p, "edge"), !fixed);
    obs_property_set_visible(obs_properties_get(p, "edge_spread"), !fixed);
    const char *names[] = {"nozzle_units", "nozzle_points", "nozzle_all", "nozzle_guides", "nozzle_info"};
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++)
        obs_property_set_visible(obs_properties_get(p, names[i]), fixed);
    obs_property_set_visible(obs_properties_get(p, "jets"), !fixed || !obs_data_get_bool(s, "nozzle_all"));
    if (fixed) {
        liquid_filter *f = data;
        obs_source_t *target = f ? obs_filter_get_target(f->context) : NULL;
        unsigned w = target ? obs_source_get_base_width(target) : 0;
        unsigned h = target ? obs_source_get_base_height(target) : 0;
        obs_property_t *info = obs_properties_get(p, "nozzle_info");
        if (obs_data_get_int(s, "nozzle_units") == 1 && (!w || !h)) {
            obs_property_set_description(info, "Source dimensions unavailable. Pixel positions will be checked when firing.");
            obs_property_text_set_info_type(info, OBS_TEXT_INFO_WARNING);
        } else {
            lm_nozzles points = nozzle_settings(s, w, h);
            char description[256];
            snprintf(description, sizeof description,
                     "%u valid / %u invalid / %u over limit. Source %u x %u. Invalid lines are skipped; zero valid points = no burst.",
                     points.count, points.invalid, points.overflow, w, h);
            obs_property_set_description(info, description);
            obs_property_text_set_info_type(info, !points.count ? OBS_TEXT_INFO_ERROR :
                (points.invalid || points.overflow) ? OBS_TEXT_INFO_WARNING : OBS_TEXT_INFO_NORMAL);
        }
    }
    return true;
}

static obs_properties_t *properties(void *data)
{
    obs_properties_t *p = obs_properties_create();
    obs_property_t *q = obs_properties_add_list(p, "quality", "Quality", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(q, "Low", 0);
    obs_property_list_add_int(q, "Medium", 1);
    obs_property_list_add_int(q, "High", 2);
    q = obs_properties_add_list(p, "launch_mode", "Launch mode", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(q, "Direction (original)", 0);
    obs_property_list_add_int(q, "Fixed nozzle points", 1);
    obs_property_set_modified_callback2(q, launch_ui, data);
    q = obs_properties_add_list(p, "edge", "Launch from", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(q, "Random", 0);
    obs_property_list_add_int(q, "Left", 1);
    obs_property_list_add_int(q, "Right", 2);
    obs_property_list_add_int(q, "Top", 3);
    obs_property_list_add_int(q, "Bottom", 4);
    obs_properties_add_float_slider(p, "edge_spread", "Origin spread along edge (%)", 0, 100, 1);
    q = obs_properties_add_list(p, "nozzle_units", "Nozzle coordinates", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(q, "Percent of source", 0);
    obs_property_list_add_int(q, "Pixels in source", 1);
    obs_property_set_modified_callback2(q, launch_ui, data);
    q = obs_properties_add_text(p, "nozzle_points", "Nozzle points (X,Y, one per line)", OBS_TEXT_MULTILINE);
    obs_property_set_long_description(q, "Top-left is 0,0. Use a decimal point. Up to 64 points; blank lines and # comments allowed. Coordinates are relative to the filtered source, not the output scene. Replace the values when switching units.");
    obs_property_set_modified_callback2(q, launch_ui, data);
    q = obs_properties_add_text(p, "nozzle_info", "Enter X,Y coordinates.", OBS_TEXT_INFO);
    obs_property_text_set_info_word_wrap(q, true);
    q = obs_properties_add_bool(p, "nozzle_all", "Fire all nozzles (one jet each)");
    obs_property_set_modified_callback2(q, launch_ui, data);
    obs_properties_add_bool(p, "nozzle_guides", "Show nozzle guides (VISIBLE IN OUTPUT)");
    obs_properties_add_int_slider(p, "aim", "Aim from top (%), -1 = Auto", -1, 100, 1);
    obs_properties_add_int_slider(p, "jets", "Jets", 1, 12, 1);
    obs_properties_add_float_slider(p, "volume", "Burst volume", 0.2, 6.0, 0.1);
    obs_properties_add_float_slider(p, "aim_distribution", "Jet aim distribution (%)", 0, 100, 1);
    obs_properties_add_float_slider(p, "spread", "Spray spread", 0, 1.20, 0.01);
    obs_properties_add_color(p, "color", "Liquid color");
    obs_properties_add_bool(p, "rainbow", "Rainbow bursts (multicolor jets)");
    obs_properties_add_float_slider(p, "opacity", "Opacity", 0.05, 3.0, 0.01);
    obs_properties_add_float_slider(p, "viscosity", "Viscosity", 0, 3, 0.01);
    obs_properties_add_float_slider(p, "flight", "Splash lifetime (s)", 0.5, 15, 0.05);
    obs_properties_add_float_slider(p, "hold", "Surface hold (s)", 0, 30, 0.05);
    obs_properties_add_float_slider(p, "fade", "Surface fade (s)", 0.1, 15, 0.05);
    obs_properties_add_button2(p, "water", "Apply Water preset", water_button, data);
    obs_properties_add_button2(p, "slime", "Apply Slime preset", slime_button, data);
    obs_properties_add_button2(p, "clear_slime", "Apply Clear Slime preset", clear_slime_button, data);
    obs_properties_add_button2(p, "fire", "Fire test burst", fire_button, data);
    obs_properties_add_int_slider(p, "sound_bus", "Sound channel (0 = off, add Liquidmaster Sound)", 0, 8, 1);
    obs_properties_add_bool(p, "lm_enabled", "Enable remote bursts (Streamer.bot)");
    obs_properties_add_float_slider(p, "lm_gap", "Remote burst interval (s)", 1, 10, 0.5);
    obs_properties_add_button2(p, "copy_chat", "Copy OBS Raw - Chat", copy_request, data);
    obs_properties_add_button2(p, "copy_reward", "Copy OBS Raw - Reward", copy_request, data);
    return p;
}

static void draw_texture(gs_texture_t *texture, unsigned width, unsigned height)
{
    gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
    gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), texture);
    while (gs_effect_loop(effect, "Draw"))
        gs_draw_sprite(texture, 0, width, height);
}

static void clear_target(unsigned width, unsigned height)
{
    struct vec4 clear;
    vec4_zero(&clear);
    gs_clear(GS_CLEAR_COLOR, &clear, 0, 0);
    gs_ortho(0, (float)width, 0, (float)height, -100, 100);
}

static bool capture_source(liquid_filter *f, obs_source_t *target, obs_source_t *parent)
{
    if (!f->source_capture)
        f->source_capture = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
    gs_texrender_reset(f->source_capture);
    if (!gs_texrender_begin(f->source_capture, f->width, f->height))
        return false;
    clear_target(f->width, f->height);
    gs_blend_state_push();
    gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
    unsigned flags = obs_source_get_output_flags(parent);
    if (target == parent && !(flags & (OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_ASYNC)))
        obs_source_default_render(target);
    else
        obs_source_video_render(target);
    gs_blend_state_pop();
    gs_texrender_end(f->source_capture);
    return true;
}

static void read_mask(liquid_filter *f, gs_stagesurf_t *surface)
{
    uint8_t *pixels;
    uint32_t pitch;
    if (!gs_stagesurface_map(surface, &pixels, &pitch))
        return;
    unsigned w = f->mask.width, h = f->mask.height;
    unsigned count = 0;
    float sum_x = 0, sum_y = 0;
    for (unsigned y = 0; y < h; y++) {
        for (unsigned x = 0; x < w; x++) {
            uint8_t a = pixels[y * pitch + 4 * x + 3];
            f->alpha[y * w + x] = a;
            if (a >= 80) {
                sum_x += (float)x + 0.5f;
                sum_y += (float)y + 0.5f;
                count++;
            }
        }
    }
    gs_stagesurface_unmap(surface);
    if (count) {
        float x = sum_x / ((float)count * w);
        float y = sum_y / ((float)count * h);
        if (f->mask.valid && (f->flow.count || f->film.active)) {
            f->mask.dx = x - f->mask.x;
            f->mask.dy = y - f->mask.y;
            float interval = fmaxf(0.001f, f->staged_at - f->mask_at);
            f->velocity_x = fmaxf(-1, fminf(1, f->mask.dx / interval));
            f->velocity_y = fmaxf(-1, fminf(1, f->mask.dy / interval));
        }
        f->mask.x = x;
        f->mask.y = y;
    }
    f->mask_at = f->staged_at;
    f->mask.valid = count != 0;
}

static void refresh_mask(liquid_filter *f, gs_texture_t *texture)
{
    unsigned w = f->mask.width, h = f->mask.height;
    if (!f->mask_capture)
        f->mask_capture = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
    gs_texrender_reset(f->mask_capture);
    if (!gs_texrender_begin(f->mask_capture, w, h))
        return;
    clear_target(w, h);
    gs_blend_state_push();
    gs_enable_blending(false);
    draw_texture(texture, w, h);
    gs_blend_state_pop();
    gs_texrender_end(f->mask_capture);
    gs_stage_texture(f->stage[f->slot], gs_texrender_get_texture(f->mask_capture));
    f->slot = 1u - f->slot;
    f->staged_at = f->render_time;
    f->staged = 1;
}

static void vertex(float x, float y, uint32_t color)
{
    gs_color(color);
    gs_vertex2f(x, y);
}

static bool prepare_liquid_shader(liquid_filter *f)
{
    if (!f->shader_attempted) {
        char *error = NULL;
        f->shader_attempted = true;
        f->liquid_shader = gs_effect_create(liquid_effect, "liquidmaster.effect", &error);
        if (!f->liquid_shader)
            blog(LOG_WARNING, "[Liquidmaster] Density shader unavailable: %s", error ? error : "unknown error");
        bfree(error);
    }
    if (f->liquid_shader && !f->density_texture && f->mask.width && f->mask.height)
        f->density_texture = gs_texture_create(f->mask.width, f->mask.height, GS_RGBA32F, 1, NULL, GS_DYNAMIC);
    return f->liquid_shader && f->density_texture;
}

static uint32_t tinted(uint32_t color, float a)
{
    return (color & 0x00ffffff) | ((uint32_t)(255 * fminf(1, fmaxf(0, a))) << 24);
}

static void draw_arch(const liquid_filter *f, const lm_thread *a,
                      float opacity, float lead_x, float lead_y)
{
    if (!a->partner || a->partner > LM_THREADS || a->bond < 0.02f)
        return;
    const lm_thread *b = &f->film.threads[a->partner - 1];
    if (b->mass <= 0 || a->peer_id != b->id) return;
    float volume = fminf(a->mass, b->mass);
    float width = fmaxf(0.65f, f->height * 0.0026f * sqrtf(volume));
    float alpha = opacity * a->bond * fminf(1, volume * 6);
    float x0 = (a->x + a->offset + lead_x) * f->width;
    float y0 = (a->y + a->length + lead_y) * f->height;
    float dx = (b->x + b->offset + lead_x) * f->width - x0;
    float dy = (b->y + b->length + lead_y) * f->height - y0;
    float sag = a->sag * f->height;
    float px = x0, py = y0, rx = 0, ry = 0;
    for (unsigned k = 0; k <= 16; k++) {
        float u = k / 16.0f;
        float cx = x0 + u * dx;
        float cy = y0 + u * dy + 4 * u * (1 - u) * sag;
        float slope = dy + 4 * (1 - 2 * u) * sag;
        float radius = width * (0.50f + 0.72f * fabsf(2 * u - 1));
        float inv = radius / fmaxf(0.01f, hypotf(dx, slope));
        float nx = -slope * inv, ny = dx * inv;
        if (k) {
            uint32_t light = tinted(0xffffff, alpha * 0.92f);
            uint32_t prev_body = tinted(lm_rgb_to_obs(lm_rgb_lerp(a->color, b->color, (k - 1) / 16.0f)), alpha * 0.46f);
            uint32_t body = tinted(lm_rgb_to_obs(lm_rgb_lerp(a->color, b->color, u)), alpha * 0.46f);
            vertex(px - rx, py - ry, light);
            vertex(px + rx, py + ry, prev_body);
            vertex(cx - nx, cy - ny, light);
            vertex(cx - nx, cy - ny, light);
            vertex(px + rx, py + ry, prev_body);
            vertex(cx + nx, cy + ny, body);
        }
        px = cx;
        py = cy;
        rx = nx;
        ry = ny;
    }
}

static void draw_threads(const liquid_filter *f, float opacity, float lead_x, float lead_y)
{
    gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_SOLID);
    struct vec4 white;
    vec4_set(&white, 1, 1, 1, 1);
    gs_effect_set_vec4(gs_effect_get_param_by_name(effect, "color"), &white);
    while (gs_effect_loop(effect, "SolidColored")) {
        gs_render_start(true);
        for (unsigned i = 0; i < LM_THREADS; i++) {
            const lm_thread *t = &f->film.threads[i];
            if (t->mass <= 0)
                continue;
            uint32_t thread_color = lm_rgb_to_obs(t->color);
            float x = (t->x + lead_x) * f->width, y = (t->y + lead_y) * f->height;
            draw_arch(f, t, opacity, lead_x, lead_y);
            float length = fmaxf(2, t->length * f->height);
            float scale = fminf(f->width, f->height);
            float root = fminf(0.019f * scale, (0.0015f + sqrtf(t->mass) * 0.006f) * scale);
            float load = t->mass / (0.65f + t->mass);
            float neck = fmaxf(0.50f, root * (0.14f + 0.29f * load) * (1 - t->stretch));
            float tip = root * (0.32f + 0.66f * load + 0.28f * t->stretch);
            float contact = fminf(1, t->contact_time * 12);
            float drift = t->offset * f->width;
            float body = fmaxf(length, tip * 2);
            float alpha = opacity * fminf(1, t->mass * 8);
            float prev_x = x, prev_y = y, prev_r = root;
            float prev_alpha = alpha * 0.72f;
            for (unsigned k = 1; k <= 14; k++) {
                /* Reserve four sections for the rounded end even on long, thin strands. */
                float end = fminf(0.45f, 2.2f * tip / body);
                float u = k <= 10 ? (1 - end) * k / 10.0f : 1 - end * (14 - k) / 4.0f;
                float cx = x + drift * u * (1.65f - 0.65f * u);
                float cy = y + body * u;
                float bulb = k <= 10 ? 0 : (k - 10) * 0.25f;
                float r = neck + (root - neck) * expf(-8 * u) +
                          tip * sqrtf(4 * bulb * (1 - bulb));
                r += contact * root * 1.4f * u * u * u * u;
                if (k == 14)
                    r = contact * root * 1.8f;
                float a = alpha * (0.18f + 0.54f * fminf(1, r / root));
                float bands[] = {-1, -0.75f, -0.42f, 0.67f, 1};
                for (int j = 0; j < 4; j++) {
                    uint32_t c = j == 1 ? 0x00ffffff : thread_color;
                    float shine = j == 1 ? 1.92f : j == 2 ? 0.56f : 0.92f;
                    uint32_t top = tinted(c, prev_alpha * shine), bottom = tinted(c, a * shine);
                    float l = bands[j], rgt = bands[j + 1];
                    vertex(prev_x + l * prev_r, prev_y, top);
                    vertex(prev_x + rgt * prev_r, prev_y, top);
                    vertex(cx + l * r, cy, bottom);
                    vertex(cx + l * r, cy, bottom);
                    vertex(prev_x + rgt * prev_r, prev_y, top);
                    vertex(cx + rgt * r, cy, bottom);
                }
                prev_x = cx;
                prev_y = cy;
                prev_r = r;
                prev_alpha = a;
            }
        }
        gs_render_stop(GS_TRIS);
    }
}

static void draw_liquid(liquid_filter *f, float opacity, float flight, float viscosity)
{
    unsigned width = f->mask.width, height = f->mask.height;
    float delay = fminf(0.036f, fmaxf(0, f->render_time - f->mask_at));
    float lead_x = f->velocity_x * delay, lead_y = f->velocity_y * delay;
    lm_density(&f->film, &f->flow, &f->mask, flight, viscosity, lead_x, lead_y, f->density);
    gs_texture_set_image(f->density_texture, (const uint8_t *)f->density, width * 4 * sizeof(float), false);
    gs_effect_t *shader = f->liquid_shader;
    struct vec2 pixel;
    vec2_set(&pixel, 1.0f / width, 1.0f / height);
    gs_effect_set_texture(gs_effect_get_param_by_name(shader, "image"), f->density_texture);
    gs_effect_set_texture(gs_effect_get_param_by_name(shader, "avatar"), gs_texrender_get_texture(f->source_capture));
    gs_effect_set_float(gs_effect_get_param_by_name(shader, "opacity"), opacity);
    gs_effect_set_vec2(gs_effect_get_param_by_name(shader, "pixel"), &pixel);
    while (gs_effect_loop(shader, "Draw"))
        gs_draw_sprite(f->density_texture, 0, f->width, f->height);
    if (f->film.active)
        draw_threads(f, opacity, lead_x, lead_y);
}

static void draw_drops(const liquid_filter *f, float opacity, float flight, float hold, float fade, float viscosity)
{
    static const float circle[8][2] = {
        {1,0}, {0.7071f,0.7071f}, {0,1}, {-0.7071f,0.7071f},
        {-1,0}, {-0.7071f,-0.7071f}, {0,-1}, {0.7071f,-0.7071f}
    };
    float base = (float)(f->width < f->height ? f->width : f->height);
    float delay = fminf(0.036f, fmaxf(0, f->render_time - f->mask_at));
    float lead_x = f->velocity_x * delay, lead_y = f->velocity_y * delay;
    gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_SOLID);
    struct vec4 white;
    vec4_set(&white, 1, 1, 1, 1);
    gs_effect_set_vec4(gs_effect_get_param_by_name(effect, "color"), &white);
    while (gs_effect_loop(effect, "SolidColored")) {
        gs_render_start(true);
        for (unsigned i = 0; i < f->flow.count; i++) {
            const lm_drop *d = &f->flow.drops[i];
            unsigned a = (unsigned)(255 * opacity * lm_opacity(d, flight, hold, fade));
            if (!a)
                continue;
            uint32_t drop_color = lm_rgb_to_obs(d->color);
            uint32_t fill = (drop_color & 0x00ffffff) | (a << 24);
            uint32_t rim = (drop_color & 0x00ffffff) | ((a / 2) << 24);
            float x = (d->x + (d->attached ? lead_x : 0)) * f->width;
            float y = (d->y + (d->attached ? lead_y : 0)) * f->height;
            float r = d->radius * base;
            float vx = d->vx * f->width, vy = d->vy * f->height;
            float angle = d->attached ? 1.5708f : atan2f(vy, vx);
            float ux = cosf(angle), uy = sinf(angle);
            float elongation = d->attached ? 1.65f + viscosity * 1.35f : 1 + fminf(hypotf(vx, vy) / base, 3.0f);
            if (d->link > (int)i && d->link < (int)f->flow.count) {
                const lm_drop *other = &f->flow.drops[d->link];
                float xx = (other->x + lead_x) * f->width;
                float yy = (other->y + lead_y) * f->height;
                float distance = hypotf(xx - x, yy - y);
                if (distance > 0.1f) {
                    unsigned other_a = (unsigned)(255 * opacity * lm_opacity(other, flight, hold, fade));
                    unsigned bridge_a = a < other_a ? a : other_a;
                    uint32_t bridge = tinted(lm_rgb_to_obs(lm_rgb_lerp(d->color, other->color, .5f)), (bridge_a * 4 / 5) / 255.0f);
                    float nx = (y - yy) / distance, ny = (xx - x) / distance;
                    float ra = r * 0.58f, rb = other->radius * base * 0.58f;
                    vertex(x + nx * ra, y + ny * ra, bridge);
                    vertex(x - nx * ra, y - ny * ra, bridge);
                    vertex(xx + nx * rb, yy + ny * rb, bridge);
                    vertex(x - nx * ra, y - ny * ra, bridge);
                    vertex(xx - nx * rb, yy - ny * rb, bridge);
                    vertex(xx + nx * rb, yy + ny * rb, bridge);
                }
            }
            for (unsigned j = 0; j < 8; j++) {
                vertex(x, y, fill);
                for (unsigned k = j; k <= j + 1; k++) {
                    float along = circle[k % 8][0] * r * elongation;
                    float across = circle[k % 8][1] * r;
                    vertex(x + ux * along - uy * across, y + uy * along + ux * across, rim);
                }
            }
        }
        gs_render_stop(GS_TRIS);
    }
}

static float number(obs_data_t *settings, const char *key, float min, float max)
{
    return fminf(max, fmaxf(min, (float)obs_data_get_double(settings, key)));
}

static void draw_nozzle_guides(const lm_nozzles *points, unsigned w, unsigned h)
{
    if (!points->count) return;
    gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_SOLID);
    struct vec4 white;
    vec4_set(&white, 1, 1, 1, 1);
    gs_effect_set_vec4(gs_effect_get_param_by_name(effect, "color"), &white);
    float radius = fmaxf(5, fminf(w, h) * .012f);
    while (gs_effect_loop(effect, "SolidColored")) {
        gs_render_start(true);
        for (unsigned i = 0; i < points->count; i++) {
            float x = points->points[i].x * w, y = points->points[i].y * h;
            uint32_t c = 0xff00eaff; /* yellow */
            vertex(x - radius, y, c); vertex(x + radius, y, c);
            vertex(x, y - radius, c); vertex(x, y + radius, c);
            for (unsigned k = 0; k < 16; k++) {
                float a = k * 6.283185307f / 16, b = (k + 1) * 6.283185307f / 16;
                vertex(x + cosf(a)*radius, y + sinf(a)*radius, c);
                vertex(x + cosf(b)*radius, y + sinf(b)*radius, c);
            }
        }
        gs_render_stop(GS_LINES);
    }
}

static void render(void *data, gs_effect_t *unused)
{
    (void)unused;
    liquid_filter *f = data;
    bool fire = atomic_exchange(&f->fire, false);
    if (!fire && lm_take(&f->remote, f->pending || f->flow.count >= 100))
        fire = true;
    float dt = f->elapsed;
    f->elapsed = 0;
    f->render_time += dt;
    f->pending = f->pending || fire;
    obs_data_t *s = obs_source_get_settings(f->context);
    bool fixed = obs_data_get_int(s, "launch_mode") == 1;
    bool guides = fixed && obs_data_get_bool(s, "nozzle_guides");
    bool idle = !f->pending && !f->flow.count && !f->film.active;
    if (idle) {
        f->staged = 0;
        f->mask.valid = false;
        f->velocity_x = f->velocity_y = 0;
        f->mask_timer = 0;
        if (!guides) {
            obs_data_release(s);
            obs_source_skip_video_filter(f->context);
            return;
        }
    }
    obs_source_t *target = obs_filter_get_target(f->context);
    obs_source_t *parent = obs_filter_get_parent(f->context);
    unsigned width = target ? obs_source_get_base_width(target) : 0;
    unsigned height = target ? obs_source_get_base_height(target) : 0;
    if (!parent || !width || !height) {
        f->flow.count = 0;
        memset(&f->film, 0, sizeof f->film);
        f->pending = false;
        obs_data_release(s);
        obs_source_skip_video_filter(f->context);
        return;
    }
    long long quality = obs_data_get_int(s, "quality");
    const budget b = budgets[quality >= 0 && quality < 3 ? quality : 1];
    if (f->flow.count > b.particles)
        f->flow.count = b.particles;
    if (f->width != width || f->height != height || f->size != b.mask_size || !f->stage[0] || !f->stage[1]) {
        release_staging(f);
        if (f->density_texture)
            gs_texture_destroy(f->density_texture);
        f->density_texture = NULL;
        memset(&f->film, 0, sizeof f->film);
        f->width = width;
        f->height = height;
        f->size = b.mask_size;
        unsigned longest = width > height ? width : height;
        f->mask.width = (unsigned)fmax(1, (double)width * f->size / longest);
        f->mask.height = (unsigned)fmax(1, (double)height * f->size / longest);
        for (unsigned i = 0; i < 2; i++)
            f->stage[i] = gs_stagesurface_create(f->mask.width, f->mask.height, GS_RGBA);
        f->mask_timer = 0;
    }
    if (!capture_source(f, target, parent)) {
        obs_data_release(s);
        obs_source_skip_video_filter(f->context);
        return;
    }
    gs_texture_t *texture = gs_texrender_get_texture(f->source_capture);
    lm_launch launch = {.fixed = fixed, .all = obs_data_get_bool(s, "nozzle_all"),
                        .edge_spread = number(s, "edge_spread", 0, 100) * .01f,
                        .aim_distribution = number(s, "aim_distribution", 0, 100) * .01f};
    if (fixed && (guides || f->pending))
        launch.nozzles = nozzle_settings(s, width, height);
    if (idle) {
        /* Guide-only output does not read back a mask or run the simulation. */
        gs_blend_state_push();
        gs_enable_blending(true);
        gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
        draw_texture(texture, width, height);
        draw_nozzle_guides(&launch.nozzles, width, height);
        gs_blend_state_pop();
        obs_data_release(s);
        return;
    }
    f->mask.dx = f->mask.dy = 0;
    if (f->staged && dt > 0) {
        read_mask(f, f->stage[1u - f->slot]);
        f->staged = 0;
    }
    f->mask_timer -= dt;
    if (f->stage[0] && f->stage[1] && !f->staged && (f->mask_timer <= 0 || f->pending)) {
        refresh_mask(f, texture);
        f->mask_timer = fmaxf(0, f->mask_timer + 1 / b.hz);
    }
    if (f->pending && (f->mask.valid || !f->stage[0] || !f->stage[1] || !fire)) {
        f->pending = false;
        unsigned jets = (unsigned)fmax(1, fmin(12, (double)obs_data_get_int(s, "jets")));
        unsigned edge = (unsigned)fmax(0, fmin(4, (double)obs_data_get_int(s, "edge")));
        f->flow.aim = 1 + (int)fmax(-1, fmin(100, (double)obs_data_get_int(s, "aim")));
        unsigned before = f->flow.count;
        if (fixed && !launch.nozzles.count)
            blog(LOG_WARNING, "[Liquidmaster] No valid fixed nozzle points; burst skipped");
        lm_burst_at(&f->flow, &f->mask, b.particles, jets, edge,
                    number(s, "volume", 0.2f, 6), number(s, "spread", 0, 1.20f),
                    obs_data_get_bool(s, "rainbow"), lm_rgb_from_obs((uint32_t)obs_data_get_int(s, "color")), &launch);
        if (f->flow.count > before && obs_source_active(parent))
            lm_sound_trigger(obs_data_get_int(s, "sound_bus"));
    }

    float flight = number(s, "flight", 0.5f, 15);
    float hold = number(s, "hold", 0, 30);
    float fade = number(s, "fade", 0.1f, 15);
    float thickness = number(s, "viscosity", 0, 3);
    float viscosity = fminf(1, thickness);
    lm_step(&f->flow, &f->mask, dt, viscosity, flight, hold, fade);
    bool combined = prepare_liquid_shader(f);
    if (combined && dt > 0)
        lm_film_step(&f->film, &f->flow, &f->mask, dt, thickness, hold, fade, b.particles);
    gs_blend_state_push();
    gs_enable_blending(true);
    gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
    draw_texture(texture, f->width, f->height);
    gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
    float opacity = number(s, "opacity", 0.05f, 3);
    if (combined)
        draw_liquid(f, opacity, flight, viscosity);
    else
        draw_drops(f, fminf(1, opacity), flight, hold, fade, viscosity);
    if (guides)
        draw_nozzle_guides(&launch.nozzles, width, height);
    gs_blend_state_pop();
    obs_data_release(s);
}

bool obs_module_load(void)
{
    static struct obs_source_info info = {
        .id = "liquidmaster_filter",
        .type = OBS_SOURCE_TYPE_FILTER,
        .output_flags = OBS_SOURCE_VIDEO,
        .get_name = name,
        .create = create,
        .destroy = destroy,
        .update = update,
        .get_defaults = defaults,
        .get_properties = properties,
        .video_tick = tick,
        .video_render = render
    };
    obs_register_source(&info);
    lm_register_sound();
    return true;
}
