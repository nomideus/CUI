/* Rounded drawing clips: headless software pixel regressions at 1x and 2x. */
#include <cui/cui.h>
#include <cui/cui_render.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BG 64

typedef struct fixture {
    cui_sw_renderer *sw;
    cui_ctx *ui;
    uint8_t *pixels;
    int scale, width, height;
} fixture;

static fixture create_fixture(int scale, int width, int height) {
    fixture f = {0};
    f.scale = scale;
    f.width = width * scale;
    f.height = height * scale;
    f.sw = cui_sw_create();
    if (f.sw) f.ui = cui_create(&(cui_ctx_desc){ .renderer = cui_sw_iface(f.sw) });
    f.pixels = calloc((size_t)f.width * f.height, 4);
    if (!f.sw || !f.ui || !f.pixels) {
        fprintf(stderr, "rounding fixture allocation failed\n");
        exit(2);
    }
    cui_theme_get(f.ui)->motion = 0.0f;
    cui_set_viewport(f.ui, (float)width, (float)height, (float)scale);
    return f;
}

static void begin(fixture *f) {
    cui_begin_frame(f->ui, 1.0f / 60.0f);
    cui_draw_rect(f->ui, (cui_rect){0, 0, (float)f->width / f->scale,
        (float)f->height / f->scale}, CUI_CORNERS(0), CUI_RGB(0x404040));
}

static void render(fixture *f) {
    cui_end_frame(f->ui);
    cui_sw_render(f->sw, cui_get_draw_data(f->ui), f->pixels,
                  f->width, f->height, f->width * 4, CUI_SW_RGBA);
}

static void destroy(fixture *f) {
    cui_destroy(f->ui);
    cui_sw_destroy(f->sw);
    free(f->pixels);
}

static int red_at(const fixture *f, int x, int y) {
    if (x < 0 || y < 0 || x >= f->width || y >= f->height) {
        fprintf(stderr, "rounding sample outside framebuffer: %d,%d\n", x, y);
        exit(2);
    }
    return f->pixels[((size_t)y * f->width + x) * 4];
}

static float rounded_distance(float x, float y, cui_rect r, float radius) {
    float qx = fabsf(x - r.x - r.w * 0.5f) - (r.w * 0.5f - radius);
    float qy = fabsf(y - r.y - r.h * 0.5f) - (r.h * 0.5f - radius);
    return hypotf(fmaxf(qx, 0), fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) - radius;
}

static const cui_rect mask_rect = {50.25f, 50.75f, 100, 100};

static void draw_pattern(cui_ctx *ui, cui_texture texture, int mode) {
    cui_rect r = {40, 40, 120, 120};
    switch (mode) {
    case 0:
        cui_draw_rect(ui, r, CUI_CORNERS(0), CUI_RGB(0xFFFFFF));
        break;
    case 1:
        cui_draw_image(ui, texture, r, (cui_rect){0, 0, 1, 1}, CUI_CORNERS(0), CUI_RGB(0xFFFFFF));
        break;
    case 2:
        cui_draw_rect_border(ui, (cui_rect){50, 50, 100, 100}, CUI_CORNERS(0),
                             CUI_TRANSPARENT, CUI_RGB(0xFFFFFF), 14);
        break;
    case 3: {
        const cui_vec2 polygon[] = {{40, 40}, {160, 40}, {160, 160}, {40, 160}};
        cui_draw_polygon(ui, polygon, 4, CUI_RGB(0xFFFFFF));
        break;
    }
    default:
        for (int y = 40; y < 160; y += 18)
            cui_draw_text(ui, CUI_FONT_BODY, 22, (cui_vec2){40, (float)y},
                          CUI_RGB(0xFFFFFF), "MMMMMMMM", -1);
        break;
    }
}

