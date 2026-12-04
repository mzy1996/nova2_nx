/* nova2_input.c -- controllers and the touch screen into the engine.
 *
 * The engine is a 2010 phone game with an on-screen HUD: its game actions are
 * HUD controls (Fire, iron sight, crouch, the weapon widget, the virtual
 * thumbstick) driven by touches, and the Java activity forwards every touch to
 * the engine as GLGame.nativeTouchPressed/Moved/Released(x, y, id). This
 * port calls those same natives, so the engine's own touch mapping and HUD
 * logic do all the work.
 *
 * The control positions come from the game's own HUD data
 * (data/menus/HUD1.array inside data_common.pak, decoded in
 * docs/analysis/nova2_data_report.md, section 3.4). That file lives in an
 * 854x480 design space, which the engine scales to the surface
 * (Application::InitAndroid stores screenWidth/854 as its layout scale), so
 * every coordinate here is design units and hx()/hy() put it on the screen.
 *
 * The pad is mapped onto that model:
 *   left stick  -> a synthetic finger on Thumbstick_move (145,360), travel 125
 *   right stick -> a synthetic finger dragged over Thumbstick_camera, which is
 *                  the whole screen
 *   buttons     -> held touches on Fire/iron_sight/crouch, taps on the weapon
 *                  widget (reload) and the grenade throw, a swipe on the
 *                  weapon widget to switch weapon
 *   touch panel -> passed straight through (menus, on-screen buttons)
 *
 * MIT.
 */
#include <math.h>
#include <string.h>
#include <switch.h>

#include <stdio.h>

#include "dcr_path.h"
#include "rt_pad.h"
#include "util.h"

#include "nova2_keys.h"
#include "nova2.h"

#define AK_BACK          4
#define AK_MENU          82
#define AK_DPAD_UP       19
#define AK_DPAD_DOWN     20
#define AK_DPAD_LEFT     21
#define AK_DPAD_RIGHT    22
#define AK_DPAD_CENTER   23
#define AK_BUTTON_START  108
#define AK_BUTTON_SELECT 109

#define DEADZONE 0.16f

/* ------------------------------------------------------------ HUD geometry
 * The design space of data/menus/HUD1.array (854x480) and the controls this
 * port drives, straight out of that file. */
#define NOVA2_HUD_W 854.0f
#define NOVA2_HUD_H 480.0f

static int s_w = 1280, s_h = 720;
static int hx_(float dx) {
  int v = (int)(dx * (float)s_w / NOVA2_HUD_W + 0.5f);
  return v < 0 ? 0 : (v >= s_w ? s_w - 1 : v);
}
static int hy_(float dy) {
  int v = (int)(dy * (float)s_h / NOVA2_HUD_H + 0.5f);
  return v < 0 ? 0 : (v >= s_h ? s_h - 1 : v);
}

typedef struct {
  float dx, dy; /* design space */
  const char *name;
} HudPoint;

/* Thumbstick_move: centre (145,360), visible ring radius 87.5, maximum
 * deflection (move_dead_zone) 125. */
#define STICK_DX 145.0f
#define STICK_DY 360.0f
#define STICK_TRAVEL 125.0f

/* The controller's buttons as fingers on the game's HUD, at the points this
 * port has always used (the engine's own HUD data, design units). The action
 * implementations follow the mcsandstorm_nx port (one finger per button, a
 * click where the game wants a tap); `buttons.txt` in the game folder can
 * remap any of them at run time: NAME x y (800x480, x < 0 turns it off). */
enum {
  PT_FIRE,
  PT_AIM,
  PT_CROUCH,
  PT_WEAPON,
  PT_GRENADE,
  PT_LOW,  /* A: melee (the HUD's low-middle prompt) */
  PT_MID,  /* X: contextual interaction (fallback if the icon is not found) */
  PT_PAUSE,
  PT_COUNT
};
static HudPoint s_pt[PT_COUNT] = {
    {725.0f, 352.0f, "Fire"},             /* ZR */
    {814.0f, 440.0f, "iron_sight"},       /* ZL */
    {40.0f, 440.0f, "crouch"},            /* B */
    {740.0f, 39.0f, "weapon_selector"},   /* Y: reload (swipe L: other weapon) */
    {795.0f, 135.0f, "grenade_selector"}, /* R */
    {427.0f, 397.0f, "MeleeBack"},        /* A: melee */
    {418.0f, 133.0f, "interact"},         /* X: interaction prompt */
    {40.0f, 40.0f, "PauseButton"},        /* PLUS */
};

