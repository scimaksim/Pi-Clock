/*
 * test_grid_alignment.c - Regression test: global grid overlays must
 * land at the right longitude.
 *
 * The cloud and precipitation layers read NOAA GFS grids, and the
 * aurora layer reads the NOAA OVATION grid. Both grids start at
 * 0° longitude (column 0 = 0°E, column 359 = 359°E), but
 * pic_paint_viewport expects a surface whose column 0 is 180°W.
 * If a layer copies grid columns straight through, everything it
 * draws ends up 180° of longitude away from where it should be.
 *
 * For each layer, the test puts one small blob of data at a known
 * place (Raleigh, Tokyo, Sydney, London), renders the layer at
 * several centre longitudes and zoom levels, and checks that the
 * drawn blob's centre is within 2° of that place on screen.
 *
 * Build and run:  make -C renderer test
 *
 * SPDX-License-Identifier: GPL-2.0-only
 */

#include "../layer.h"
#include "../config.h"
#include "../wind.h"
#include "../aurora.h"
#include <cairo/cairo.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

extern void pic_layer_render_cloud(cairo_t *, int, int, time_t, void *);
extern void pic_layer_render_precip(cairo_t *, int, int, time_t, void *);
extern void pic_layer_render_aurora(cairo_t *, int, int, time_t, void *);

#define W 1024
#define H 600
#define TOL_DEG 2.0

typedef struct { const char *name; double lat, lon; } place_t;

static const place_t places[] = {
    {"Raleigh", 35.8,  -78.6},
    {"Tokyo",   35.7,  139.7},
    {"Sydney", -33.9,  151.2},
    {"London",  51.5,   -0.1},
};

/* Viewports: centre longitude and zoom (0..1). QTH is Raleigh so
 * zoomed views pan toward it, as on the real clock. */
typedef struct { double center_lon, zoom; } view_t;
static const view_t views[] = {
    {0.0, 0.0}, {-79.0, 0.0}, {140.0, 0.0}, {-79.0, 0.5}, {-79.0, 1.0},
};

static pic_wind_t   wind;
static pic_aurora_t aurora;

/* Grid cell for a lat/lon in a 0°E-first, 90°N-first 1° grid. */
static void cell(double lat, double lon, int *gy, int *gx)
{
    double l = fmod(lon, 360.0);
    if (l < 0) l += 360.0;
    *gy = (int)lround(90.0 - lat);
    *gx = ((int)lround(l)) % 360;
}

static void put_blob(float grid[181][360], const place_t *p, float v)
{
    int gy, gx, dy, dx;
    memset(grid, 0, sizeof(float) * 181 * 360);
    cell(p->lat, p->lon, &gy, &gx);
    for (dy = -1; dy <= 1; dy++)
        for (dx = -1; dx <= 1; dx++)
            grid[gy + dy][(gx + dx + 360) % 360] = v;
}

/* Alpha-weighted centre of everything drawn, as lat/lon.
 * Returns 0 if nothing was drawn on screen. */
static int blob_centre(cairo_surface_t *s, double *lat, double *lon)
{
    unsigned char *d;
    int stride, x, y;
    double sw = 0, sx = 0, sy = 0;
    double ref_x = -1;

    cairo_surface_flush(s);
    d = cairo_image_surface_get_data(s);
    stride = cairo_image_surface_get_stride(s);
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            unsigned int px = *(unsigned int *)(d + y * stride + x * 4);
            double a = (px >> 24) & 0xff;
            double xx = x;
            if (a == 0) continue;
            /* Keep a blob that straddles the screen edge together. */
            if (ref_x < 0) ref_x = x;
            if (xx - ref_x > W / 2) xx -= W;
            if (ref_x - xx > W / 2) xx += W;
            sw += a; sx += a * xx; sy += a * y;
        }
    if (sw == 0) return 0;
    *lon = pic_x_to_lon(sx / sw + 0.5, W);
    *lat = pic_y_to_lat(sy / sw + 0.5, H);
    return 1;
}

static double lon_diff(double a, double b)
{
    double d = fmod(a - b + 540.0, 360.0) - 180.0;
    return fabs(d);
}

static int on_screen(const place_t *p)
{
    double x = pic_lon_to_x(p->lon, W), y = pic_lat_to_y(p->lat, H);
    return x > 20 && x < W - 20 && y > 20 && y < H - 20;
}

typedef struct {
    const char *name;
    void (*render)(cairo_t *, int, int, time_t, void *);
    void *data;
    float (*grid)[360];
    float value;
    time_t *ref;
} layer_case_t;

int main(void)
{
    static time_t no_ref = 0;
    layer_case_t layers[] = {
        {"cloud",  pic_layer_render_cloud,  &wind,   wind.cloud,  100.0f, &wind.ref_time},
        {"precip", pic_layer_render_precip, &wind,   wind.precip,  30.0f, &wind.ref_time},
        {"aurora", pic_layer_render_aurora, &aurora, aurora.prob,  90.0f, &no_ref},
    };
    size_t li, vi, pi;
    int checks = 0, failures = 0;
    time_t stamp = 1000;

    memset(&wind, 0, sizeof wind);
    memset(&aurora, 0, sizeof aurora);
    pthread_mutex_init(&wind.mutex, NULL);
    pthread_mutex_init(&aurora.mutex, NULL);
    wind.valid = 1; wind.has_cloud = 1; wind.has_precip = 1;
    aurora.valid = 1;

    pic_config.qth_lat = 35.8;
    pic_config.qth_lon = -78.6;

    for (li = 0; li < sizeof layers / sizeof layers[0]; li++)
    for (vi = 0; vi < sizeof views / sizeof views[0]; vi++)
    for (pi = 0; pi < sizeof places / sizeof places[0]; pi++) {
        const place_t *p = &places[pi];
        cairo_surface_t *s;
        cairo_t *cr;
        double lat, lon;

        pic_config.center_lon = views[vi].center_lon;
        pic_config.map_zoom = views[vi].zoom;
        pic_config_recompute_viewport();   /* bumps viewport_gen */
        if (!on_screen(p)) continue;

        put_blob(layers[li].grid, p, layers[li].value);
        *layers[li].ref = ++stamp;          /* force cache rebuild */
        aurora.last_fetched = stamp;

        s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
        cr = cairo_create(s);
        layers[li].render(cr, W, H, (time_t)stamp, layers[li].data);
        cairo_destroy(cr);

        checks++;
        if (!blob_centre(s, &lat, &lon)) {
            printf("FAIL %-6s %-7s view(lon %6.1f, zoom %.1f): nothing drawn\n",
                   layers[li].name, p->name, views[vi].center_lon, views[vi].zoom);
            failures++;
        } else if (lon_diff(lon, p->lon) > TOL_DEG || fabs(lat - p->lat) > TOL_DEG) {
            printf("FAIL %-6s %-7s view(lon %6.1f, zoom %.1f): drawn at %.1f,%.1f, expected %.1f,%.1f\n",
                   layers[li].name, p->name, views[vi].center_lon, views[vi].zoom,
                   lat, lon, p->lat, p->lon);
            failures++;
        }
        cairo_surface_destroy(s);
    }

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
