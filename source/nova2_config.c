/* nova2_config.c -- config.ini for N.O.V.A. 2 HD (the runtime's INI engine,
 * rt_cfg.c, reads and writes it; this is the table). MIT. */
#include "rt_cfg.h"
#include "util.h"

#include "nova2.h"

int g_nova2_hud_w, g_nova2_hud_h; /* what getWidth/getHeight answer: the surface */
Nova2Config g_nova2_cfg = {.fps60 = 1, .look_speed = 1.0f, .invert_y = 0, .touch = 1,
                           .upscale = 0, .render_size = 0, .present = 0, .viewport_fix = 1, .fbo_present = 0, .no_scissor = 0, .zoom = 1.0f, .offset_x = 0, .offset_y = 0, .touch_native = 0, .stretch_ui = 1, .touch_space = 0, .touch_x_scale = 1.0f, .touch_y_scale = 1.0f, .touch_x_offset = 0.0f,
 .touch_y_offset = 0.0f, .language = 0};
/* mirrors of the presentation settings, for nova2_present.c */
float g_nova2_cfg_zoom = 1.0f;
int g_nova2_cfg_offset_x, g_nova2_cfg_offset_y;
static int g_boost = 1;
static int g_fps_choice = 0; /* index into "60,30" */

static const CfgOpt k_opts[] = {
    CFG_ROW_RESOLUTION("auto",
                       "Window size: auto (1080 if docked when the game starts, 720 in\n"
                       "# handheld), 1080 or 720. This is the EGL window; the engine is told\n"
                       "# the size below unless [display] render_size pins its own."),
    {"display", "frame_rate", "60",
     "60 or 30 frames a second. The engine was written for 30 on a 2010 phone;\n"
     "# 60 makes the camera smooth on the console.",
     CFG_CHOICE, "60,30", &g_fps_choice, 0, 0, 0, 0},
    {"controls", "look_speed", "1.0",
     "Right stick look speed (0.3 - 3.0).",
     CFG_FLOAT, NULL, &g_nova2_cfg.look_speed, 0.3f, 3.0f, 0, 0},
    {"controls", "invert_y", "false",
     "Invert the right stick's up/down.",
     CFG_BOOL, NULL, &g_nova2_cfg.invert_y, 0, 0, 0, 0},
    {"controls", "touch_screen", "true",
     "The touch screen works in handheld (the game's on-screen buttons, menus).",
     CFG_BOOL, NULL, &g_nova2_cfg.touch, 0, 0, 0, 0},
    /* The engine's own language table (GLGame.<clinit>: index 0..8) is
     * default, English, French, German, Spanish, Italian, Japanese, Portuguese,
     * Chinese, and its data carries font_chinese_* and font_korean_* sprites,
     * so Chinese is a real choice for N.O.V.A. 2 -- unlike the Modern Combat
     * ports of the same engine. The index handed to
     * GameRenderer.nativeInit() is this row's + 1. */
    {"display", "language", "en",
     "Starting language: en, fr, de, es, it, jp, pt or zh. The game's own\n"
     "# settings menu can still change it at run time.",
     CFG_CHOICE, "en,fr,de,es,it,jp,pt,zh", &g_nova2_cfg.language, 0, 0, 0, 0},
    /* The engine asks the Java side for the display size and lays everything
     * out in it: the HUD, the touch areas the port synthesises, the menus.
     * "auto" hands it the window, which is what a phone would have done with
     * its own panel; the fixed sizes are the phone resolutions the engine has
     * its own layout tweaks for (Motorola 854x480, Samsung/LG/HTC/Huawei
     * 800x480, Sharp 960x640) and exist to match a data set authored for one. */
    {"display", "render_size", "1280x720",
     "The surface the engine lays its 2D out for. 960x640 is the size it\n"
     "# actually projects into (measured), so with this the layout, the touch\n"
     "# rectangle and the projection are the same space and the GPU scales it\n"
     "# to the window. 1280x720 and 854x480 are the other two it has run at.",
     CFG_CHOICE, "1280x720,854x480,960x540,920x518,890x501,960x640,1708x960,1920x1080,1024x768", &g_nova2_cfg.render_size, 0, 0, 0, 0},
    {"display", "stretch_ui", "true",
     "Stretch the engine's 2D pass to the whole window. The engine projects the\n"
     "# menu into its own ortho size (960x640 on a 1280x720 surface) and covers\n"
     "# only that part of the window; without this the UI sits small in a corner.",
     CFG_BOOL, NULL, &g_nova2_cfg.stretch_ui, 0, 0, 0, 0},
    {"input", "touch_native", "true",
     "Pass the touch panel's own pixels to the engine instead of scaling them\n"
     "# into display.render_size. The engine hit-tests in screen space, so this\n"
     "# is what makes taps land where the UI is drawn.",
     CFG_BOOL, NULL, &g_nova2_cfg.touch_native, 0, 0, 0, 0},
    {"display", "present", "fill",
     "How the engine's 960x640 frame reaches the 1280x720 window.\n"
     "# fill: stretched to the whole window, which is 18.5% wider than the\n"
     "# frame, so circles are slightly oval. fit: scaled up as far as it goes\n"
     "# without changing the shape (1.125x -> 1080x720) and centred, leaving a\n"
     "# 100 px bar on each side and no distortion at all.",
     CFG_CHOICE, "fill,fit", &g_nova2_cfg.present, 0, 0, 0, 0},
    {"display", "zoom", "1.0",
     "Enlarge the presented frame about its centre, 1.0 - 1.5. The engine keeps\n"
     "# running at display.render_size (where its layout is correct) and the menus\n"
     "# get bigger; the outer edge of the picture is cropped by the same amount.",
     CFG_FLOAT, NULL, &g_nova2_cfg.zoom, 0, 0, 0, 0},
    {"display", "offset_x", "0",
     "Shift the presented frame horizontally, in window pixels (positive = right).",
     CFG_INT, NULL, &g_nova2_cfg.offset_x, 0, 0, 0, 0},
    {"display", "offset_y", "0",
     "Shift the presented frame vertically, in window pixels (positive = down).",
     CFG_INT, NULL, &g_nova2_cfg.offset_y, 0, 0, 0, 0},
    {"display", "no_scissor", "false",
     "Ignore the engine's glScissor rectangles. Experiment: the engine clips its\n"
     "# 2D layer to a rectangle computed for its own screen size, and the port\n"
     "# rewrites the viewport underneath it.",
     CFG_BOOL, NULL, &g_nova2_cfg.no_scissor, 0, 0, 0, 0},
    {"display", "fbo_present", "false",
     "Render the whole game into an offscreen framebuffer and put that on the\n"
     "# screen as one quad (the PS Vita port's arrangement). Off for now: the\n"
     "# framebuffer this driver reports never comes back complete.",
     CFG_BOOL, NULL, &g_nova2_cfg.fbo_present, 0, 0, 0, 0},
    {"display", "viewport_fix", "true",
     "Rewrite the engine's own glViewport to the window, so its 960x640 frame\n"
     "# reaches 1280x720. Turn this OFF to isolate a drawing artefact: with it off\n"
     "# the engine draws exactly where it asks, which is smaller but untouched.",
     CFG_BOOL, NULL, &g_nova2_cfg.viewport_fix, 0, 0, 0, 0},
    {"display", "upscale", "false",
     "When render_size is not auto: render at that size and scale the frame up to\n"
     "# the window instead of letting the GPU stretch the viewport. Off is faster\n"
     "# and is what the engine expects (it sets its own glViewport).",
     CFG_BOOL, NULL, &g_nova2_cfg.upscale, 0, 0, 0, 0},
    {"input", "touch_x_scale", "1.0",
     "Touch calibration applied after the surface mapping: x' = x*scale + offset.\n"
     "# Identity by default. Change one at a time and see which way the taps move.",
     CFG_FLOAT, NULL, &g_nova2_cfg.touch_x_scale, 0, 0, 0, 0},
    {"input", "touch_y_scale", "1.0",
     "Touch calibration on y: y' = y*scale + offset.",
     CFG_FLOAT, NULL, &g_nova2_cfg.touch_y_scale, 0, 0, 0, 0},
    {"input", "touch_x_offset", "0.0",
     "Touch calibration offset on x: x' = x*scale + offset.",
     CFG_FLOAT, NULL, &g_nova2_cfg.touch_x_offset, 0, 0, 0, 0},
    {"input", "touch_y_offset", "0.0",
     "Touch calibration offset on y: y' = y*scale + offset.",
     CFG_FLOAT, NULL, &g_nova2_cfg.touch_y_offset, 0, 0, 0, 0},
    {"input", "touch_space", "screen",
     "Which space touch coordinates are sent in. screen: the panel's own pixels,\n"
     "# which is what the engine's touch rectangle is measured in (default).\n"
     "# ortho: the 2D projection's own size, where the UI is actually laid out.\n"
     "# If taps consistently miss by the ratio between the two, this is the one.",
     CFG_CHOICE, "screen,ortho", &g_nova2_cfg.touch_space, 0, 0, 0, 0},
    {"debug", "tex_fix", "false",
     "Texture-upload workarounds for this driver (mipmap/format fixes).\n"
     "# These are the Sandstorm port's OpenGL ES 1.1 workarounds: this engine is\n"
     "# an ES 2 renderer, so they default OFF and are a bring-up switch only.",
     CFG_BOOL, NULL, &g_nova2_cfg.tex_fix, 0, 0, 0, 0},
    {"debug", "model_fix", "false",
     "Draw the 3D materials with their unit-0 texture only (the ES 1.1 workaround\n"
     "# from the Sandstorm port). Off: the engine's own ES 2 shaders, as shipped.",
     CFG_BOOL, NULL, &g_nova2_cfg.model_fix, 0, 0, 0, 0},
    {"debug", "gl_log", "false",
     "Log every distinct GL draw state, texture upload and material decision. Very\n"
     "# verbose and it costs frame time: turn it on only to file a bug report.",
     CFG_BOOL, NULL, &g_nova2_cfg.gl_log, 0, 0, 0, 0},
    CFG_ROW_BOOST("CPU at 1785 MHz while the game loads (frames over 50 ms), normal otherwise.",
                  &g_boost),
    CFG_ROW_GL_SELFTEST(NULL),
    {"debug", "boot_log_on_screen", "true",
     "Show the start-up log on the screen until the game's first frame.",
     CFG_BOOL, NULL, NULL, 0, 0, 0, 0},
    CFG_ROW_LOG_JNI("Write every Java call the game makes to debug.log (slow; for bug reports).",
                    NULL),
};

static void apply(void) {
  g_nova2_cfg.fps60 = g_fps_choice == 0;
  debugPrintf("[config] present %d zoom %.3f offset %d,%d fbo %d\n", g_nova2_cfg.present,
              (double)g_nova2_cfg.zoom, g_nova2_cfg.offset_x, g_nova2_cfg.offset_y,
              g_nova2_cfg.fbo_present);
  debugPrintf("[config] window %s, render_size %s, language %s, %d fps, look speed %.2f%s, "
              "touch %s, boost %s\n",
              rt_config_get("display", "resolution"), rt_config_get("display", "render_size"),
              rt_config_get("display", "language"),
              g_nova2_cfg.fps60 ? 60 : 30,
              (double)g_nova2_cfg.look_speed, g_nova2_cfg.invert_y ? " (inverted)" : "",
              g_nova2_cfg.touch ? "on" : "off", g_boost ? "on" : "off");
}

static const CfgTable k_table = {
    .opts = k_opts,
    .nopts = CFG_COUNT(k_opts),
    .migrate = NULL,
    .nmigrate = 0,
    .version = 1,
    .apply = apply,
};

void dcr_config_load(void) { rt_config_load(&k_table); }