/* The template written on the first start: the port's own defaults, in the
 * 854x480 design space, every line commented out until the player edits it.
 *
 * NOTE for N.O.V.A. 2: unlike the Modern Combat ports of this engine family,
 * this game's own on-screen layout has not been measured on hardware yet, so
 * the points below are placeholders carried over from the same engine's HUD
 * conventions. The touch screen passes straight through in handheld, so menus
 * and the on-screen buttons work there; docked, enable the lines you want and
 * correct `NAME x y` against what the game draws. */
static const char k_buttons_help[] =
    "# nova2_nx: the controller's buttons as fingers on the game's touch controls.\n"
    "# One line per button: NAME x y, in the 854x480 design space (0,0 is the\n"
    "# top-left corner); x = -1 turns that button off.\n"
    "# NAME: ZR ZL B A X R Y PLUS\n"
    "#\n"
    "# The defaults below are commented out: N.O.V.A. 2's own HUD has not been\n"
    "# measured, so they are placeholders. Uncomment and correct them, then\n"
    "# restart the game.\n"
    "#\n"
    "#ZR 725 352      # fire (hold)\n"
    "#ZL 814 440      # aim down the sights / iron sight (a tap)\n"
    "#B 40 440        # crouch (hold)\n"
    "#A 427 397       # melee\n"
    "#X 418 133       # context action (the interaction prompt)\n"
    "#R 795 135       # grenade\n"
    "#Y 740 39        # reload\n"
    "#PLUS 40 40      # pause (the HUD's own pause button)\n";

static void buttons_load(void) {
  static const char *const names[PT_COUNT] = {"ZR", "ZL", "B", "Y", "R", "A", "X", "PLUS"};
  char path[DCR_PATH_MAX];
  snprintf(path, sizeof path, "%s/buttons.txt", dcr_game_root());
  FILE *f = fopen(path, "r");
  if (!f) {
    f = fopen(path, "w");
    if (f) {
      fputs(k_buttons_help, f);
      fclose(f);
      debugPrintf("[input] buttons.txt written with the defaults (%s); edit it to remap\n", path);
    }
    return;
  }
  char line[200];
  int n = 0;
  while (fgets(line, sizeof line, f)) {
    char name[16];
    int x, y;
    const char *p = line;
    while (*p == ' ' || *p == '\t')
      p++;
    if (*p == '#' || *p == '\n' || !*p)
      continue;
    if (sscanf(p, "%15s %d %d", name, &x, &y) < 3)
      continue;
    for (char *c = name; *c; c++)
      *c = (char)((*c >= 'a' && *c <= 'z') ? *c - 32 : *c);
    for (int i = 0; i < PT_COUNT; i++)
      if (strcmp(name, names[i]) == 0) {
        s_pt[i].dx = x < 0 ? -1.0f : (float)x;
        s_pt[i].dy = (float)y;
        n++;
      }
  }
  fclose(f);
  if (n)
    debugPrintf("[input] buttons.txt: %d button(s) remapped\n", n);
}

/* The look area is the whole screen; the right stick's synthetic finger works
 * in this rectangle, away from the movement stick and the fire button. */
#define LOOK_X0 0.52f
#define LOOK_Y0 0.08f
#define LOOK_X1 0.98f
#define LOOK_Y1 0.94f
#define LOOK_START_X 620.0f /* design units */
#define LOOK_START_Y 240.0f

/* ---------------------------------------------------------------- engine */
static Nova2Engine *s_eng;
static int s_started;
static void buttons_load(void);

/* ---------------------------------------------------------------- keys */
static KeyRefs s_keys;
static int g_key_logged;

static void key_send(int code, int down) {
  if (!s_eng)
    return;
  void (*fn)(void *, void *, int) = down ? s_eng->key_down : s_eng->key_up;
  if (!fn || !s_eng->env || !s_eng->cls)
    return;
  if (g_key_logged < 12) {
    g_key_logged++;
    debugPrintf("[input] key %d %s\n", code, down ? "down" : "up");
  }
  fn(s_eng->env, s_eng->cls, code);
}

static void key_hold(int code, int on) {
  switch (key_ref_update(&s_keys, code, on)) {
  case KEY_ACT_DOWN: key_send(code, 1); break;
  case KEY_ACT_UP: key_send(code, 0); break;
  default: break;
  }
}


