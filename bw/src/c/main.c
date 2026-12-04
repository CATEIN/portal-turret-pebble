// Portal Turret B&W (aplite / black-and-white watches).
//
// Minimal wireframe watchface: the Portal turret drawn as white 1-pixel
// wireframe edges on black, slowly rotating, with its eye and the time.
//
// The mesh (resources/turret_bw.bin, tools/make_bw_model.py) is non-mirrored,
// stripped to vertices + triangles, stored in FLASH. It's small (~9.6KB); this
// app is tiny, so it loads the whole mesh into RAM once, fitting aplite's ~24KB.
//
// 1-bit framebuffer (GBitmapFormat1Bit): pixels are packed bits, MSB first.

#include <pebble.h>

#define MODEL_RES RESOURCE_ID_TURRET_MODEL
#define BW_WHITE 1  // 1-bit pixels: 1 = white, 0 = black
#define BW_BLACK 0

// ---------------------------------------------------------------------------
// Model (see tools/make_bw_model.py)

typedef struct __attribute__((packed)) {
  char magic[4];
  uint16_t nverts;
  uint16_t ntris;
  float vscale;               // vertex = int16 * vscale
  float center[3];            // bbox centre
  float height;               // bbox height
  float width;                // bbox width
  float eye[3];               // eye centre (eye faces +z, up is +y)
  float eye_r;                // eye housing radius
} BWModelHeader;

#define BW_HEADER_SIZE 48

static BWModelHeader s_hdr;
static bool s_hdr_ok;
static ResHandle s_res;
static uint8_t *s_model;          // nverts*6 + ntris*6, in RAM
static const int16_t *s_verts;    // nverts * 3
static const uint16_t *s_tris;    // ntris * 3

// ---------------------------------------------------------------------------
// Screen

typedef struct { int32_t x, y; int32_t z; } ScreenVert;  // x,y 24.8; z depth

#define MAX_ROWS (PBL_DISPLAY_HEIGHT > PBL_DISPLAY_WIDTH ? PBL_DISPLAY_HEIGHT : PBL_DISPLAY_WIDTH)

static uint8_t *s_row_data[MAX_ROWS];
static int16_t s_row_min[MAX_ROWS], s_row_max[MAX_ROWS];
static int s_fb_w, s_fb_h;

static inline void put_px_bw(int y, int x, uint8_t c) {
  int by = x >> 3;
  if (c) s_row_data[y][by] |= (uint8_t)(1 << (7 - (x & 7)));
  else   s_row_data[y][by] &= (uint8_t)~(1 << (7 - (x & 7)));
}

static inline void fill_span_bw(int y, int32_t x0, int32_t x1, uint8_t c) {
  for (int32_t x = x0; x <= x1; x++) put_px_bw(y, x, c);
}

// first pixel index whose centre is >= v (v in 24.8)
static inline int32_t ceil_px(int32_t v) { return (v - 128 + 255) >> 8; }

// dx/dy in 16.16 (dy > 0)
static inline int64_t slope(int32_t dx, int32_t dy) {
  uint32_t inv = (1u << 30) / (uint32_t)dy;
  return ((int64_t)dx * inv) >> 14;
}

// a filled triangle in solid black or white
static void raster_tri_bw(const ScreenVert *a, const ScreenVert *b, const ScreenVert *c,
                          uint8_t color) {
  const ScreenVert *t;
  if (a->y > b->y) { t = a; a = b; b = t; }
  if (b->y > c->y) { t = b; b = c; c = t; }
  if (a->y > b->y) { t = a; a = b; b = t; }
  if (c->y == a->y) return;
  int32_t y_start = ceil_px(a->y);
  int32_t y_end = ceil_px(c->y);
  if (y_start < 0) y_start = 0;
  if (y_end > s_fb_h) y_end = s_fb_h;
  if (y_end > MAX_ROWS) y_end = MAX_ROWS;
  if (y_start >= y_end) return;
  int64_t d02 = slope(c->x - a->x, c->y - a->y);
  int64_t d01 = b->y > a->y ? slope(b->x - a->x, b->y - a->y) : 0;
  int64_t d12 = c->y > b->y ? slope(c->x - b->x, c->y - b->y) : 0;
  for (int32_t y = y_start; y < y_end; y++) {
    int32_t yc = (y << 8) + 128;
    int32_t xa = a->x + (int32_t)(((int64_t)(yc - a->y) * d02) >> 16);
    int32_t xb;
    if (yc < b->y) xb = a->x + (int32_t)(((int64_t)(yc - a->y) * d01) >> 16);
    else           xb = b->x + (int32_t)(((int64_t)(yc - b->y) * d12) >> 16);
    if (xa > xb) { int32_t tmp = xa; xa = xb; xb = tmp; }
    int32_t x0 = ceil_px(xa);
    int32_t x1 = ceil_px(xb) - 1;
    if (x0 < s_row_min[y]) x0 = s_row_min[y];
    if (x1 > s_row_max[y]) x1 = s_row_max[y];
    if (x0 > x1) continue;
    fill_span_bw(y, x0, x1, color);
  }
}