static int test_clip_modes(int scale) {
    fixture f = create_fixture(scale, 200, 200);
    uint8_t white[4 * 4 * 4];
    memset(white, 255, sizeof(white));
    cui_texture texture = cui_image_create(f.ui, 4, 4, white);
    size_t bytes = (size_t)f.width * f.height * 4;
    uint8_t *reference = malloc(bytes);
    if (!texture || !reference) exit(2);
    int failures = 0;
    for (int mode = 0; mode < 5; ++mode) {
        begin(&f);
        draw_pattern(f.ui, texture, mode);
        render(&f);
        memcpy(reference, f.pixels, bytes);
        begin(&f);
        cui_push_clip_rounded(f.ui, mask_rect, CUI_CORNERS(35));
        /* An ordinary nested clip must retain its parent's rounded mask. */
        cui_push_clip(f.ui, (cui_rect){30, 30, 140, 140});
        draw_pattern(f.ui, texture, mode);
        cui_pop_clip(f.ui);
        cui_pop_clip(f.ui);
        render(&f);
        int leaks = 0, lost = 0, inside_ink = 0, clipped_ink = 0;
        for (int y = 0; y < f.height; ++y) for (int x = 0; x < f.width; ++x) {
            float d = rounded_distance((x + 0.5f) / scale, (y + 0.5f) / scale, mask_rect, 35);
            int original = reference[((size_t)y * f.width + x) * 4];
            int actual = red_at(&f, x, y);
            if (d > 1) {
                if (abs(actual - BG) > 1) ++leaks;
                if (abs(original - BG) > 1) ++clipped_ink;
            } else if (d < -2) {
                if (abs(actual - original) > 1) ++lost;
                if (actual > BG + 1) ++inside_ink;
            }
        }
        int fail = leaks || lost || !inside_ink || !clipped_ink;
        printf("  [%s] rounded-clip scale=%d mode=%d leaks=%d lost=%d\n",
               fail ? "FAIL" : "PASS", scale, mode, leaks, lost);
        failures += fail;
    }
    free(reference);
    cui_image_destroy(f.ui, texture);
    destroy(&f);
    return failures;
}

static int test_clip_stack(int scale) {
    fixture f = create_fixture(scale, 200, 200);
    size_t bytes = (size_t)f.width * f.height * 4;
    uint8_t *single = malloc(bytes);
    if (!single) exit(2);
    for (int count = 1; count <= 2; ++count) {
        begin(&f);
        for (int i = 0; i < count; ++i)
            cui_push_clip_rounded(f.ui, mask_rect, CUI_CORNERS(35));
        cui_draw_rect(f.ui, (cui_rect){30, 30, 140, 140}, CUI_CORNERS(0), CUI_RGB(0xFFFFFF));
        for (int i = 0; i < count; ++i) cui_pop_clip(f.ui);
        render(&f);
        if (count == 1) memcpy(single, f.pixels, bytes);
    }
    int aa_changes = 0;
    for (size_t i = 0; i < bytes; i += 4)
        if (abs((int)single[i] - f.pixels[i]) > 1) ++aa_changes;
    free(single);

    cui_rect inner = {80.75f, 60.25f, 70, 80};
    begin(&f);
    cui_push_clip_rounded(f.ui, mask_rect, CUI_CORNERS(35));
    cui_push_clip_rounded(f.ui, inner, CUI_CORNERS(25));
    cui_draw_rect(f.ui, (cui_rect){0, 0, 200, 200}, CUI_CORNERS(0), CUI_RGB(0xFFFFFF));
    cui_pop_clip(f.ui);
    cui_pop_clip(f.ui);
    render(&f);
    int intersection_leaks = 0;
    for (int y = 0; y < f.height; ++y) for (int x = 0; x < f.width; ++x) {
        float px = (x + 0.5f) / scale, py = (y + 0.5f) / scale;
        if ((rounded_distance(px, py, mask_rect, 35) > 1 || rounded_distance(px, py, inner, 25) > 1)
            && abs(red_at(&f, x, y) - BG) > 1) ++intersection_leaks;
    }
    bool intersection_visible = red_at(&f, 110 * scale, 100 * scale) > 200;

    begin(&f);
    for (int i = 0; i <= CUI_MAX_ROUNDED_CLIPS; ++i)
        cui_push_clip_rounded(f.ui, mask_rect, CUI_CORNERS(35));
    cui_draw_rect(f.ui, (cui_rect){0, 0, 200, 200}, CUI_CORNERS(0), CUI_RGB(0xFFFFFF));
    cui_pop_clip(f.ui); /* overflow must restore the valid depth-three mask */
    cui_draw_rect(f.ui, (cui_rect){90, 90, 20, 20}, CUI_CORNERS(0), CUI_RGB(0xFFFFFF));
    for (int i = 0; i < CUI_MAX_ROUNDED_CLIPS; ++i) cui_pop_clip(f.ui);
    cui_draw_rect(f.ui, (cui_rect){10, 10, 10, 10}, CUI_CORNERS(0), CUI_RGB(0xFFFFFF));
    render(&f);
    int overflow = red_at(&f, 100 * scale, 70 * scale);
    int restored_inner = red_at(&f, 100 * scale, 100 * scale);
    int restored_outer = red_at(&f, 15 * scale, 15 * scale);
    int fail = aa_changes || intersection_leaks || !intersection_visible ||
        overflow != BG || restored_inner != 255 || restored_outer != 255;
    printf("  [%s] rounded-stack scale=%d duplicate-aa=%d intersection-leaks=%d overflow=%d restored=%d/%d\n",
           fail ? "FAIL" : "PASS", scale, aa_changes, intersection_leaks,
           overflow, restored_inner, restored_outer);
    destroy(&f);
    return fail;
}