/* --------------------------------------------------- engine touch state
 * notifyTouchPress (libnova2.so+0x228f58) is short and says everything:
 *
 *   if (g_TouchScreen == 0) return;                  <-- touches dropped here
 *   f = GetDeviceScaleFactor();                       (m_scaleFactor)
 *   TouchScreenBase::AddTouchEvent(x / f, y / f, id, 0);
 *
 * So the engine gates every touch on one global and scales the coordinates
 * itself. Both are read here so the log can say which one is wrong instead of
 * guessing: g_TouchScreen at +0x72b6e0, m_scaleFactor at +0x722b5c. */
#define ENG_TOUCHSCREEN 0x72b6e0u
#define ENG_SCALEFACTOR 0x722b5cu
static int s_touch_state_logged;


/* ------------------------------------------------ the touch screen's rect
 * TouchScreenBase stores its area as four s16 at +8, +10, +12 and +14 (left,
 * top, right, bottom) -- setRect() writes exactly those four halfwords. The
 * engine leaves it at a SQUARE default here (854x854 on a 854x480 screen,
 * measured), and IsTouchInside then accepts y values up to 854 while the UI is
 * drawn across 480: every touch lands at the wrong height.
 *
 * setRect is exported, so the port calls it with the real screen rectangle
 * instead of guessing at the mapping. */
typedef void (*touch_set_rect_fn)(void *self, const int16_t *rect);
static int s_rect_fixed;

static void fix_touch_rect(void) {
  if (s_rect_fixed)
    return;
  const uintptr_t base = (uintptr_t)g_nova2_mod.load_virtbase;
  if (!base)
    return;
  const uint32_t ts = *(const uint32_t *)(base + ENG_TOUCHSCREEN);
  /* The object is on the heap, and this platform's heap sits ABOVE 0x80000000
   * (measured: 0xb2bb10a0), so an upper bound of 0x80000000 rejected the one
   * pointer that was valid and setRect never ran. Only shape can be checked. */
  if (ts < 0x1000u || ts >= 0xFFFF0000u || (ts & 3u))
    return;
  touch_set_rect_fn set = (touch_set_rect_fn)so_try_find_addr_rx(
      &g_nova2_mod, "_ZN15TouchScreenBase7setRectERKN6glitch4core4rectIsEE");
  if (!set)
    return;
  s_rect_fixed = 1;
  const int16_t *r = (const int16_t *)(uintptr_t)ts;
  debugPrintf("[input] touch rect was (%d, %d)..(%d, %d)\n", r[4], r[5], r[6], r[7]);
  const int16_t want[4] = {0, 0, (int16_t)g_nova2_screen_w, (int16_t)g_nova2_screen_h};
  set((void *)(uintptr_t)ts, want);
  debugPrintf("[input] touch rect set to (%d, %d)..(%d, %d)\n", want[0], want[1], want[2], want[3]);
}

static void log_engine_touch_state(void) {
  if (s_touch_state_logged > 3)
    return;
  const uintptr_t base = (uintptr_t)g_nova2_mod.load_virtbase;
  if (!base)
    return;
  fix_touch_rect();
  const uint32_t ts = *(const uint32_t *)(base + ENG_TOUCHSCREEN);
  const float sf = *(const float *)(base + ENG_SCALEFACTOR);
  s_touch_state_logged++;
  debugPrintf("[input] engine: g_TouchScreen=0x%08x m_scaleFactor=%.4f%s\n", ts, (double)sf,
              ts ? "" : "   <-- touches are DROPPED (the gate is NULL)");
}


/* The engine divides every touch coordinate by m_scaleFactor before it hit
 * tests (notifyTouchPress: TouchScreenBase::AddTouchEvent(x / f, y / f, ...)),
 * and f is picked with the device profile. It read 1.0 while the engine was
 * stuck on the LOCALHOST fallback; with the MOTOROLA profile in place it can be
 * anything (854/1280 = 0.667 if it tracks the surface). Sending x*f makes the
 * engine's own division land exactly on the coordinate the port meant, whatever
 * f turns out to be, so the mapping cannot drift again. */
static float engine_touch_scale(void) {
  const uintptr_t base = (uintptr_t)g_nova2_mod.load_virtbase;
  if (!base)
    return 1.0f;
  const float f = *(const float *)(base + ENG_SCALEFACTOR);
  if (!(f > 0.05f) || f > 10.0f)
    return 1.0f;
  return f;
}