// a 1-pixel line (Bresenham), clipped to the screen, 1-bit packed
static void draw_line_bw(const ScreenVert *p0, const ScreenVert *p1, uint8_t color) {
  float x0 = p0->x / 256.0f, y0 = p0->y / 256.0f, x1 = p1->x / 256.0f, y1 = p1->y / 256.0f;
  float w = s_fb_w, h = s_fb_h;
  float t0 = 0, t1 = 1, dx = x1 - x0, dy = y1 - y0;
  float pp[4] = { -dx, dx, -dy, dy }, qq[4] = { x0, w - 1 - x0, y0, h - 1 - y0 };
  for (int i = 0; i < 4; i++) {
    if (pp[i] == 0) { if (qq[i] < 0) return; }
    else {
      float t = qq[i] / pp[i];
      if (pp[i] < 0) { if (t > t1) return; if (t > t0) t0 = t; }
      else           { if (t < t0) return; if (t < t1) t1 = t; }
    }
  }
  int32_t ax = (int32_t)(x0 + t0 * dx), ay = (int32_t)(y0 + t0 * dy);
  int32_t bx = (int32_t)(x0 + t1 * dx), by = (int32_t)(y0 + t1 * dy);
  int32_t ddx = bx > ax ? bx - ax : ax - bx, ddy = by > ay ? by - ay : ay - by;
  int32_t sx = ax < bx ? 1 : -1, sy = ay < by ? 1 : -1;
  int32_t err = ddx - ddy;
  for (;;) {
    if (ay >= 0 && ay < s_fb_h && ax >= s_row_min[ay] && ax <= s_row_max[ay]) {
      put_px_bw(ay, ax, color);
    }
    if (ax == bx && ay == by) break;
    int32_t e2 = 2 * err;
    if (e2 > -ddy) { err -= ddy; ax += sx; }
    if (e2 < ddx) { err += ddx; ay += sy; }
  }
}

// ---------------------------------------------------------------------------
// Camera (fixed point; no FPU on the watch)

static int32_t s_ys, s_yc;      // yaw sin/cos (TRIG_MAX_RATIO)
static int32_t s_ccx, s_ccz;    // yaw pivot
static int32_t s_tx, s_ty, s_tz; // look-at
static int32_t s_dist;
static int64_t s_k12;           // projection factor << 12
static int32_t s_cx256, s_cy256;


static void setup_camera(int32_t W, int32_t H, int32_t yaw) {
  float iv = 1.0f / s_hdr.vscale;
  float w = W, ht = H;
  s_ys = sin_lookup(yaw);
  s_yc = cos_lookup(yaw);
  s_ccx = (int32_t)(s_hdr.center[0] * iv);
  s_ccz = (int32_t)(s_hdr.center[2] * iv);

  float s1a = ht * 0.80f / s_hdr.height;
  float s1b = w * 0.90f / s_hdr.width;
  float s1 = s1a < s1b ? s1a : s1b;
  float scale = s1;               // pixels per model unit at the target

  int32_t cx = s_ccx, cy = (int32_t)((s_hdr.center[1] - 0.07f * s_hdr.height) * iv);
  int32_t cz = s_ccz;
  // recentre target onto the eye->body midpoint like the main face
  s_tx = cx; s_ty = cy; s_tz = cz;
  s_dist = (int32_t)(s_hdr.height * 2.5f * iv);
  s_cx256 = (int32_t)(w * 128.0f);
  s_cy256 = (int32_t)(ht * 128.0f);
  s_k12 = (int64_t)(scale * s_hdr.vscale * 256.0f * s_dist * 4096.0f);
}

static inline void yaw_q(int32_t *x, int32_t *z) {
  int32_t dx = *x - s_ccx, dz = *z - s_ccz;
  *x = s_ccx + (int32_t)(((int64_t)dx * s_yc + (int64_t)dz * s_ys) >> 16);
  *z = s_ccz + (int32_t)(((int64_t)dz * s_yc - (int64_t)dx * s_ys) >> 16);
}