static int test_incremental_clip(int scale) {
    fixture f = create_fixture(scale, 200, 200);
    cui_sw_set_incremental(f.sw, true);
    begin(&f);
    cui_push_clip_rounded(f.ui, mask_rect, CUI_CORNERS(10));
    cui_draw_rect(f.ui, (cui_rect){30, 30, 140, 140}, CUI_CORNERS(0), CUI_RGB(0xFFFFFF));
    cui_pop_clip(f.ui);
    render(&f);
    int before = red_at(&f, 55 * scale, 55 * scale);
    cui_draw_data dd = *cui_get_draw_data(f.ui);
    cui_draw_cmd *commands = malloc((size_t)dd.command_count * sizeof(*commands));
    if (!commands) exit(2);
    memcpy(commands, dd.commands, (size_t)dd.command_count * sizeof(*commands));
    dd.commands = commands;
    /* Keep vertices, indices, scissor and pixels identical; only radius changes. */
    for (int i = 0; i < dd.command_count; ++i)
        for (int k = 0; k < commands[i].round_clip_count; ++k)
            commands[i].round_clips[k].radius = CUI_CORNERS(35.0f * scale);
    cui_sw_render(f.sw, &dd, f.pixels, f.width, f.height, f.width * 4, CUI_SW_RGBA);
    int after = red_at(&f, 55 * scale, 55 * scale);
    int x, y, w, h;
    bool updated = cui_sw_last_damage(f.sw, &x, &y, &w, &h);
    cui_sw_render(f.sw, &dd, f.pixels, f.width, f.height, f.width * 4, CUI_SW_RGBA);
    bool unchanged = !cui_sw_last_damage(f.sw, &x, &y, &w, &h);
    int fail = before != 255 || after != BG || !updated || !unchanged;
    printf("  [%s] incremental-rounded-clip scale=%d pixel=%d->%d updated=%d unchanged=%d\n",
           fail ? "FAIL" : "PASS", scale, before, after, updated, unchanged);
    free(commands);
    destroy(&f);
    return fail;
}

static int test_rect_clip_overflow(int scale) {
    fixture f = create_fixture(scale, 200, 200);
    begin(&f);
    /* 63 valid nested rectangles plus two pushes beyond the 64-slot stack. */
    for (int i = 0; i < 65; ++i) cui_push_clip(f.ui, (cui_rect){50, 50, 100, 100});
    cui_draw_rect(f.ui, (cui_rect){0, 0, 200, 200}, CUI_CORNERS(0), CUI_RGB(0xFFFFFF));
    cui_pop_clip(f.ui);
    cui_draw_rect(f.ui, (cui_rect){0, 0, 200, 200}, CUI_CORNERS(0), CUI_RGB(0xFFFFFF));
    cui_pop_clip(f.ui);
    cui_draw_rect(f.ui, (cui_rect){90, 90, 20, 20}, CUI_CORNERS(0), CUI_RGB(0xFFFFFF));
    for (int i = 0; i < 63; ++i) cui_pop_clip(f.ui);
    cui_draw_rect(f.ui, (cui_rect){10, 10, 10, 10}, CUI_CORNERS(0), CUI_RGB(0xFFFFFF));
    render(&f);
    int overflow = red_at(&f, 100 * scale, 70 * scale);
    int restored_inner = red_at(&f, 100 * scale, 100 * scale);
    int restored_outer = red_at(&f, 15 * scale, 15 * scale);
    int fail = overflow != BG || restored_inner != 255 || restored_outer != 255;
    printf("  [%s] rect-stack-overflow scale=%d overflow=%d restored=%d/%d\n",
           fail ? "FAIL" : "PASS", scale, overflow, restored_inner, restored_outer);
    destroy(&f);
    return fail;
}

int main(void) {
    int failures = 0;
    for (int scale = 1; scale <= 2; ++scale) {
        failures += test_clip_modes(scale);
        failures += test_clip_stack(scale);
        failures += test_incremental_clip(scale);
        failures += test_rect_clip_overflow(scale);
    }
    printf("rounded clips: %d failing cases\n", failures);
    return failures ? 1 : 0;
}