/* The space the coordinates are sent in. screen: the panel's own pixels, which
 * the engine's touch rectangle is measured in (and which the engine receives
 * unchanged -- measured). ortho: the size of the 2D pass's projection, which is
 * where the UI is laid out and may be where it is hit-tested. */
extern void nova2_gl_ortho(float *w, float *h);
extern void nova2_gl_frame_rect(int *x, int *y, int *w, int *h);

static void touch_space(int *x, int *y) {
  if (g_nova2_cfg.touch_space != 1)
    return;
  float ow = 0, oh = 0;
  nova2_gl_ortho(&ow, &oh);
  int ww = 0, wh = 0;
  nova2_gl_size(&ww, &wh);
  if (ow > 1.0f && oh > 1.0f && ww > 0 && wh > 0) {
    *x = (int)((float)*x * ow / (float)ww);
    *y = (int)((float)*y * oh / (float)wh);
  }
}

/* ---------------------------------------------------------------- touch */
static int g_touch_logged;
static int s_sent_x, s_sent_y;

static void touch_send(int id, int x, int y, int type) {
  if (!s_eng || !s_eng->env || !s_eng->cls)
    return;
  void (*fn)(void *, void *, int, int, int) = type == 0   ? s_eng->touch_press
                                              : type == 3 ? s_eng->touch_release
                                                          : s_eng->touch_move;
  if (!fn)
    return;
  /* pre-multiply by the engine's own scale, so its division undoes it */
  const float fs = engine_touch_scale();
  if (fs != 1.0f) {
    x = (int)((float)x * fs);
    y = (int)((float)y * fs);
  }
  touch_space(&x, &y);
  s_sent_x = x;
  s_sent_y = y;
  if (g_touch_logged < 80) {
    g_touch_logged++;
    log_engine_touch_state();
    debugPrintf("[input] touch id %d at %d,%d type %d (engine space %dx%d)\n", id, x, y, type,
                s_w, s_h);
  }
  fn(s_eng->env, s_eng->cls, x, y, id);
}

/* -------------------------------------------------------------- gestures
 * A gesture is a finger that goes down at one point, moves to another over a
 * few frames and lifts: a tap is the degenerate case (same point). */
typedef struct {
  int active, id;
  float x0, y0, x1, y1;
  int frames, frame;
} Gesture;

#define NGESTURES 8
static Gesture s_gest[NGESTURES];

static void gesture_start(int slot, int id, float dx0, float dy0, float dx1, float dy1,
                          int frames) {
  Gesture *g = &s_gest[slot % NGESTURES];
  g->active = 1;
  g->id = id;
  g->x0 = dx0;
  g->y0 = dy0;
  g->x1 = dx1;
  g->y1 = dy1;
  g->frames = frames < 1 ? 1 : frames;
  g->frame = 0;
}

static void gesture_tap(int slot, int id, const HudPoint *p, int frames) {
  gesture_start(slot, id, p->dx, p->dy, p->dx, p->dy, frames);
}

static void gestures_tick(void) {
  for (int i = 0; i < NGESTURES; i++) {
    Gesture *g = &s_gest[i];
    if (!g->active)
      continue;
    const float t = (float)g->frame / (float)g->frames;
    const int x = hx_(g->x0 + (g->x1 - g->x0) * t);
    const int y = hy_(g->y0 + (g->y1 - g->y0) * t);
    if (g->frame == 0)
      touch_send(g->id, x, y, 0);
    else if (g->frame < g->frames)
      touch_send(g->id, x, y, 6);
    else {
      touch_send(g->id, x, y, 3);
      g->active = 0;
      continue;
    }
    g->frame++;
  }
}

/* ------------------------------------------------------ held HUD controls */
typedef struct {
  int down;
  int id;
  const HudPoint *p;
} Held;

static void held_set(Held *h, int down) {
  if (down == h->down)
    return;
  h->down = down;
  touch_send(h->id, hx_(h->p->dx), hy_(h->p->dy), down ? 0 : 3);
}

/* ---------------------------------------------------------------- sticks */
#define STICK_ID 2
static int vs_active, vs_idle;
static float vs_x, vs_y;