static void project(int32_t x, int32_t y, int32_t z, ScreenVert *out) {
  int32_t dy = y - s_ty, dz = z - s_tz;
  int32_t zc = s_dist - dz;
  if (zc < s_dist / 16) zc = s_dist / 16;
  uint32_t inv = 0x80000000u / (uint32_t)zc;
  int64_t f = (s_k12 * inv) >> 31;
  out->x = s_cx256 + (int32_t)(((int64_t)(x - s_tx) * f) >> 12);
  out->y = s_cy256 - (int32_t)(((int64_t)dy * f) >> 12);
  out->z = zc;
}

static void read_vert(int idx, int32_t *x, int32_t *y, int32_t *z) {
  const int16_t *v = s_verts + idx * 3;
  *x = v[0]; *y = v[1]; *z = v[2];
}

// ---------------------------------------------------------------------------
// Wireframe

static void render_wireframe(void) {
  for (int i = 0; i < s_hdr.ntris; i++) {
    const uint16_t *idx = s_tris + i * 3;
    ScreenVert sv[3];
    for (int k = 0; k < 3; k++) {
      int32_t x, y, z;
      read_vert(idx[k], &x, &y, &z);
      int32_t px = x, pz = z;
      yaw_q(&px, &pz);
      project(px, y, pz, &sv[k]);
    }
    draw_line_bw(&sv[0], &sv[1], BW_WHITE);
    draw_line_bw(&sv[1], &sv[2], BW_WHITE);
    draw_line_bw(&sv[2], &sv[0], BW_WHITE);
  }
}

// ---------------------------------------------------------------------------
// The eye (rings + a lit wedge for minute/hour) in black and white

static void eye_pt(int32_t angle, int32_t r1000, ScreenVert *out) {
  int32_t rr = (int32_t)(s_hdr.eye_r * (1.0f / s_hdr.vscale)) * r1000 / 1000;
  // rotate the eye disc with the turret's yaw
  int32_t ox = (int32_t)(((int64_t)rr * sin_lookup(angle)) >> 16);
  int32_t oy = (int32_t)(((int64_t)rr * cos_lookup(angle)) >> 16);
  int32_t ex = (int32_t)(s_hdr.eye[0] * (1.0f / s_hdr.vscale)) + ox;
  int32_t ez = (int32_t)(s_hdr.eye[2] * (1.0f / s_hdr.vscale));
  int32_t ey = (int32_t)(s_hdr.eye[1] * (1.0f / s_hdr.vscale)) + oy;
  int32_t px = ex, pz = ez;
  yaw_q(&px, &pz);
  project(px, ey, pz, out);
}

static void fill_ring_bw(int32_t r0, int32_t r1, uint8_t color) {
  const int segs = 32;
  ScreenVert c, pi0, po0, pi1, po1;
  eye_pt(0, 0, &c);
  eye_pt(0, r0, &pi0);
  eye_pt(0, r1, &po0);
  for (int i = 1; i <= segs; i++) {
    int32_t a = i * TRIG_MAX_ANGLE / segs;
    eye_pt(a, r1, &po1);
    if (r0 == 0) {
      raster_tri_bw(&c, &po0, &po1, color);
    } else {
      eye_pt(a, r0, &pi1);
      raster_tri_bw(&pi0, &po0, &po1, color);
      raster_tri_bw(&pi0, &po1, &pi1, color);
      pi0 = pi1;
    }
    po0 = po1;
  }
}

static void render_eye_bw(struct tm *t) {
  // housing: white rim, black lens
  fill_ring_bw(1160, 1220, BW_WHITE);
  fill_ring_bw(1000, 1160, BW_BLACK);
  fill_ring_bw(0, 1000, BW_BLACK);
  // the wedge at the minute glows along its length; the hour's inner half too
  int min_wedge = (t->tm_min * 24 + 30) / 60 % 24;
  int day_min = t->tm_hour * 60 + t->tm_min;
  int hour_wedge = ((day_min % 720) * 24 + 360) / 720 % 24;
  int32_t half = TRIG_MAX_ANGLE / 24 * 30 / 100;
  static const int16_t RINGS[5] = { 340, 480, 620, 760, 900 };
  for (int i = 0; i < 24; i++) {
    int32_t angle = i * TRIG_MAX_ANGLE / 24;
    for (int r = 0; r < 4; r++) {
      bool hit = (i == min_wedge) || (i == hour_wedge && r < 2);
      ScreenVert p[4];
      eye_pt(angle - half, RINGS[r], &p[0]);
      eye_pt(angle - half, RINGS[r + 1], &p[1]);
      eye_pt(angle + half, RINGS[r + 1], &p[2]);
      eye_pt(angle + half, RINGS[r], &p[3]);
      uint8_t col = hit ? BW_WHITE : BW_BLACK;
      raster_tri_bw(&p[0], &p[1], &p[2], col);
      raster_tri_bw(&p[0], &p[2], &p[3], col);
    }
  }
}

