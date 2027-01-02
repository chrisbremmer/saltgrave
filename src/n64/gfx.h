// Rendering core: display setup, the fixed isometric camera, per-frame draw
// lists and the pass order that turns them into a picture.
//
// Game code never talks to Tiny3D directly. It describes a frame as "draw this
// mesh with this transform and tint in this pass", plus a few point lights,
// and gfx_render_world() does the rest.
#ifndef GFX_H
#define GFX_H

#include <libdragon.h>
#include <t3d/t3d.h>
#include "meshes.h"
#include "game/g_base.h"

#define FB_COUNT 3
#define SCREEN_W 320
#define SCREEN_H 240
#define WORLD_SCALE 16.0f          // Tiny3D units per metre

// ---- Small affine transform kit (metres, Y up) -----------------------------

typedef struct { float x, y, z; } V3;
typedef struct { V3 x, y, z, t; } Xf;   // basis vectors + translation

static inline V3 v3(float x, float y, float z) { return (V3){x, y, z}; }
Xf xf_identity(void);
Xf xf_translate(float x, float y, float z);
Xf xf_scale(float sx, float sy, float sz);
Xf xf_rot_x(float a);
Xf xf_rot_y(float a);
Xf xf_rot_z(float a);
Xf xf_mul(Xf a, Xf b);                  // apply b, then a
V3 xf_point(const Xf *m, V3 p);

// ---- Draw lists -------------------------------------------------------------

typedef enum {
  PASS_DECAL = 0,   // flat, blended shapes on the floor (shadows, telegraphs)
  PASS_LIT,         // characters and props, lit, tinted toward `tint` by its alpha
  PASS_GLOW,        // unlit opaque meshes (flames, projectiles)
  PASS_ALPHA,       // unlit blended meshes (slashes, beams)
  PASS_COUNT
} DrawPass;

void gfx_init(void);

// Start collecting a frame.
void gfx_begin(void);
void gfx_draw(DrawPass pass, int mesh, const Xf *xf, color_t tint);
// Add a point light (metres). The first light added should be the hero's.
void gfx_light(V3 pos, color_t color, float radius);

// Aim the camera at a point on the floor. `zoom` < 1 moves the camera closer.
void gfx_camera(V3 target, float zoom);
// Project a world position to screen pixels. False if behind the camera.
bool gfx_project(V3 world, float *sx, float *sy);

// Render everything collected since gfx_begin(): attaches the framebuffer,
// draws the level through `draw_level`, then each pass. Leaves the RDP ready
// for 2D drawing; finish with gfx_end().
//
// Everything drawn between a render call and gfx_overlay_end() is recorded and
// submitted in one piece, so it must be drawing only: no rspq_wait() and no
// mixer or other RSP work in that span.
void gfx_render_world(void (*draw_level)(void));
// For screens with no 3D scene: attach and clear only.
void gfx_render_blank(color_t color);
void gfx_overlay_end(void);
void gfx_end(void);
#if SHOTS
// Like gfx_end(), but first takes windows out of the finished frame, in order.
// Each is written to the debug log as base64 text between "SHOT begin <name>"
// and "SHOT end" lines, or kept in `hold` to be written on a later frame.
typedef struct {
  const char *name;
  int x0, y0, w, h;          // w = 0: the whole frame; outside the screen is a flat colour
  uint16_t *hold;            // if set, copy the window here and write nothing
  const uint16_t *from;      // if set, write these w x h pixels instead of the frame
} GfxShot;
void gfx_end_capture(const GfxShot *shots, int count);
#endif

int gfx_draw_count(void);
uint64_t gfx_fb_wait_ticks(void);   // time the last frame waited for a free framebuffer     // meshes submitted last frame
int gfx_tri_count(void);      // triangles submitted last frame (before culling)
void gfx_add_tris(int n);
// Whose triangles they are, for the self-played run's log. Whatever is queued
// after gfx_tri_kind(k) counts as k; the level is tagged by the renderer.
typedef enum { TRI_LEVEL, TRI_SCENERY, TRI_FOES, TRI_MISSILES, TRI_HERO, TRI_FX, TRI_KINDS } TriKind;
void gfx_tri_kind(TriKind k);
int gfx_tri_count_of(TriKind k);   // last frame's share of gfx_tri_count()
// Can anything within `radius` metres of a point be in the camera's view?
// Valid once gfx_camera has been called for the frame.
bool gfx_sphere_visible(V3 centre, float radius);
// Is a box (vertex units, as the level is built) inside the camera's view?
// Valid while a world is being rendered.
bool gfx_box_visible(const int16_t lo[3], const int16_t hi[3]);
// The RDP's own counters over the last frame period, in 62.5 MHz ticks. clock
// runs always, so it is only that period. buf_busy counts while commands wait
// in the RDP's FIFO and is the load indicator. pipe_busy counts from the first
// command to the full sync, idle gaps included. tmem_busy counts texture loads.
// All zero under RSPQ_PROFILE (the profiler owns them) and in ares but clock.
typedef struct { uint32_t clock, buf_busy, pipe_busy, tmem_busy; } GfxRdp;
GfxRdp gfx_rdp_counters(void);
int gfx_text_count(void);     // 2D text and rectangle calls last frame,
int gfx_rect_count(void);     // not counting direct rdpq drawing

// ---- 2D helpers --------------------------------------------------------------

enum { FONT_SMALL = 1, FONT_BIG = 2, FONT_TITLE = 3 };
enum {
  ST_WHITE = 0, ST_GREY, ST_GOLD, ST_RED, ST_EMBER, ST_MAGIC, ST_RARE,
  ST_LEGEND, ST_GREEN, ST_TEAL, ST_DIM, ST_COUNT
};
enum { AL_LEFT = 0, AL_CENTER, AL_RIGHT };

// Text with its top-left (or top-centre / top-right) corner at x, y.
void gfx_text(int font, int style, int align, float x, float y, const char *fmt, ...)
  __attribute__((format(printf, 6, 7)));
// Word-wrapped paragraph in a box `width` wide. Returns the number of lines.
int gfx_text_box(int font, int style, float x, float y, int width, const char *text);
#if VALIDATE
// Marks, in the debug log, stretches of the 2D overlay the SDK's RDP validator reads twice.
void gfx_validate_watch(void);
#endif
int gfx_font_height(int font);

void gfx_rect(float x0, float y0, float x1, float y1, color_t c);   // blended
void gfx_frame_rect(float x0, float y0, float x1, float y1, color_t c);
void gfx_sprite(sprite_t *s, float x, float y, color_t tint);
color_t gfx_style_color(int style);

#endif