static void virtual_stick(float lx, float ly) {
  const float cx = (float)hx_(STICK_DX), cy = (float)hy_(STICK_DY);
  const float rx = STICK_TRAVEL * (float)s_w / NOVA2_HUD_W;
  const float ry = STICK_TRAVEL * (float)s_h / NOVA2_HUD_H;
  if (lx * lx + ly * ly > 0.04f) {
    vs_idle = 0;
    if (!vs_active) {
      vs_x = cx;
      vs_y = cy;
      touch_send(STICK_ID, (int)vs_x, (int)vs_y, 0);
      vs_active = 1;
    }
    vs_x = cx + lx * rx;
    vs_y = cy - ly * ry;
    touch_send(STICK_ID, (int)vs_x, (int)vs_y, 6);
    return;
  }
  /* Lifting waits a few frames: a release followed at once by a press at the
   * same point is ignored by the engine, which made the stick work only for a
   * moment. */
  if (vs_active && ++vs_idle >= 6) {
    touch_send(STICK_ID, (int)vs_x, (int)vs_y, 3);
    vs_active = 0;
  }
}

#define LOOK_ID 1
static int look_active, look_idle;
static float look_x, look_y;

static void look_touch(float rx, float ry) {
  const float x0 = LOOK_X0 * (float)s_w, x1 = LOOK_X1 * (float)s_w;
  const float y0 = LOOK_Y0 * (float)s_h, y1 = LOOK_Y1 * (float)s_h;
  const float start_x = (float)hx_(LOOK_START_X), start_y = (float)hy_(LOOK_START_Y);

  float sp = g_nova2_cfg.look_speed > 0.0f ? g_nova2_cfg.look_speed : 1.0f;
  /* 7 px per unit horizontally, 6 vertically, in 960x544 space (the Vita
   * port's tuning), scaled to this surface. */
  float dx = rx * 7.0f * sp * ((float)s_w / 960.0f);
  float dy = (g_nova2_cfg.invert_y ? -ry : ry) * 6.0f * sp * ((float)s_h / 544.0f);

  if (dx == 0.0f && dy == 0.0f) {
    if (look_active && ++look_idle >= 3) {
      touch_send(LOOK_ID, (int)look_x, (int)look_y, 3);
      look_active = 0;
      look_idle = 0;
    }
    return;
  }
  look_idle = 0;
  if (!look_active) {
    look_x = start_x;
    look_y = start_y;
    touch_send(LOOK_ID, (int)look_x, (int)look_y, 0);
    look_active = 1;
  }
  look_x += dx;
  look_y += dy;
  if (look_x < x0 || look_x > x1 || look_y < y0 || look_y > y1) {
    touch_send(LOOK_ID, (int)look_x, (int)look_y, 3);
    look_x = start_x;
    look_y = start_y;
    touch_send(LOOK_ID, (int)look_x, (int)look_y, 0);
    return;
  }
  touch_send(LOOK_ID, (int)look_x, (int)look_y, 6);
}

/* ---------------------------------------------------------- touch panel */
static int s_panel_down, s_panel_last_x, s_panel_last_y;