// ---------------------------------------------------------------------------
// Draw

static struct tm s_now;
static char s_time_buf[8];
static GFont s_font;
static uint32_t s_sway_ms;

static void cache_rows(GBitmap *fb) {
  int h = gbitmap_get_bounds(fb).size.h;
  s_fb_h = h;
  s_fb_w = gbitmap_get_bounds(fb).size.w;
  for (int y = 0; y < h && y < MAX_ROWS; y++) {
    GBitmapDataRowInfo row = gbitmap_get_data_row_info(fb, y);
    s_row_data[y] = row.data;
    s_row_min[y] = row.min_x;
    s_row_max[y] = row.max_x;
  }
}

static void canvas_update(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  int W = bounds.size.w, H = bounds.size.h;

  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, bounds, 0, GCornerNone);

  if (s_hdr_ok) {
    // slow idle rotation
    int32_t yaw = (int32_t)((int64_t)s_sway_ms * TRIG_MAX_ANGLE / 9000);
    setup_camera(W, H, yaw);

    GBitmap *fb = graphics_capture_frame_buffer(ctx);
    if (fb) {
      cache_rows(fb);
      render_wireframe();
      render_eye_bw(&s_now);
      graphics_release_frame_buffer(ctx, fb);
    }
  }

  // the time under the eye
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, s_time_buf, s_font, GRect(W / 2 - 30, (H / 2 + H / 4), 60, 18),
                     GTextOverflowModeFill, GTextAlignmentCenter, NULL);
}

// ---------------------------------------------------------------------------

static Window *s_window;
static Layer *s_canvas;
static AppTimer *s_timer;

static void frame_cb(void *data) {
  s_timer = NULL;
  s_sway_ms += 33;
  layer_mark_dirty(s_canvas);
  s_timer = app_timer_register(33, frame_cb, NULL);
}

static void tick_handler(struct tm *tick_time, TimeUnits changed) {
  s_now = *tick_time;
  strftime(s_time_buf, sizeof(s_time_buf), clock_is_24h_style() ? "%H:%M" : "%I:%M", &s_now);
  layer_mark_dirty(s_canvas);
}

static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  s_canvas = layer_create(layer_get_bounds(root));
  layer_set_update_proc(s_canvas, canvas_update);
  layer_add_child(root, s_canvas);
}

static void window_unload(Window *window) { layer_destroy(s_canvas); }

static void init(void) {
  s_res = resource_get_handle(MODEL_RES);
  s_hdr_ok = resource_load_byte_range(s_res, 0, (uint8_t *)&s_hdr, BW_HEADER_SIZE) == BW_HEADER_SIZE
               && memcmp(s_hdr.magic, "TBW1", 4) == 0
               && s_hdr.nverts > 0 && s_hdr.ntris > 0 && s_hdr.vscale > 0;
  if (s_hdr_ok) {
    uint32_t body = (uint32_t)s_hdr.nverts * 6 + (uint32_t)s_hdr.ntris * 6;
    s_model = malloc(body);
    if (s_model && resource_load_byte_range(s_res, BW_HEADER_SIZE, s_model, body) == body) {
      s_verts = (const int16_t *)s_model;
      s_tris = (const uint16_t *)(s_model + (uint32_t)s_hdr.nverts * 6);
    } else {
      free(s_model); s_model = NULL; s_hdr_ok = false;
    }
  }

  s_font = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
  time_t t = time(NULL);
  s_now = *localtime(&t);
  strftime(s_time_buf, sizeof(s_time_buf), clock_is_24h_style() ? "%H:%M" : "%I:%M", &s_now);

  s_window = window_create();
  window_set_background_color(s_window, GColorBlack);
  window_set_window_handlers(s_window, (WindowHandlers) { .load = window_load, .unload = window_unload });
  window_stack_push(s_window, false);

  tick_timer_service_subscribe(MINUTE_UNIT, tick_handler);
  s_timer = app_timer_register(33, frame_cb, NULL);
}

static void deinit(void) {
  if (s_timer) app_timer_cancel(s_timer);
  tick_timer_service_unsubscribe();
  window_destroy(s_window);
  free(s_model);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
