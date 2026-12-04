/* port_config.h -- N.O.V.A. 2 HD (Near Orbit Vanguard Alliance 2) for Switch
 * (android32 / dcr32).
 *
 * MACROS ONLY: the runtime's exc32.S includes this header through
 * rt_settings.h, so nothing here may be C code.
 *
 * The build this port runs:
 *
 *   com.gameloft.android.GAND.GloftN2HP        lib/armeabi-v7a/libnova2.so
 *                                              7530708 bytes, ELF32 AArch32
 *   ... and the companion lib/armeabi-v7a/libStormGLOFT.so
 *                                              901404 bytes (its JNI_OnLoad
 *                                              only; no Java_* entry points)
 *
 * The engine is Gameloft's Nova 2 engine: an Irrlicht fork in the `glitch`
 * namespace (ISceneNode, IVideoDriver, IGUIEnvironment, S3DVertex...) plus Lua,
 * statically linked, with 2718 exported symbols. It renders through OpenGL ES
 * (it imports both the ES 1.1 and the ES 2.0 entry points).
 *
 * The Java layer it talks to is the GAND/GloftN2HP activity family:
 *   GLGame (the activity)        GameRenderer    GameGLSurfaceView
 *   GLMediaPlayer / Musicplayer  GLResLoader     GLUtils$Device
 *   GLLive                       installer.GameInstaller / GDRMPolicy
 *
 * MIT.
 */
#ifndef PORT_CONFIG_H
#define PORT_CONFIG_H

#define PORT_TITLE "NOVA 2 HD"
#define PORT_NAME  "nova2_nx"

/* The PORT's own version, which is a different thing from the game's: the
 * engine reports NOVA2_VERSION (the APK's versionName, 1.0.5) to its own code,
 * while this one numbers the port itself and starts at 0.0.1. Bump it for each
 * release of the port; the game version stays whatever the APK says. */
#define PORT_VERSION "0.0.1"

/* The package the build declares. The runtime's Android path translation
 * (/data/data/<pkg>/..., /data/app/<pkg>-1/base.apk) is built around it. */
#define PORT_PACKAGE "com.gameloft.android.GAND.GloftN2HP"

/* Where the game's native libraries are inside the APK. */
#ifndef PORT_ABI_DIR
#define PORT_ABI_DIR "lib/armeabi-v7a/"
#endif

/* The engine library, as the APK entry is named. */
#define NOVA2_LIB           "libnova2.so"
#define NOVA2_HELPER_LIB    "libStormGLOFT.so"
#define NOVA2_VERSION       "1.0.5"  /* the APK's versionName */
#define NOVA2_LIB_SIZE_102  7530708UL

/* The engine keeps its data in <shared storage>/gameloft/games/GloftN2HP/;
 * the runtime maps that prefix into the game folder (dcr_path.c). */
#define RT_PATH_SD_SUBDIRS "gameloft"

/* The Java namespace the engine exports its entry points under: 36 Java_*
 * symbols, all under this prefix. */
#define NOVA2_PFX "Java_com_gameloft_android_GAND_GloftN2HP_"

/* The shared-storage folder the engine's own file I/O and its Java callback
 * both name. The data folder hangs under it. */
#define NOVA2_SD_PATH "/sdcard/gameloft/games/GloftN2HP/"

/* The folder inside the game root that holds the .gla data (relative). */
#define NOVA2_DATA_DIR "gameloft/games/GloftN2HP"

/* What GameRenderer.getTextureCompression()/GLLive answers when the engine asks
 * which compressed texture formats the GPU has: "atc", "dxt", "pvrt", "etc" or
 * "raw".
 *
 * It must be **"atc"**: this data set stores its textures as ATC (the archive
 * holds `2d_menu_elements.atc`, not `.tga`), and the engine asks for the name
 * that matches this answer. Answering "raw" made it ask for `.tga`, which no
 * archive contains -- every texture missed and the screen stayed black. The
 * console's GPU has no ATC, so the blocks are decoded in software
 * (source/nova2_atc.c) and uploaded uncompressed, the same shape as the PVRTC
 * path. */
#define NOVA2_TEX_COMPRESSION "atc"

/* Any APK that carries the engine library is the game's, whatever it is
 * called (the runtime does not read its manifest for this port). */
#define PORT_APK_ROLES                                                            \
  {.what = "the game",                                                             \
   .name = "NOVA 2 HD.apk",                                                        \
   .need = (const char *const[]){"lib/armeabi-v7a/libnova2.so", NULL},             \
   .package = "com.gameloft.android.",                                             \
   .flags = RT_APK_PACKAGE_PREFIX | RT_APK_PACKAGE_BONUS}

/* Audio is answered through the engine's own Java calls (GLMediaPlayer /
 * Musicplayer), not through OpenSL ES, so the runtime's OpenSL layer is left
 * out -- exactly as in the reference ports of this engine family. */
#define RT_OPENSLES 0

/* The engine's highest mapped address is 0x6ec000 + 0x4b698 = 0x738698, so the
 * default 32 MB reserved region is plenty. */
#define PORT_SO_REGION_BYTES (32u * 1024 * 1024)

#endif /* PORT_CONFIG_H */