static void touch_panel(void) {
  HidTouchScreenState st;
  memset(&st, 0, sizeof st);
  size_t got = hidGetTouchScreenStates(&st, 1); /* the count, not a Result */
  if (got == 0 || !g_nova2_cfg.touch)
    st.count = 0;
  if (st.count > 0) {
    static int seen;
    if (!seen++)
      debugPrintf("[input] panel touch seen (%d contact(s))\n", (int)st.count);
    /* Where the engine hit-tests is not where it lays the 2D out. At the
     * window's own size (1280x720) the panel coordinates went in untouched and
     * every tap landed correctly; at a smaller surface the same code scaled
     * them and every tap was off, even though the touch rectangle, the
     * projection and m_scaleFactor all agreed on the smaller size. So the hit
     * rectangles live in SCREEN space and the coordinates must not be scaled.
     *
     * input.touch_native = true (default) passes the panel pixels through;
     * false scales them into the engine's surface size, which is what an
     * engine that hit-tested in layout space would want. */
    int x, y;
    if (g_nova2_cfg.touch_native) {
      x = (int)st.touches[0].x;
      y = (int)st.touches[0].y;
    } else {
      /* The frame may not cover the whole window (display.zoom / offset), so
       * undo that first: a tap is turned into a fraction of the FRAME and then
       * into the engine's own coordinates. Without this, zooming the picture
       * silently moves every button away from where it is drawn. */
      int fx = 0, fy = 0, fw = 0, fh = 0;
      nova2_gl_frame_rect(&fx, &fy, &fw, &fh);
      const int px = (int)st.touches[0].x, py = (int)st.touches[0].y;
      if (fw > 0 && fh > 0) {
        x = (px - fx) * s_w / fw;
        y = (py - fy) * s_h / fh;
      } else {
        x = px * s_w / 1280;
        y = py * s_h / 720;
      }
    }
    /* Calibration, applied last: the two spaces are close but not identical
     * (the UI is drawn through a viewport the port rewrote, and the engine
     * hit-tests in its own), so whatever is left over is a small linear
     * correction. Defaults are identity and can be tuned from config.ini
     * without rebuilding. */
    x = (int)((float)x * g_nova2_cfg.touch_x_scale + g_nova2_cfg.touch_x_offset);
    y = (int)((float)y * g_nova2_cfg.touch_y_scale + g_nova2_cfg.touch_y_offset);
    s_panel_last_x = x;
    s_panel_last_y = y;
    touch_send(0, x, y, s_panel_down ? 6 : 0);
    s_panel_down = 1;
  } else if (s_panel_down) {
    /* The lift goes where the finger was: the engine resolves a tap on the
     * release. */
    touch_send(0, s_panel_last_x, s_panel_last_y, 3);
    s_panel_down = 0;
  }
}

/* -------------------------------------------------------------- buttons */
static PadState s_pad;
static int pt_on(int i) { return s_pt[i].dx >= 0.0f; }

static Held s_fire = {0, 11, &s_pt[PT_FIRE]};
static Held s_aim = {0, 12, &s_pt[PT_AIM]};
static Held s_crouch = {0, 13, &s_pt[PT_CROUCH]};

/* The weapon widget: a tap reloads, a horizontal swipe switches weapon. */
#define WEAPON_SWIPE 90.0f

void nova2_input_init(void) {
  buttons_load();
  /* (The engine's touchBegan/touchMoved/touchEnded were briefly wrapped here to
   * see which space the engine hit-tests in. They answered it -- the engine
   * received exactly the coordinates the port sent -- and the wrapper also
   * hung the game: hook_arm had replaced the entry point, so calling the saved
   * pointer re-entered the wrapper and recursed until the stack ran out. The
   * answer is kept, the hooks are gone.) */
  Result rc = rt_pad_setup(8, 1);
  debugPrintf("[input] rt_pad_setup -> 0x%lx\n", (unsigned long)rc);
  u64 mask = BITL(HidNpadIdType_Handheld);
  for (int i = 0; i < 8; i++)
    mask |= BITL((u32)i);
  padInitializeWithMask(&s_pad, mask);
  hidInitializeTouchScreen();
  s_started = 1;
  debugPrintf("[input] HUD 854x480: stick (%.0f,%.0f) r%.0f, fire (%.0f,%.0f), "
              "aim (%.0f,%.0f), crouch (%.0f,%.0f)\n",
              (double)STICK_DX, (double)STICK_DY, (double)STICK_TRAVEL, (double)s_pt[PT_FIRE].dx, (double)s_pt[PT_FIRE].dy, (double)s_pt[PT_AIM].dx,
              (double)s_pt[PT_AIM].dy, (double)s_pt[PT_CROUCH].dx, (double)s_pt[PT_CROUCH].dy);
}

void nova2_input_poll(Nova2Engine *eng) {
  if (!s_started)
    return;
  s_eng = eng;
  s_w = g_nova2_screen_w;
  s_h = g_nova2_screen_h;

  padUpdate(&s_pad);
  float sticks[4] = {0, 0, 0, 0};
  u64 held = rt_pad_read(&s_pad, sticks);
  static u64 prev;

  {
    static int first;
    if (!first && (held || fabsf(sticks[0]) > 0.3f || fabsf(sticks[1]) > 0.3f ||
                   fabsf(sticks[2]) > 0.3f || fabsf(sticks[3]) > 0.3f)) {
      first = 1;
      debugPrintf("[input] first pad input: buttons 0x%llx sticks %.2f %.2f %.2f %.2f (%s)\n",
                  (unsigned long long)held, (double)sticks[0], (double)sticks[1],
                  (double)sticks[2], (double)sticks[3],
                  rt_pad_style_name(padGetStyleSet(&s_pad)));
    }
  }

  /* ZR fires, ZL aims down the sights (a click, the HUD button toggles),
   * B crouches, A melees, X interacts with what the prompt points at, R
   * throws a grenade, Y reloads, L switches weapon, PLUS pauses. */
  if (pt_on(PT_FIRE)) held_set(&s_fire, (held & HidNpadButton_ZR) != 0);
  if (pt_on(PT_CROUCH)) held_set(&s_crouch, (held & HidNpadButton_B) != 0);
  if (!(prev & HidNpadButton_ZL) && (held & HidNpadButton_ZL)) {
    if (pt_on(PT_AIM)) gesture_tap(6, 27, &s_pt[PT_AIM], 4);
  }
  if (!(prev & HidNpadButton_Y) && (held & HidNpadButton_Y))
    if (pt_on(PT_WEAPON)) gesture_tap(0, 21, &s_pt[PT_WEAPON], 3); /* reload */
  if (!(prev & HidNpadButton_R) && (held & HidNpadButton_R))
    if (pt_on(PT_GRENADE)) gesture_tap(1, 23, &s_pt[PT_GRENADE], 3); /* grenade */
  if (!(prev & HidNpadButton_A) && (held & HidNpadButton_A))
    if (pt_on(PT_LOW)) gesture_tap(4, 25, &s_pt[PT_LOW], 4); /* melee */
  if (!(prev & HidNpadButton_X) && (held & HidNpadButton_X)) {
    /* The interaction prompt moves with the object it belongs to: ask the GL
     * layer where its orange icon is in the last frame, else use the spot it
     * was last seen at. */
    int ix = (int)s_pt[PT_MID].dx, iy = (int)s_pt[PT_MID].dy;
    if (nova2_gl_find_orange(&ix, &iy) != 0)
      ix = (int)s_pt[PT_MID].dx, iy = (int)s_pt[PT_MID].dy;
    const HudPoint pt = {(float)ix, (float)iy, "interact"};
    if (pt_on(PT_MID)) gesture_tap(5, 26, &pt, 4);
  }
  if (!(prev & HidNpadButton_L) && (held & HidNpadButton_L))
    if (pt_on(PT_WEAPON)) gesture_start(2, 22, s_pt[PT_WEAPON].dx, s_pt[PT_WEAPON].dy,
                  s_pt[PT_WEAPON].dx + WEAPON_SWIPE, s_pt[PT_WEAPON].dy, 6);
  if (!(prev & HidNpadButton_Plus) && (held & HidNpadButton_Plus))
    if (pt_on(PT_PAUSE)) gesture_tap(3, 24, &s_pt[PT_PAUSE], 4); /* the HUD's own pause button */

  /* Android key codes for the two keys the engine itself handles. */
  static const struct {
    u64 button;
    int code;
  } keys[] = {{HidNpadButton_Plus, AK_BACK},
              {HidNpadButton_Minus, AK_MENU},
              {HidNpadButton_Up, AK_DPAD_UP},
              {HidNpadButton_Down, AK_DPAD_DOWN},
              {HidNpadButton_Left, AK_DPAD_LEFT},
              {HidNpadButton_Right, AK_DPAD_RIGHT}};
  for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; i++)
    if ((prev & keys[i].button) != (held & keys[i].button))
      key_hold(keys[i].code, (held & keys[i].button) != 0);

  prev = held;

  /* Sticks: radial deadzone, then the two synthetic fingers. */
  for (int i = 0; i < 4; i += 2) {
    float *x = &sticks[i], *y = &sticks[i + 1];
    float mag = sqrtf(*x * *x + *y * *y);
    if (mag < DEADZONE) {
      *x = *y = 0.0f;
    } else {
      float k = (mag > 1.0f ? 1.0f : (mag - DEADZONE) / (1.0f - DEADZONE)) / mag;
      *x *= k;
      *y *= k;
    }
  }
  gestures_tick();
  virtual_stick(sticks[0], sticks[1]);
  look_touch(sticks[2], sticks[3]);

  touch_panel();

  /* R + L + Minus: save the next frame as capture-NNN.bmp. */
  static int combo;
  const u64 capture_combo = HidNpadButton_R | HidNpadButton_L | HidNpadButton_Minus;
  int now = (held & capture_combo) == capture_combo;
  if (now && !combo)
    nova2_gl_capture();
  combo = now;
}
