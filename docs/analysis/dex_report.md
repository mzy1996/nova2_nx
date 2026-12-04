# N.O.V.A. 2 HD — Java (DEX) layer analysis

Reverse-engineering report of the Java layer of `NOVA 2 HD .apk`, written to drive a
native re-implementation of the Android/Java shell around the `glitch`/Irrlicht engine.

| item | value |
|---|---|
| APK | `J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx\NOVA 2 HD .apk` (6 170 505 bytes) |
| DEX analysed | `work\apk\classes.dex` (216 984 bytes, magic `dex\n035`, checksum `0x820010da`, 1 978 strings) |
| DEX totals | **131 classes, 857 methods, 26 `native` declarations, 1 `System.loadLibrary` site pair** |
| Native libs | `lib/armeabi-v7a/libnova2.so` (7 530 708 B), `lib/armeabi-v7a/libStormGLOFT.so` (901 404 B) |
| Tools | androguard 4.1.4 (`DEX`, `AXMLParser`, `ARSCParser`) on CPython 3.13 |
| Scripts | `tools\dex\01_manifest.py` … `tools\dex\08_res_ids.py` (see appendix) |

Confidence markers used below: **[V]** = verified directly from bytecode/manifest/`.so`
strings; **[I]** = inference from code shape, stated as such; **[U]** = unresolved, see §7.

---

## 1. Package identity

### 1.1 Manifest header **[V]**

```
package            com.gameloft.android.GAND.GloftN2HP
android:versionCode        105
android:versionName        "1.0.5"
android:compileSdkVersion  27
platformBuildVersionCode   27 / platformBuildVersionName "P"
android:installLocation    0   (auto)
<uses-sdk android:minSdkVersion="8"/>          <-- no targetSdkVersion in the manifest
```

Display name: `<application android:label>` → `@string/icon_label`; the string pool of
`resources.arsc` contains **`N.O.V.A. 2 HD Free`** (this build is the free/trial SKU, which
matches `GLGame.isDemo()` / `isUseNativeDRM()` stubs). `@string/app_name` is attached to the
`game_display_name` meta-data.

### 1.2 Components — exact class strings **[V]**

Every `<activity>` `android:name` is **relative to the package**, i.e. it must be prefixed with
`com.gameloft.android.GAND.GloftN2HP`. Fully-qualified names:

| # | FQCN | attributes | intent filter |
|---|---|---|---|
| 1 | `com.gameloft.android.GAND.GloftN2HP.SplashActivity` | `screenOrientation=0` (landscape), `theme=@style/SplashTheme` (`0x7F080006`) | `android.intent.action.MAIN` + `android.intent.category.LAUNCHER` |
| 2 | `com.gameloft.android.GAND.GloftN2HP.GLGame` | `label=@string/icon_label`, `screenOrientation=0`, `configChanges=0x400003FF`, `multiprocess=false`, `finishOnTaskLaunch=true`, `clearTaskOnLaunch=true` | **none** |
| 3 | `com.gameloft.android.GAND.GloftN2HP.installer.GameInstaller` | `label=@string/icon_label`, `screenOrientation=0`, `configChanges=0x400003FF`, `theme=@style/Theme.GameInstallerNoBG` (`0x7F080005`), `multiprocess=false` | **none** |
| 4 | `com.gameloft.android.GAND.GloftN2HP.MyVideoView` | `screenOrientation=0`, `configChanges=0x400003FF`, `finishOnTaskLaunch=true`, `clearTaskOnLaunch=true`, `multiprocess=false` | `MAIN` (no category) |
| 5 | `com.gameloft.android.GAND.GloftN2HP.GLiveMain` | `screenOrientation=1` (**portrait**), `configChanges=0x4000037F`, `theme=0x01030006` (framework theme id), `multiprocess=false` | `MAIN` |
| 6 | `com.gameloft.android.GAND.GloftN2HP.IGPActivity` | `screenOrientation=1` (**portrait**), `configChanges=0x4000037F`, `finishOnTaskLaunch=true`, `clearTaskOnLaunch=true`, `multiprocess=false` | `MAIN` |

**`<service>`, `<receiver>`, `<provider>`: none.** There is no `android:name` element of those
types anywhere in the manifest, and no `android:process` attribute.

Dynamic (runtime) receivers do exist (see §4.6):
`Lcom/gameloft/android/GAND/GloftN2HP/installer/f;` and `Lcom/gameloft/android/GAND/GloftN2HP/installer/g;`
(both `extends Landroid/content/BroadcastReceiver;`), registered with
`android.intent.action.AIRPLANE_MODE` and `android.net.wifi.STATE_CHANGE` respectively.

`<application>` attributes: `theme=0x01030007` (framework theme id), `label=@string/icon_label`,
`icon=@drawable/icon` (`0x7F020026`), `debuggable` absent.
`<meta-data>`: `xperiaplayoptimized_content`→`@string/xperiaplayoptimized_content`, `game_display_name`→`@string/app_name`,
`game_icon`→`@drawable/icon2` (`0x7F020027`).

### 1.3 Permissions / features (manifest order) **[V]**

```
com.android.vending.BILLING
android.permission.ACCESS_NETWORK_STATE
android.permission.WRITE_EXTERNAL_STORAGE
android.permission.READ_PHONE_STATE
android.permission.INTERNET
android.permission.ACCESS_WIFI_STATE
android.permission.WAKE_LOCK
android.permission.ACCESS_NETWORK_STATE      (declared twice)
android.permission.CHANGE_WIFI_STATE
android.permission.CHANGE_NETWORK_STATE

<uses-feature android:name="android.hardware.touchscreen.multitouch"/>   (required)
<uses-feature android:name="android.hardware.touchscreen"/>              (required, declared after </application>)
<uses-feature android:glEsVersion="0x00020000"/>                         (GLES 2.0, required)

<supports-screens anyDensity="true" smallScreens="false" normalScreens="true"
                  largeScreens="true" resizeable="false"/>
```

`WRITE_EXTERNAL_STORAGE` + the hard-coded `/sdcard/gameloft/games/GloftN2HP/` tree (§6) are the
core of the data model: the OBB payload of this release is unpacked to **external storage**, not
to `getExternalFilesDir()`.

### 1.4 Billing / DRM code present in the DEX **[V]**

* `Lcom/android/vending/billing/IMarketBillingService;` (AIDL interface),
  `.../IMarketBillingService$Stub;` (`extends Landroid/os/Binder;`), `.../a;` — a stub copy of the
  Android Market In-App Billing v1 client. No call site into it was found from the game classes
  (all three classes have 0 inbound invokes from `com.gameloft.*`) — **[I]** dead in this build.
* `Lcom/gameloft/android/GAND/GloftN2HP/DRM/Gloft/GloftDRM;` (+ `Base64`, `StringEncrypter`,
  `a/b/c` stream wrappers). `GloftDRM.<init>` builds
  `http://confirmation.gameloft.com/partners/android/validate_key.php?key=#KEY#&product=#PRODUCT_ID#&imei=#ID#`.
  The engine does **not** reference it: no `com.gameloft.*` class invokes `GloftDRM` methods; only
  `GLGame.<clinit>` stores a `null` into `GLGame.n` (`static GloftDRM n`) — **[V]** for the null
  store, **[I]** for "never used".

---

## 2. Library loading

Exactly **two** `System.loadLibrary` call sites exist in the whole DEX, both in one method
**[V]**:

```
Lcom/gameloft/android/GAND/GloftN2HP/GLGame;-><clinit>()V   [static]
    0x0106: const-string  v0, "nova2"
    0x010a: invoke-static v0, Ljava/lang/System;->loadLibrary(Ljava/lang/String;)V
    0x0110: const-string  v0, "StormGLOFT"
    0x0114: invoke-static v0, Ljava/lang/System;->loadLibrary(Ljava/lang/String;)V
```

* `System.loadLibrary("nova2")` → `libnova2.so`
* `System.loadLibrary("StormGLOFT")` → `libStormGLOFT.so`

There is **no** `System.load(String)` (absolute path), **no** `Runtime.getRuntime().load*`, and
**no** `dlopen` performed from Java (no `Ljava/lang/Runtime;->load` and no native `dlopen` call site
in the DEX). Both libraries are loaded in the static initialiser of `GLGame`, i.e. on first touch of
that class, which happens on the **UI thread** during `GameRenderer`'s construction chain
(`GameGLSurfaceView.<init>` → `new GameRenderer` → `GameRenderer.b = new z(...)`; the `z` class
constructor does not touch `GLGame`, so the earliest realistic trigger is `GLGame.onCreate` itself).

Load-order consequence **[V]**: `libStormGLOFT.so` also exports
`Java_com_gameloft_android_GAND_GloftN2HP_GameRenderer_nativeInit` and
`..._GameRenderer_nativeResize` (same names as `libnova2.so`). Because `nova2` is loaded first into
the same class loader, the `libnova2.so` copies win JNI symbol lookup; the `libStormGLOFT.so`
duplicates are shadowed.

---

## 3. Complete inventory of `native` method declarations

26 declarations in 8 classes. Machine-readable copy: `docs\analysis\native_methods.txt`
(format `class|descriptor|name|signature|static_or_instance`).

Static/instance split: **21 static, 5 instance.**

### 3.1 `Lcom/gameloft/android/GAND/GloftN2HP/GLGame;` — 10 (6 static, 4 instance)

| flags | descriptor | JNI return | params |
|---|---|---|---|
| `public static native` | `nativeInit()V` | void | – |
| `private static native` | `nativeSetOnKeyDown(I)V` | void | `int keyCode` |
| `private static native` | `nativeSetOnKeyUp(I)V` | void | `int keyCode` |
| `private static native` | `nativeTouchPressed(III)V` | void | `int x, int y, int pointerId` |
| `private static native` | `nativeTouchMoved(III)V` | void | `int x, int y, int pointerId` |
| `private static native` | `nativeTouchReleased(III)V` | void | `int x, int y, int pointerId` |
| `private native` | `nativeAccelerometer(FFF)V` | void | `float x, float y, float z` |
| `private native` | `nativeOrientation(FFF)V` | void | `float, float, float` |
| `private native` | `nativeCanInterrupt()I` | int | – |
| `private native` | `nativeEnd()V` | void | – |

### 3.2 `Lcom/gameloft/android/GAND/GloftN2HP/GameRenderer;` — 5 (4 static, 1 instance)

| flags | descriptor | JNI return | params |
|---|---|---|---|
| `private static native` | `nativeInit(III)V` | void | `int width, int height, int language` |
| `private static native` | `nativeRender()V` | void | – |
| `private static native` | `nativeResize(II)V` | void | `int width, int height` |
| `public static native` | `onKeyboardFinish()V` | void | – (declared `native`, **not** a callback implemented in Java) |
| `private native` | `nativeDestroy()V` | void | – |

### 3.3 `Lcom/gameloft/android/GAND/GloftN2HP/GameGLSurfaceView;` — 3, all `public static native`

| descriptor | JNI return |
|---|---|
| `nativePause()V` | void |
| `nativeResume()V` | void |
| `nativeSafePause()V` | void |

### 3.4 `Lcom/gameloft/android/GAND/GloftN2HP/GLMediaPlayer;` — 4, all `private static native`

| descriptor | JNI return |
|---|---|
| `nativeInit()V` | void |
| `nativeGetTotalSounds()I` | int |
| `nativeGetTotalSoundsOfSameInstance()I` | int |
| `nativeSetStopOnMusic(I)V` | void |

### 3.5 `Lcom/gameloft/android/GAND/GloftN2HP/GLResLoader;` — 1

| flags | descriptor |
|---|---|
| `private static native` | `nativeInit()V` |

### 3.6 `Lcom/gameloft/android/GAND/GloftN2HP/GLUtils/Device;` — 1

| flags | descriptor |
|---|---|
| `public static native` | `nativeInit()V` |

### 3.7 `Lcom/gameloft/android/GAND/GloftN2HP/GLiveMain;` — 1

| flags | descriptor |
|---|---|
| `public static native` | `nativeInit()V` |

### 3.8 `Lcom/gameloft/android/GAND/GloftN2HP/IGPActivity;` — 1

| flags | descriptor |
|---|---|
| `public static native` | `nativeInit()V` |

### 3.9 Call sites (Java → native), complete **[V]**

| native method | called from | notes |
|---|---|---|
| `GLGame.nativeInit()V` | `GameRenderer.onSurfaceCreated` | GL thread |
| `GameRenderer.nativeInit(III)V` | `GameRenderer.onSurfaceCreated` | GL thread, args `(displayW, displayH, GLGame.a)` |
| `GameRenderer.nativeRender()V` | `GameRenderer.onDrawFrame` | GL thread, only when `MyVideoView.isVideoCompleted() != 0` |
| `GameRenderer.nativeResize(II)V` | `GameRenderer.onSurfaceChanged` | GL thread |
| `GameGLSurfaceView.nativePause()V` | `GameRenderer.onDrawFrame` | when `GameGLSurfaceView.a == true` |
| `GameGLSurfaceView.nativeResume()V` | `GameRenderer.onDrawFrame` | when `GameGLSurfaceView.b == true` |
| `GameGLSurfaceView.nativeSafePause()V` | `GLGame.onPause` | after `GameGLSurfaceView.onPause()` |
| `GLGame.nativeCanInterrupt()I` | `GLGame.onPause` | first statement of `onPause` |
| `GLGame.nativeSetOnKeyDown(I)V` | `GLGame.onKeyDown` | before returning |
| `GLGame.nativeSetOnKeyUp(I)V` | `GLGame.onKeyUp` | before returning |
| `GLGame.nativeTouchPressed(III)V` | `GLGame.onTouchEvent` | ACTION_DOWN / ACTION_POINTER_DOWN |
| `GLGame.nativeTouchMoved(III)V` | `GLGame.onTouchEvent` | ACTION_MOVE, per pointer |
| `GLGame.nativeTouchReleased(III)V` | `GLGame.onTouchEvent` | ACTION_UP / ACTION_POINTER_UP |
| `GLGame.nativeAccelerometer(FFF)V` | `GLGame.onSensorChanged` | only `Sensor.TYPE_ACCELEROMETER == 1` |
| `GLResLoader.nativeInit()V` | `GLResLoader.init()` | via `GameRenderer.onSurfaceCreated` |
| `GLMediaPlayer.nativeInit()V` | `GLMediaPlayer.init(II)` | via `GLMediaPlayer.init()` |
| `GLMediaPlayer.nativeGetTotalSounds()I` | `GLMediaPlayer.init()` | before `init(II)` |
| `GLMediaPlayer.nativeGetTotalSoundsOfSameInstance()I` | `GLMediaPlayer.init()` | before `init(II)` |
| `GLUtils/Device.nativeInit()V` | `GLUtils/Device.init()` | from `GLGame.onCreate` (UI thread) |

**Declared but never invoked from Java** **[V]**:

* `GLGame.nativeEnd()V` — no invoke anywhere in the DEX, and the string `nativeEnd` **does not occur
  at all** in `libnova2.so` (0 hits) → dead declaration; calling it would throw
  `UnsatisfiedLinkError`.
* `GameRenderer.nativeDestroy()V` — no invoke in the DEX; the symbol
  `Java_..._GameRenderer_nativeDestroy` **does** exist in `libnova2.so` (implementation present).
* `GameRenderer.onKeyboardFinish()V` — no invoke in the DEX; the symbol
  `Java_..._GameRenderer_onKeyboardFinish` exists in `libnova2.so`. **[I]** This one is intended to be
  called *by* the engine (the engine owns the symbol) but nothing in Java calls it, and a native
  method cannot be reached except through `invoke*` — so it is effectively dead unless engine code
  does `CallVoidMethod` on this method ID.
* `GLiveMain.nativeInit()V`, `IGPActivity.nativeInit()V` — no invoke in the DEX. Both classes also
  never load `nova2` themselves.
* `GLGame.nativeOrientation(FFF)V` — declared and exported, but **no Java caller**. The
  accelerometer path uses `nativeAccelerometer` instead.

### 3.10 Declared natives vs. exported `Java_*` symbols in `libnova2.so` **[V]**

`libnova2.so` exports **36** `Java_*` entry points. Set difference against the DEX:

Exported but **not declared** in this DEX (dead exports from another Java revision):

```
Java_..._GLGame_nativeGyroscope
Java_..._Musicplayer_nativeInitplayer               (class Musicplayer does not exist)
Java_..._installer_GDRMPolicy_getConstString        (class GDRMPolicy does not exist)
Java_..._installer_GDRMPolicy_initNativeAP
Java_..._installer_GDRMPolicy_nativeAllow
Java_..._installer_GDRMPolicy_processServer
Java_..._installer_GDRMPolicy_setConst
Java_..._installer_GDRMPolicy_setLongConst
Java_..._installer_GDRMPolicy_setTime
Java_..._installer_GameInstaller_getPublicKey
Java_..._installer_GameInstaller_initNative
Java_..._installer_GameInstaller_nativeGetDevID
Java_..._installer_GameInstaller_nativeStart
```

Declared in the DEX but **not exported** by `libnova2.so`: `GLGame.nativeEnd`.

Net effect for the port: the *effective* JNI surface of this build is 25 symbols
(26 declarations − `nativeEnd`), all of them static-linkage `Java_*` exports following the
mangled-name convention. The literal `RegisterNatives` does **not** occur in `libnova2.so`
(0 occurrences), which is consistent with static linkage — but JNI functions are reached through
the `JNIEnv` function table, so their names never appear in a binary; absence of the string is
therefore weak evidence only. **[V]** for the exports, **[I]** for "no dynamic registration".

---

## 4. JNI back-calls (native → Java)

Two independent sources of evidence are used:

1. the Java-side classes that are obviously callbacks (interfaces, `onXxx` methods, `android.*`
   subclasses);
2. the literal name tables inside `libnova2.so`, which is where `FindClass` / `GetMethodID` /
   `GetStaticMethodID` arguments must live. Script: `tools\dex\07_so_jni_refs.py`.

### 4.1 The engine's JNI name table in `libnova2.so` **[V for the strings]**

`libnova2.so` `.rodata`, file offsets `0x0069A2E8`–`0x0069A804` (the `jni_*.c` tables), in order:

```
class-name-ish:  GLLive
methods:         sendAppToBackground, IsWifiEnabled, isCheatEnable, isUseNativeDRM,
                 IsNetworkTypeValid, launchGetGames, OpenBrowser (Ljava/lang/String;)V,
                 getVersion ()[B, getTextureCompression, getHostName, OpenGLive (I)V,
                 OpenIGP (I)V, NotifyTrophy, getWifiIP,
                 isMusicLoaded (I)I, unloadMusic, loadMusic, registerSoundFile (ILjava/lang/String;I)V,
                 playMusic (IFI)I, pauseMusic, pauseAllMusic, resumeMusic (IF)V, resumeAllMusic (F)V,
                 stopMusic, setVolumeOneMusic, setVolumeMusic (FI)V, getVolumeMusic (I)F,
                 setMasterVolume, getMasterVolume, setPitch (IIF)V,
                 stopAllSounds, stopAllMusic, onRecoverAudio, recoverAudio, reinit,
                 isMediaPlaying (I)Z, isEmitterPlaying (II)Z, setEmitterVolume, setEmitterPitch,
                 stopEmitter (II)V, pauseEmitter, resumeEmitter, getEmitter, update,
                 loadBackground, isFinishBackground, loadSoundGroup (IZ)V
then:            Java_..._GameRenderer_nativeInit | jni_GameRenderer.c | "GLGame" | "%s: %s"
methods:         getKeyboardText, setKeyboard, isKeyboardVisible, swapEGLBuffers,
                 getResourceFull (Ljava/lang/String;)[B, getResourceBytes (Ljava/lang/String;II)[B,
                 getResourceLength (Ljava/lang/String;)I, getSoundRaw (I)[B,
                 getResourceLengthSoundRaw
```

Resolution against this DEX (all signatures from §3 / the method index):

| name in `.so` | resolves to (present in this DEX) | verdict |
|---|---|---|
| `sendAppToBackground` | `GLGame.sendAppToBackground()V` | match |
| `IsWifiEnabled` | `GLGame.IsWifiEnabled()I` | match |
| `isCheatEnable` | `GLGame.isCheatEnable()I` | match |
| `isUseNativeDRM` | `GLGame.isUseNativeDRM()I` | match |
| `IsNetworkTypeValid` | `GLGame.IsNetworkTypeValid()I` | match |
| `launchGetGames` | `GLGame.launchGetGames()V` | match |
| `OpenBrowser` | `GLGame.OpenBrowser(Ljava/lang/String;)V` | match |
| `getVersion ()[B` | `GLGame.getVersion()[B` | match |
| `getTextureCompression` | `GLGame.getTextureCompression()[B` | match |
| `getHostName` | `GLGame.getHostName()[B` | match |
| `OpenGLive (I)V` | `GLGame.OpenGLive(I)V` | match |
| `OpenIGP (I)V` | `GLGame.OpenIGP(I)V` | match |
| `NotifyTrophy` | `GLGame.NotifyTrophy(I)V` | match |
| `getWifiIP` | `GLGame.getWifiIP()I` | match |
| `getKeyboardText` | `GameRenderer.getKeyboardText()[B` | match |
| `setKeyboard` | `GameRenderer.setKeyboard(ILjava/lang/String;I)V` | match |
| `isKeyboardVisible` | `GameRenderer.isKeyboardVisible()I` | match |
| `swapEGLBuffers` | `GameRenderer.swapEGLBuffers()V` | match |
| `getResourceFull` | `GLResLoader.getResourceFull(Ljava/lang/String;)[B` | match |
| `getResourceBytes` | `GLResLoader.getResourceBytes(Ljava/lang/String;II)[B` | match |
| `getResourceLength` | `GLResLoader.getResourceLength(Ljava/lang/String;)I` | match |
| `getSoundRaw` | `GLResLoader.getSoundRaw(I)[B` | match |
| `getResourceLengthSoundRaw` | `GLResLoader.getResourceLengthSoundRaw(I)I` | match |
| `registerSoundFile` | `GLMediaPlayer.registerSoundFile(ILjava/lang/String;I)V` | match |
| `playMusic` | `GLMediaPlayer.playMusic(IFI)I` | match |
| `stopMusic` | `GLMediaPlayer.stopMusic(I)V` | match |
| `stopAllSounds`, `stopAllMusic`, `reinit`, `stopEmitter` | `GLMediaPlayer.*` | match |
| `isMusicLoaded`, `unloadMusic`, `loadMusic`, `pauseMusic`, `pauseAllMusic`, `resumeMusic`, `resumeAllMusic`, `setVolumeOneMusic`, `setVolumeMusic`, `getVolumeMusic`, `setMasterVolume`, `getMasterVolume`, `setPitch`, `onRecoverAudio`, `recoverAudio`, `isMediaPlaying`, `isEmitterPlaying`, `setEmitterVolume`, `setEmitterPitch`, `pauseEmitter`, `resumeEmitter`, `getEmitter`, `update`, `loadBackground`, `isFinishBackground`, `loadSoundGroup` | **absent** — the audio API in this DEX is obfuscated/renamed (`GLSfxGroup.a/b/...`, `bj.a/b/c/...`, `GLMusicGroup.a/b/c/d/e`) and has no symbols of those names | **mismatch** |
| `GLLive` | no class `.../GLLive` (there is `GLiveMain`) | **mismatch** |

Interpretation **[I]**: `libnova2.so` was built against a Java layer that still had the readable
audio API and a `GLLive` class. The APK's DEX is a *later, obfuscated* build (method names collapsed
to `a/b/c`) with the DRM classes stripped. Every `.so` back-call whose name survived the rename
(`GLGame`, `GameRenderer`, `GLResLoader`, several `GLMediaPlayer` entries) still resolves; the
renamed audio entry points do not. A native port should treat the **DEX side as authoritative** and
only implement the matched rows.

### 4.2 GL / EGL surface classes **[V]**

```
Lcom/gameloft/android/GAND/GloftN2HP/GameGLSurfaceView;      extends Landroid/opengl/GLSurfaceView;
  fields: static boolean a, static boolean b, GameRenderer c
  <init>(Landroid/content/Context;)V
      super(context); setFocusable(true); setFocusableInTouchMode(true);
      c = new GameRenderer(context, this);
      setEGLContextFactory(new GameGLSurfaceView$ContextFactory());
          -> eglCreateContext attribs {EGL_CONTEXT_CLIENT_VERSION(12440 / 0x3098) = 2, EGL_NONE(12344)}
             (checked with checkEglError before/after; no setEGLContextClientVersion call)
      setEGLConfigChooser(new GameGLSurfaceView$ConfigChooser(5, 6, 5, 0, 16, 8));
          request spec (static int[] b, 9 entries):
             {EGL_RED_SIZE 12324, 4, EGL_GREEN_SIZE 12323, 4, EGL_BLUE_SIZE 12322, 4,
              EGL_RENDERABLE_TYPE 12352, 4 /*EGL_OPENGL_ES2_BIT*/, EGL_NONE 12344}
          ctor args are *scoring* targets: c=5 (R) d=6 (G) e=5 (B) f=0 (A) g=16 (min depth) h=8 (min stencil);
          chooseConfig() rejects configs with depth<16 or stencil<8 and then minimises
          |R-5|+|G-6|+|B-5|+|A-0| (ties broken by first index)
      setRenderer(c);
  public final z a()                        -> GameRenderer.getKeyboard()
  public final void b()                     -> GameRenderer.destroy(); c = null
  public static void checkEglError(String, EGL10)
  public static native nativePause/nativeResume/nativeSafePause()V
  public void onSizeChanged(IIII)V          -> empty body (no-op!)
  public void onWindowFocusChanged(Z)V      -> see §5.6

Lcom/.../GameRenderer;      extends Ljava/lang/Object; implements Landroid/opengl/GLSurfaceView$Renderer;
  fields: static Context a; static z b
  <init>(Context, GameGLSurfaceView)
  static destroy(); static getKeyboard()Lz;; static getKeyboardText()[B;
  static getTextureCompression(GL10)Ljava/lang/String;  (private)
  static isKeyboardVisible()I
  static setKeyboard(ILjava/lang/String;I)V
  static swapEGLBuffers()V                  -> EGL10.eglSwapBuffers(eglGetCurrentDisplay(), eglGetCurrentSurface(EGL_DRAW))
  onSurfaceCreated / onSurfaceChanged / onDrawFrame
```

`GameGLSurfaceView$ConfigChooser implements GLSurfaceView$EGLConfigChooser` and
`GameGLSurfaceView$ContextFactory implements GLSurfaceView$EGLContextFactory` — with a custom
`ConfigChooser`, GLSurfaceView will **not** call `setEGLContextClientVersion`, so the 2.0 context
comes only from the `EGL_CONTEXT_CLIENT_VERSION=2` attribute.

### 4.3 Audio bridge (SoundPool + MediaPlayer; no AudioTrack/OpenSL) **[V]**

```
GLSfxGroup:  static native-free; init() -> new SoundPool(?, ?, ?)      [SoundPool.<init>(III)]
             destroy() -> SoundPool.release()
             play(IFZ)I, stop(I), stop(II), pause(I), pause(II), resume(I), resume(II),
             setVolume(IF), setVolume(IIF), load(I), loadAsync(I), isLoaded(I)Z,
             isPlaying(II)Z, getEmitterReady(I)I, reinit()
GLSfx:       <init>(I Landroid/media/SoundPool;)V
             SoundPool.load(String,int), play(I F F I I F)I, setVolume(I F F),
             stop(I), pause(I), resume(I), unload(I)Z
             + one MediaPlayer branch: new MediaPlayer(), setDataSource(String),
               setOnCompletionListener, setOnPreparedListener, prepare()/prepareAsync()
GLMusicGroup / bj:  MediaPlayer-based streaming: new MediaPlayer(), setDataSource(String),
             setAudioStreamType, setLooping, setVolume, prepareAsync/prepare, start, pause,
             stop, seekTo, release, isPlaying
GLAsyncPlayer + ac (Thread):  MediaPlayer, setDataSource(Context, Uri), setAudioStreamType,
             setLooping, setVolume, prepare, start, stop, release
GLMediaPlayer: static facade, fields a..u (GLSfxGroup[], GLMusicGroup, int[] c, float[] j,
             String[] s={"boost"}, String[] t={"_menu"}, String u)
             init() -> nativeGetTotalSounds(); nativeGetTotalSoundsOfSameInstance(); init(II)
             init(II) -> nativeInit(); SoundInfo.init(d); new GLMusicGroup x2; GLSfxGroup[5]
                          + b (6th group); c[] = -1 fill; q = p = true
             loadMovie(String)  -> startActivity(ACTION_VIEW, Uri.parse("/sdcard/gameloft/games/GloftN2HP/"+s), "video/*", flags 27262976=0x1A000000)
             registerSoundFile(I,String,I) -> replaces ".wav"->".ogg", ".vxn"->".ogg",
                          path "/sdcard/gameloft/games/GloftN2HP/sounds/"+name, SoundInfo.registerSounds
             playMusic(IFI)I, stopMusic(I), stopEmitter(II), stopAllSounds(), stopAllMusic(), reinit()
MyVideoView:  VideoView + MediaPlayer$OnCompletionListener / OnErrorListener inner classes
SoundInfo:    static String[] a; registerSounds(I Ljava/lang/String; I)V; init(I)V;
             isBanned/isAlwaysLoaded/canSkipFile/isForcedLongSFX/getPriority/getInternalGroup
             also references "/sdcard/gameloft/games/GloftN2HP/soundinfo.bin"
```

There is **no** `AudioTrack`, **no** `AudioRecord`, **no** OpenSL ES and **no** `AudioManager`
call anywhere in the DEX — volume is handled purely through `SoundPool.setVolume` /
`MediaPlayer.setVolume` and `Activity.setVolumeControlStream(3)` (`STREAM_MUSIC`).

### 4.4 Video **[V]**

```
Lcom/.../MyVideoView;  extends Landroid/app/Activity;
  static VideoView a; static boolean i, k, l, m; static int j;  String h;  int n
  onCreate: sendBroadcast(new Intent("com.android.music.musicservicecommand").putExtra("command","stop"));
            window.setFlags(1152,1152); requestWindowFeature(1);
            setContentView(0x7F03001A /* layout/videoview */);
            h = getIntent().getStringExtra("video_name"); removeExtra("video_name");
            b()  -> a = (VideoView)findViewById(0x7F0903xx); setOnCompletionListener(al);
                    setOnErrorListener(ak); setVideoPath(h); start(); requestFocus();
  isVideoCompleted()I  -> returns l ? 1 : 0
  VideoPause()         -> stopPlayback(); a = null; i = true
  access$000 (from an.onClick "skip"): l = true; startActivity(new Intent(this, GLGame.class)); finish()
  onWindowFocusChanged(Z): if focus && l { l=false; if i { setContentView(...); a(); b(); } }
```

`GameRenderer.onSurfaceCreated` starts this activity when `isVideoCompleted()==0`, passing
`"video_name" = "/sdcard/gameloft/games/GloftN2HP/GLVideo.mp4"`, then calls `GLGame.finish()`.

### 4.5 Input **[V]**

```
GLGame implements Landroid/hardware/SensorEventListener;
  onResume: SensorManager.getDefaultSensor(1 /*TYPE_ACCELEROMETER*/);
            registerListener(this, sensor, 1 /*SENSOR_DELAY_UI*/)
  onStop:   unregisterListener(this); f = null
  onSensorChanged(SensorEvent e): if (e.sensor.getType()==1) nativeAccelerometer(e.values[0], e.values[1], e.values[2])
  onAccuracyChanged: empty
  onKeyDown/onKeyUp(int code, KeyEvent): nativeSetOnKeyDown/Up(code); return code==27(BACK)||code==25(VOL-)||code==24(VOL+)
  onTouchEvent(MotionEvent e):
     action = e.getAction(); a = action & 0xFF; ptrCount = e.getPointerCount();
     idx = (action & 0xFF00) >> 8;  x = e.getX(); y = e.getY();
     switch (a): 0 -> nativeTouchPressed((int)e.getX(0), (int)e.getY(0), 0)
                 1 -> nativeTouchReleased((int)e.getX(0), (int)e.getY(0), e.getPointerId(0))
                 2 -> for each pointer i: nativeTouchMoved((int)e.getX(i), (int)e.getY(i), e.getPointerId(i))
                 5 -> nativeTouchPressed((int)e.getX(idx), (int)e.getY(idx), e.getPointerId(idx))
                 6 -> nativeTouchReleased((int)e.getX(idx), (int)e.getY(idx), e.getPointerId(idx))
                 default -> return true
     return true
```

Note the touch coordinates are **raw screen pixels** cast to `int`, and the third argument is the
`MotionEvent` **pointer id** (0 for the primary pointer on ACTION_DOWN/UP). No scaling, no density
conversion, no y-flip is performed in Java.

### 4.6 Cloud / social / IAP stubs

```
GLiveMain (Activity, portrait)  + GLiveMain$GLiveJavaScriptInterface (16 methods, @JavascriptInterface)
                                + GLiveMain$HelloWebViewClient (extends WebViewClient:
                                  onPageStarted/onPageFinished/onReceivedSslError)
   WebView + AbsoluteLayout UI, JS bridge, writes "user.dat", reads "/sdcard/gameloft/games/GloftN2HP"
   static native nativeInit()V (never called)
   static int[] bb, initialize_Trophy([I), notifyTrophy(I), Autologin(), UserName(), Password(),
   updateWebView(), updateBadge(TextView,String,int), initBadge(...), needToRemoveFacebook()

IGPActivity (Activity, portrait; "in-game ads/offer wall")
   WebView + PhoneStateListener (aw/ax), static native nativeInit()V (never called)
   const "GLOFT_EMU_001", http://ingameads.gameloft.com/redir/android/index.php?...
   an/... OnClickListener stubs a..y for the WebView overlay

GLUtils/XPlayer  (HTTP client for Gameloft services, implements Config + Runnable via HTTP)
GLUtils/HTTP     (SSL-pinned HTTP helper: SSLContext, X509TrustManager (GLUtils/b), HostnameVerifier (GLUtils/d),
                  HttpURLConnection/HttpsURLConnection, Proxy)
GLUtils/Device   (34 static methods; telephony/device fingerprint)
installer/utils/Tracking, Tracker, CRC  (analytics + update check)
com.android.vending.billing.*           (dead billing stub, see §1.4)
```

Achievements/leaderboards are **not** implemented natively in Java — `GLGame.NotifyTrophy(I)V` and
`GLiveMain.notifyTrophy(I)` write/read `/sdcard/gameloft/games/GloftN2HP/androidTrophy.dat` (one
`int` per line, 0x7F = locked) and post to the `livewebapp.gameloft.com/glive/...` URLs.

### 4.7 Framework surface actually touched (abridged, from `tools\dex\06_inventory.py`)

`Activity`(14 classes) · `Context`(31) · `Intent`(14) · `View`(36) · `WebView`(27) ·
`AbsoluteLayout`(20) · `ImageButton`(18) · `MotionEvent`(14) · `StringBuilder`(42) ·
`MediaPlayer`(5) + its 3 listener interfaces · `SoundPool`(2) · `VideoView`(1) ·
`GLSurfaceView` + `Renderer`/`EGLConfigChooser`/`EGLContextFactory` · `EGL10`(4) · `GL10`(1) ·
`SensorManager`/`Sensor`/`SensorEvent`/`SensorEventListener` · `TelephonyManager`(6) ·
`PhoneStateListener`(4) · `WifiManager`(6) + `WifiManager$WifiLock`(2) · `ConnectivityManager`(3) ·
`AssetManager`(4) · `Resources`(5) · `Environment`(2) · `StatFs`(1) · `PowerManager$WakeLock`(1) ·
`SharedPreferences`(4) · `NotificationManager`(1) · `BroadcastReceiver`(3) · `InputMethodManager`(7) ·
`AlertDialog`(5) · `ProgressDialog`(2) · `Toast`(2) · `Log`(8) · `org.apache.http.*`(3 classes) ·
`javax.crypto.*` (AES for the save-restore helper) · `org.xml.sax` + `javax.xml.parsers` (update XML).

No `getExternalFilesDir`, no `getExternalStorageDirectory`-based path building in the game code
(`Environment.getExternalStorageDirectory()` is used only for `StatFs` free-space checks and
`hasSDCard()`); every game path is a hard-coded `/sdcard/...` string (§6).

---

## 5. Boot sequence

### 5.1 Overview (cold start)

```
SplashActivity.onCreate            (UI thread, 5 000 ms sleep)
  └─ startActivity(GLGame); finish()
GLGame.<clinit>                    (first touch of GLGame)
  └─ System.loadLibrary("nova2"); System.loadLibrary("StormGLOFT")
GLGame.onCreate                    (UI thread)
  ├─ SavesRestoringPortable.DoSmth(this)          <- 3rd-party save-restore helper (not Gameloft)
  ├─ super.onCreate(savedInstanceState)
  ├─ if (!GameInstaller.sbStarted) { startActivity(GameInstaller); finish(); return; }
  ├─ getWindow().setFlags(1152,1152)   (FLAG_FULLSCREEN|FLAG_KEEP_SCREEN_ON)
  ├─ setVolumeControlStream(3)
  ├─ requestWindowFeature(1)           (FEATURE_NO_TITLE)
  ├─ GameGLSurfaceView v = new GameGLSurfaceView(this)
  ├─ setContentView(v)                 <- View overload, NOT a layout id
  ├─ wifi/connectivity/activity services, Locale -> GLGame.a
  ├─ GLUtils/SUtils.setContext(this); GLUtils/Device.init()  -> Device.nativeInit()  [native #1]
  ├─ Tracking.init(TelephonyManager); Tracking.onLaunchGame()
  └─ (goto epilogue)
GLGame.onResume                    (UI thread)
  ├─ mGLView.onResume()  -> GLSurfaceView starts/attaches GLThread
  └─ SensorManager.registerListener(this, TYPE_ACCELEROMETER, SENSOR_DELAY_UI)
GLThread: GameRenderer.onSurfaceCreated(GL10, EGLConfig)          <- GL thread
  ├─ glGetString(GL_VENDOR/GL_EXTENSIONS 0x1F03) -> texture-compression probe -> GLGame.b
  ├─ GLDebug.INFO("Screen:", "W: <w>, H: <h>")  (Display.getWidth/getHeight)
  ├─ GLResLoader.init()   -> GLResLoader.nativeInit()            [native #2]
  ├─ GLMediaPlayer.init() -> nativeGetTotalSounds/nativeGetTotalSoundsOfSameInstance
  │                          -> GLMediaPlayer.init(II) -> GLMediaPlayer.nativeInit()  [native #3]
  ├─ GLGame.nativeInit()V                                        [native #4]  <-- engine entry
  ├─ GameRenderer.nativeInit(displayW, displayH, GLGame.a)       [native #5]
  └─ if (MyVideoView.isVideoCompleted()==0) { startActivity(MyVideoView, "video_name"=GLVideo.mp4); finish(); }
GLThread: GameRenderer.onSurfaceChanged(GL10, w, h)
  └─ GameRenderer.nativeResize(w, h)                             [native #6]
GLThread: GameRenderer.onDrawFrame(GL10)   (every frame)
  ├─ if (GameGLSurfaceView.a) { nativePause();  a=false; }
  ├─ if (GameGLSurfaceView.b) { nativeResume(); b=false; }
  └─ if (MyVideoView.isVideoCompleted()!=0) nativeRender()       [native #7, per frame]
```

### 5.2 The engine entry point — exact descriptors and arguments **[V]**

```java
// called first, no arguments at all
Lcom/gameloft/android/GAND/GloftN2HP/GLGame;->nativeInit()V            public static native

// called immediately after; the only "environment" packet the engine receives
Lcom/gameloft/android/GAND/GloftN2HP/GameRenderer;->nativeInit(III)V   private static native
//      arg0 = Display.getWidth()   (int, physical display pixels, current rotation)
//      arg1 = Display.getHeight()  (int)
//      arg2 = GLGame.a             (int, language index 0..8, see below)
```

Bytecode of the call site (`GameRenderer.onSurfaceCreated`, 0x00b6–0x00cc):

```
00b6: invoke-static   Lcom/.../GLResLoader;->init()V
00bc: invoke-static   Lcom/.../GLMediaPlayer;->init()V
00c2: invoke-static   Lcom/.../GLGame;->nativeInit()V
00c8: sget            v2, Lcom/.../GLGame;->a I
00cc: invoke-static   v1, v0, v2, Lcom/.../GameRenderer;->nativeInit(I I I)V
```

Ordering subtlety for the port: `GLResLoader.init()` calls `nativeInit()` **first** and only then
publishes its `Resources` / `AssetManager` static fields:

```java
static void init() {
    nativeInit();                                              // [native]
    GLResLoader.a = GameRenderer.a.getResources();             // static Resources
    GLResLoader.b = GameRenderer.a.getAssets();                // static AssetManager
    GLResLoader.c = null;                                      // static InputStream
}
```

so the engine must read `GLResLoader.a/b` lazily (on the first `getResource*` call), never during
`nativeInit`. Likewise `GLMediaPlayer.init()` does
`nativeGetTotalSounds()` → `nativeGetTotalSoundsOfSameInstance()` → `init(total, sameInstance)` →
`nativeInit()` → store `System.currentTimeMillis()` in `r` and `e`.

`GLGame.a` is computed in `GLGame.onCreate`:

```java
Locale l = Locale.getDefault();
GLGame.a = getLanguage(l.getISO3Language(), l.getISO3Country());
```

`getLanguage(String iso3lang, String iso3country)` linear-scans the 9×2 table built in
`GLGame.<clinit>` and returns the **row index**:

| idx | ISO3 language | ISO3 country |
|---|---|---|
| 0 | `NULL` | `NLL` |
| 1 | `eng` | `""` |
| 2 | `fra` | `fre` |
| 3 | `deu` | `ger` |
| 4 | `esl` | `spa` |
| 5 | `ita` | `""` |
| 6 | `jpn` | `""` |
| 7 | `por` | `BRA` |
| 8 | `zho` | `CHN` |

Default when nothing matches: **1** (`eng`). `GLGame.b` (String) is the texture-compression tag
pushed by `onSurfaceCreated`; `GLGame.<clinit>` initialises it to `"raw"`, then `onSurfaceCreated`
overwrites it with one of `"atc"`, `"dxt"`, `"pvrt"`, `"etc"`, `"raw"`:

```
"GL_AMD_compressed_ATC_texture"        -> "atc"
"GL_ATI_texture_compression_atitc"     -> "atc"      (same branch, indexOf of both)
"GL_EXT_texture_compression_dxt1" or
"GL_EXT_texture_compression_s3tc"      -> "dxt"
"GL_IMG_texture_compression_pvrtc"     -> "pvrt"
"GL_OES_compressed_ETC1_RGB8_texture"  -> "etc"
otherwise                              -> "raw"
```

Note: the probe string used is `glGetString(0x1F03)` = `GL_EXTENSIONS` (7939).

### 5.3 Which thread

| call | thread |
|---|---|
| `GLGame.<clinit>` (`loadLibrary`), `GLGame.onCreate`, `GLGame.onResume/onPause/onStop`, `GLUtils/Device.init→nativeInit`, `GameRenderer` construction | **UI thread** |
| `GLGame.nativeInit`, `GameRenderer.nativeInit`, `GameRenderer.nativeResize`, `GameRenderer.nativeRender`, `GameGLSurfaceView.nativePause/nativeResume`, `GLResLoader.init→nativeInit`, `GLMediaPlayer.init→nativeInit` | **GLSurfaceView GL thread** (`GLThread`) |
| `GLGame.nativeCanInterrupt`, `GameGLSurfaceView.nativeSafePause` | **UI thread** (inside `onPause`) |
| `nativeTouch*`, `nativeSetOnKey*`, `nativeAccelerometer` | **UI thread** (input dispatch / sensor dispatch) |

Consequence for a port: `nativeInit`/`nativeRender`/`nativeResize` are invoked on a thread that
already has a current EGL context bound; `Device.nativeInit` runs on the UI thread **before** any
GL thread exists and before `GLGame.nativeInit`.

### 5.4 Splash / download ("GloftDownload") screen

There is **no** HTTP downloader in this build's Java layer — the "installer" is a *data presence
checker*, not a downloader (§5.5). The splash is a bare `Activity` with `@style/SplashTheme`:

```java
// Lcom/gameloft/android/GAND/GloftN2HP/SplashActivity;->onCreate(Landroid/os/Bundle;)V
super.onCreate(savedInstanceState);
Thread.sleep(5000);                                   // blocks the UI thread for 5 s
startActivity(new Intent(this, Lcom/.../GLGame;));
finish();
// no setContentView at all
```

(The bytecode references `Thread.currentThread()` before the sleep; the return value is unused —
`[I]` a decompiler artefact of `Thread.sleep(5000)`.)

### 5.5 The data-presence check — exact paths and logic **[V]**

`com.gameloft.android.GAND.GloftN2HP.installer.GameInstaller` holds

```java
String a = "/sdcard/gameloft/games/GloftN2HP/";                       // field `a`, set in <init>
String w = "/data/data/com.gameloft.android.GAND.GloftN2HP/pack.info";
String L = "com.gameloft.android.GAND.GloftN2HP.GLGame";              // target activity
static boolean sbStarted;   static GameInstaller m_sInstance;
static TelephonyManager mDeviceInfo;   static boolean s_isPauseGame;   static int m_iRealRequiredSize;
```

The predicate used to decide "data is present" is

```java
// private boolean g()Z
private boolean g() {
    if (!new File(this.a).exists())                    // "/sdcard/gameloft/games/GloftN2HP/"
        return false;
    String s = SUtils.ReadFile("/data/data/com.gameloft.android.GAND.GloftN2HP/prefs/gl_res_ver");
    if (s == null || s.length() <= 0)
        return false;
    return s.compareTo("100") == 0;                    // exact string "100"
}
```

So the check is **two-pronged**:

1. the directory `/sdcard/gameloft/games/GloftN2HP/` must exist (`File.exists()`, trailing slash —
   the path is used verbatim), **and**
2. the marker file `/data/data/com.gameloft.android.GAND.GloftN2HP/prefs/gl_res_ver` must exist and
   contain exactly `100`.

`saveResourceVersion("100")` writes that marker (`SUtils.WriteFile`, creating the `prefs` directory
with `File.getParent()) + mkdirs()`). It is called from two places: in `GameInstaller.onCreate`
(in a block guarded by `new File(this.a).exists()` — **[I]**, see §7.1 for the branch-target caveat)
and from `GameInstaller.run()` where `if (this.c.size() > 0) saveResourceVersion("100");` — **[V]**.
The current `gameloft\games\GloftN2HP\` payload (OBB contents, §6) satisfies prong 1 but **not**
prong 2 on a fresh install — the marker is created by the installer itself on first run.

Other checks in `GameInstaller` that a port must be aware of **[V]**:

```java
static int  hasSDCard()      -> Environment.getExternalStorageState() in {"mounted","mounted_ro"}
int         m()              -> StatFs(Environment.getExternalStorageDirectory()).getAvailableBlocks()
                                * getBlockSize() / 1048576  (MB free, stored in field `d`)
boolean     b()              -> ConnectivityManager.getActiveNetworkInfo() != null
                                && info.getType()==1 (TYPE_WIFI) && info.isConnected()
private void o()             -> Device ID string ("MANUFACTURER"+"MODEL"), new installer/utils/h(context)
                                .a("/data/data/.../pack.info") -> Vector `b`
private void p()             -> unpacks a DataInputStream into "/data/data/.../pack.info"
                                (int32 length header, 128 KiB chunks)
void        f(int)           -> state machine / UI callback (fields j,m,V)
```

`GameInstaller.run()` (the `Runnable` state machine, 63 methods total) is what finally does:

```java
GameInstaller.sbStarted = true;
Intent i = new Intent();
i.setClassName(getPackageName(), "com.gameloft.android.GAND.GloftN2HP.GLGame");
startActivity(i); finish();
```

`GLGame.onCreate` gates on exactly that flag:

```java
if (!GameInstaller.sbStarted) {
    System.out.println("Game------- Game::onCreate(), start installer ------");
    Intent i = new Intent();
    i.setClassName(getPackageName(), getPackageName() + ".installer.GameInstaller");
    startActivity(i);
    finish();
    return;                       // <- the GLSurfaceView setup below is skipped
}
```

`GameInstaller.onCreate` additionally deletes `/data/data/.../pack.info` if present, registers a
`BroadcastReceiver` for `android.intent.action.AIRPLANE_MODE`, calls
`setContentView(0x7F030018 /* layout/gi_main */)`, stores `m_sInstance = this`, and
`setContentView(0x7F030000 /* layout/gi_layout_checking_required_files */)` for the progress view.

**Porting consequence:** the whole `GameInstaller` activity can be dropped if the data tree is
pre-provisioned; what must be preserved is (a) the `sbStarted` gate semantics and (b) the
`gl_res_ver == "100"` marker if the original save/trophy logic is kept.

### 5.6 Lifecycle → native calls **[V]**

```java
// GLGame
protected void onPause() {
    System.out.println(" ====== onPause ");
    if (nativeCanInterrupt() <= 0) {
        System.out.println(" ====== onPause 0.5 ");
        Thread.sleep(1000);
        GLDebug.ERR("VIEW", "cannot interrupt native");
    }
    GLDebug.WARN("Debug", "onPause");
    super.onPause();
    Thread.sleep(100);
    if (!GLGame.h) {                                   // static boolean GLGame.h
        GLGame.e.onPause();                            // GLSurfaceView.onPause() (GL thread join)
        System.out.println(" ====== onPause3 ");
        GameGLSurfaceView.nativeSafePause();           // [native]
        System.out.println(" ====== onPause4 ");
    }
    GLDebug.WARN("Debug", "END onPause");
}
protected void onResume()  { super.onResume(); mGLView.onResume();
                             sensorManager = (SensorManager)getSystemService("sensor");
                             accelerometer = sensorManager.getDefaultSensor(1);
                             sensorManager.registerListener(this, accelerometer, 1); }
protected void onStop()    { sensorManager.unregisterListener(this); sensorManager = null; super.onStop(); }
protected void onDestroy() { GLDebug.WARN("Debug","onDestroy"); super.onDestroy();
                             GLDebug.WARN("Debug","END onDestroy"); }   // no native call!
protected void onStart/onRestart  -> only logging
```

`GLGame.h` is set to `true` by `GLGame.launchGLLive(int)` before it starts `GLiveMain`, i.e. it
means "a sub-activity (GLive) is on top, do not tear the GL surface down on pause". It is reset to
`false` in the `onPause` exception handler.

`GameGLSurfaceView.onWindowFocusChanged(boolean focus)`:

```java
if (focus) {
    GameGLSurfaceView.b = true;                       // -> nativeResume() next frame
    if (IGPActivity.a) { GLGame.launchIGP(GLGame.c); }
    if (GLiveMain.aM)  { GLGame.launchGLLive(GLGame.c); }
    GLDebug.WARN("RESUME VIEW", "Focus " + focus);
} else {
    GLDebug.WARN("SUSPEND VIEW", "Focus " + focus);
    GameGLSurfaceView.a = true;                       // -> nativePause() next frame
    GLMediaPlayer.suspend();
}
```

`GameRenderer.onDrawFrame` therefore performs the actual pause/resume hand-off, one frame late:

```java
public void onDrawFrame(GL10 gl) {
    long t = System.currentTimeMillis();              // unused
    if (GameGLSurfaceView.a) { GameGLSurfaceView.nativePause();  GameGLSurfaceView.a = false; }
    if (GameGLSurfaceView.b) { GameGLSurfaceView.nativeResume(); GameGLSurfaceView.b = false; }
    if (MyVideoView.isVideoCompleted() != 0) GameRenderer.nativeRender();
}
```

`GameRenderer.onSurfaceChanged` → `nativeResize(w, h)`; `onSurfaceCreated` → the 5-call sequence of
§5.2. `GameGLSurfaceView.onSizeChanged(IIII)` is an **empty method** — the only resize notification
the engine gets is `nativeResize`.

There is **no** `nativeDestroy` / `nativeEnd` on the Java side; teardown is implicit in
`nativePause`/`nativeSafePause`.

### 5.7 Exact argument values computed on the Java side

| native call | Java-computed arguments |
|---|---|
| `GLGame.nativeInit()V` | none |
| `GameRenderer.nativeInit(III)` | `Display.getWidth()`, `Display.getHeight()`, `GLGame.a` (0..8) |
| `GameRenderer.nativeResize(II)` | `GLSurfaceView` surface `width`, `height` (from `onSurfaceChanged`) |
| `GLGame.nativeTouchPressed/Moved/Released(III)` | `(int)MotionEvent.getX(i)`, `(int)MotionEvent.getY(i)`, `MotionEvent.getPointerId(i)` |
| `GLGame.nativeSetOnKeyDown/Up(I)` | `KeyEvent.getKeyCode()` |
| `GLGame.nativeAccelerometer(FFF)` | `SensorEvent.values[0..2]` (m/s²) |
| `GLMediaPlayer.nativeSetStopOnMusic(I)` | declared but never called |
| `GLResLoader.getResourceBytes(String,int,int)` etc. | `(String path, int offset, int length)` — called from native |

Strings handed to native (via the Java methods it calls back, or as resource names):
`GLGame.b` texture tag (`"atc"/"dxt"/"pvrt"/"etc"/"raw"`), resource paths passed *into*
`GLResLoader.getResource*` by the engine, and the fixed asset/sound directory
`/sdcard/gameloft/games/GloftN2HP/` (§6). `Device.init()` publishes the device identity through
**static fields** of `GLUtils/Device` (read by `nativeInit`), not through arguments.

### 5.8 `GLUtils/Device.init()` — what the engine can read **[V]**

```java
static void init() { InitDeviceValues(); nativeInit(); }
static void InitDeviceValues() {
    // ConnectivityManager, TelephonyManager
    b = getDeviceId();                      // IMEI / device id
    d = tm.getNetworkOperator();            e = sanitize(tm.getNetworkOperatorName());
    f = tm.getSimOperator();                g = sanitize(tm.getSimOperatorName());
    h = tm.getLine1Number();  if (h==null) h="00";
    i = tm.getNetworkCountryIso();          j = tm.getSimCountryIso();
    k = tm.isNetworkRoaming();
    t = createUniqueCode();                 // (int)(Math.random()*... )  -> 100000..? range
    n = new WebView(ctx); c = n.getSettings().getUserAgentString();   // catch -> "GL_EMU_001"
    m = new GLUtils/c();
}
```

`Device.d1()` (the fallback identity path) additionally probes, in order:
`TelephonyManager.getDeviceId()` → `Build.SERIAL` (SDK_INT ≥ 9) → reflection on
`android.os.SystemProperties.get("ro.serialno")` → `Settings.Secure.getString(cr,"android_id")` →
a UUID persisted in **`/sdcard/gameloft/games/GloftN2HP/.nomedia`** (written, then `setReadOnly()`).

---

## 6. String constants that look like paths / URLs

All `const-string` literals matching path/URL/package patterns, grouped by containing class
(unique per class). Produced by `tools\dex\04_strings_loadlib.py` and
`tools\dex\06_inventory.py`. 1 264 `const-string` literals exist in total; 204 match the path/URL
filter.

### 6.1 External-storage paths (`/sdcard/…`) — the data root

| literal | containing class (method) |
|---|---|
| `/sdcard/gameloft/games/GloftN2HP/` | `GLMediaPlayer.loadMovie`, `GLMediaPlayer.registerSoundFile`, `installer/GameInstaller.<init>` (field `a`) |
| `/sdcard/gameloft/games/GloftN2HP` (no slash) | `GLiveMain.a()` |
| `/sdcard/gameloft/games/GloftN2HP/sounds/` | `GLMediaPlayer.registerSoundFile(ILjava/lang/String;I)V` |
| `/sdcard/gameloft/games/GloftN2HP/androidTrophy.dat` | `GLGame.NotifyTrophy(I)V` |
| `/sdcard/gameloft/games/GloftN2HP/GLVideo.mp4` | `GameRenderer.onSurfaceCreated` (as `"video_name"` extra) |
| `/sdcard/gameloft/games/GloftN2HP/.nomedia` | `GLUtils/Device.d1()`; also created by `GameInstaller.createNoMedia(String)` |
| `/sdcard/gameloft/games/GloftN2HP/soundinfo.bin` | `SoundInfo` |

### 6.2 App-private paths (`/data/data/…`)

| literal | containing class |
|---|---|
| `/data/data/com.gameloft.android.GAND.GloftN2HP/pack.info` | `installer/GameInstaller` (`<init>` field `w`, `onCreate`, `o()`, `p()`) |
| `/data/data/com.gameloft.android.GAND.GloftN2HP/prefs/gl_res_ver` | `installer/GameInstaller` (`g()`, `readResourceVersion()`, `saveResourceVersion(String)`) |

Paths baked into **`libnova2.so`** (not in the DEX, listed for completeness — the engine writes
there itself):

```
/data/data/com.gameloft.android.GAND.GloftN2HP/interface.dat
/data/data/com.gameloft.android.GAND.GloftN2HP/level_save.dat
/data/data/com.gameloft.android.GAND.GloftN2HP/levels_save.dat
/data/data/com.gameloft.android.GAND.GloftN2HP/game_save.dat
/data/data/com.gameloft.android.GAND.GloftN2HP/settings.dat
/data/data/com.gameloft.android.GAND.GloftN2HP/trophy.dat
/data/data/com.gameloft.android.GAND.GloftN2HP/upgrades.dat
/sdcard/gameloft/games/GloftN2HP            (+ ".nomedia")
```

### 6.3 Package / component / intent strings

| literal | class |
|---|---|
| `com.gameloft.android.GAND.GloftN2HP.GLGame` | `installer/GameInstaller` (`<init>` field `L`, `run()`) |
| `.installer.GameInstaller` | `GLGame.onCreate` (concatenated to `getPackageName()`) |
| `.MyVideoView` | `GameRenderer.onSurfaceCreated` (concatenated to `getPackageName()`) |
| `com.android.music.musicservicecommand`, `command`, `stop` | `MyVideoView.onCreate` (broadcast) |
| `android.intent.action.VIEW`, `video/*` | `GLMediaPlayer.loadMovie` |
| `android.net.wifi.STATE_CHANGE` | `installer/GameInstaller.f(I)`, `installer/g.onReceive` |
| `android.intent.action.AIRPLANE_MODE` | `installer/GameInstaller.onCreate` |
| `video_name` | `GameRenderer.onSurfaceCreated` / `MyVideoView.onCreate` |
| `finishGame` | `installer/GameInstaller.onCreate` (`getBoolean` extra) |
| `language`, `gginame`=`25921` | `GLGame.launchGLLive(I)` |
| `raw`, `drawable` | `GLGame.<clinit>` (`GLGame.b`), `GLResLoader.getResource*` (`getIdentifier(...,"drawable",pkg)`) |
| `input_method`, `activity`, `wifi`, `connectivity`, `phone`, `sensor` | `GameRenderer.setKeyboard`, `GLGame.onCreate/onResume`, `Device.InitDeviceValues` |
| `GLOFT_EMU_001` | `IGPActivity.onCreate` |
| `GL_EMU_001` | `GLUtils/Device.InitDeviceValues` (catch block) |
| `GLoft` | `DRM/Gloft/GloftDRM.<init>` |
| `nova2`, `StormGLOFT` | `GLGame.<clinit>` (the two `loadLibrary` names) |

### 6.4 URLs — `livewebapp.gameloft.com` (GLive social layer)

Present across `GLiveMain`, `GLiveMain$HelloWebViewClient`, and the anonymous `OnClickListener`s
`aq, ar, as, at, d, g, h, k, p, r, u, v, w, x`:

```
http://livewebapp.gameloft.com/glive/
http://livewebapp.gameloft.com/glive/?lg=
http://livewebapp.gameloft.com/glive/?lg=LANG&country=COUNTRY_DETECTED&d=DEVICE_ANDROID&f=FIRMWARE_ANDROID
        &udid=UDIDPHONE&GGI=GGIGAME&device_token=DEV_TOKEN&username=USER_NAME&pass=PASSWORD
        &remember_me=AUTOLOGIN&type=ANDROID&height=SCREEN_HEIGHT          (+ "&fb=1" variant)
http://livewebapp.gameloft.com/glive/account
http://livewebapp.gameloft.com/glive/account/index/uid          (+ trailing '/')
http://livewebapp.gameloft.com/glive/account/avatar
http://livewebapp.gameloft.com/glive/account/edit
http://livewebapp.gameloft.com/glive/account/email
http://livewebapp.gameloft.com/glive/account/password
http://livewebapp.gameloft.com/glive/account/username
http://livewebapp.gameloft.com/glive/account/twitter-login?done
http://livewebapp.gameloft.com/glive/account/add-friend/uid/
http://livewebapp.gameloft.com/glive/challenges/create-challenge?challenged_user_id=
http://livewebapp.gameloft.com/glive/friends                      (+ '/', '?iDelete', '?iDelete=', '?select=yes')
http://livewebapp.gameloft.com/glive/friends/?iDelete=
http://livewebapp.gameloft.com/glive/friends/?select=yes
http://livewebapp.gameloft.com/glive/friends/add-friends          (+ '/')
http://livewebapp.gameloft.com/glive/friends/add-friends/fb_new/inv/fb_q/1
http://livewebapp.gameloft.com/glive/friends/add-friends/fb_new/src/fb_q/1
http://livewebapp.gameloft.com/glive/friends/delete-friend/uid/
http://livewebapp.gameloft.com/glive/friends/evaluate/fid/FRIEND_ID/value/
http://livewebapp.gameloft.com/glive/friends/index/page
http://livewebapp.gameloft.com/glive/friends/index/select/yes?user_name=
http://livewebapp.gameloft.com/glive/friends/show-invite-email    (+ '/android_uid/')
http://livewebapp.gameloft.com/glive/games                        (+ '/')
http://livewebapp.gameloft.com/glive/games/compare/uid/
http://livewebapp.gameloft.com/glive/games/recommend-via-mail/id   (+ '/')
http://livewebapp.gameloft.com/glive/games/recommend-via-twitter/id/
http://livewebapp.gameloft.com/glive/games/show-game/             (+ 'gid/', 'gid/GAMEID/fb_send/yes')
http://livewebapp.gameloft.com/glive/index/add-trophy
http://livewebapp.gameloft.com/glive/info                          (+ '/')
http://livewebapp.gameloft.com/glive/leaderboards                  (+ '/', 'index/gid', 'index/gid/', 'friends/gid/', 'national/gid/')
http://livewebapp.gameloft.com/glive/login                         (+ '/index', '/recover-password', '?iDelete')
http://livewebapp.gameloft.com/glive/logout
http://livewebapp.gameloft.com/glive/messages/                     (+ 'index', 'sent', 'friends', 'plays', 'sent/')
http://livewebapp.gameloft.com/glive/messages/show/mid
http://livewebapp.gameloft.com/glive/messages/show-sent/mid
http://livewebapp.gameloft.com/glive/messages/send-message/android_uid/
http://livewebapp.gameloft.com/glive/ranking                       (+ '/')
http://livewebapp.gameloft.com/glive/signal-back
http://twitter.com/oauth/authorize?oauth_token
http://www.facebook.com · facebook.com · twitter.com · youtube.com
```

### 6.5 URLs — ads / shop / DRM / tracking

```
http://ingameads.gameloft.com/redir/?from=                                   IGPActivity, aa
http://ingameads.gameloft.com/redir/?from=                                   aa.shouldOverrideUrlLoading
http://ingameads.gameloft.com/redir/android/index.php?from=GAME_CODE&lg=LANGUAGE&udid=UDIDPHONE
        &d=DEVICE_ANDROID&f=FIRMWARE_ANDROID&ver=GAME_VERSION&country=COUNTRY_DETECTED
        &height=DEVICE_HEIGHT                                                IGPActivity.<clinit>
http://ingameads.gameloft.com/redir/android/index.php?page=gameinformation    IGPActivity
http://ingameads.gameloft.com/redir/hdloading.php?game=#GAME#&country=#COUNTRY#&lg=#LANG#
        &ver=#IGP_VERSION#&device=#DEVICE#&f=#FIRMWARE#&udid=#ID#&g_ver=#VERSION#
        &line_number=#LINE_NUMBER#                                           installer/utils/Tracking.<clinit>
http://ingameads.gameloft.com/redir/?from=N2HP&op=TBFV&game=N2HP&t=twitter   (in libnova2.so)
http://www.youtube.com/watch?v=                                              IGPActivity.access$100
http://signal-back.com                                                       IGPActivity.<clinit>
http://confirmation.gameloft.com/partners/android/validate_key.php?key=#KEY#&product=#PRODUCT_ID#&imei=#ID#
                                                                             DRM/Gloft/GloftDRM
http://confirmation.gameloft.com/partners/android/update_check.php           installer/GameInstaller
http://confirmation.gameloft.com/android/3g_carrier.php                      GLUtils/XPlayer
https://secure.gameloft.com/tryandbuy/notifications/                         GLUtils/XPlayer
http://wapshop.gameloft.com/wifi/hdplus_full_shop                            GLiveMain$HelloWebViewClient
http://dl.gameloft.com                                                       GLiveMain$HelloWebViewClient
http://gllive.gameloft.com/ope/ServerConfig.php                              (in libnova2.so)
```

### 6.6 Other noteworthy literals

```
"androidTrophy.dat", "user.dat"                     GLiveMain
"boost", "_menu"                                    GLMediaPlayer.<clinit> (String[] s, t)
"SOUND_TYPE_UNKNOW/MUSIC/SFX/VFX/ENGINE/OUTOFBOUNDS" GLMediaPlayer.<clinit> (String[] k)
"gl_res_ver", "pack.info"                           (see §6.2)
"EGL_*" (33 constants), "No configs match configSpec"  GameGLSurfaceView$ConfigChooser
"GL_AMD_compressed_ATC_texture", "GL_ATI_texture_compression_atitc",
"GL_EXT_texture_compression_dxt1", "GL_EXT_texture_compression_s3tc",
"GL_IMG_texture_compression_pvrtc", "GL_OES_compressed_ETC1_RGB8_texture"   GameRenderer
"atc", "dxt", "pvrt", "etc", "raw"                  GameRenderer / GLGame.<clinit>
```

---

## 7. Open questions / explicitly unverified

1. **`GLGame.onCreate` control flow across the `try`/catch boundary.** The method contains one
   try-item whose handler starts at offset `0x7A` (`move-exception v0`), and the
   `if (!GameInstaller.sbStarted)` branch target computed from the encoded offset (`0x14 + 0x34`
   code units) lands at `0x7C`, i.e. *inside* that handler body. The semantics are unambiguous
   (`sbStarted == false` ⇒ launch the installer and `finish()`; otherwise fall through to the
   surface-view setup and `GLUtils/Device.init()`), but the exact bytecode block boundaries were not
   byte-verified. **[U]** (cosmetic only)
2. **Whether `libnova2.so` actually calls the renamed audio API at runtime.** The `.so` contains
   `GetMethodID` name strings for `loadMusic`, `pauseMusic`, `isMusicLoaded`, … which do not exist in
   this DEX. Either those code paths are never taken in this build, or they silently receive a
   `null` jmethodID. Not resolvable from the Java layer alone. **[U]**
3. **`GameInstaller`'s full state machine.** 63 methods, one 1 600-instruction `run()`; only the
   data-presence predicate (`g()`), `hasSDCard()`, `m()`, `b()`, `o()`, `p()`, `read/saveResourceVersion`
   and the "start GLGame" tail were decoded. The remaining states (`f(I)`, `j`, `m`, `V`,
   `bd[4]`, `bJ`, progress/UI plumbing) are installer UI flow and were not transcribed. **[U]**
4. **`com.savegame.SavesRestoringPortable`** (53 methods, `extends android.app.Activity`, called as
   the *first* statement of `GLGame.onCreate`). Class name, obfuscated string-builder methods, AES
   (`Cipher`, `IvParameterSpec`, `SecretKeySpec`), `ZipInputStream`, `Toast` and
   `getExternalFilesDir`-free writes indicate a third-party "portable save data" mod, **not**
   original Gameloft code. Its asset/file names are assembled at runtime (the literal `data.save`
   does not occur in the DEX string pool, although `assets/data.save`, 864 bytes, ships in the APK).
   A native port should almost certainly drop it. **[I]**
5. **`libstormGLOFT.so`'s role.** It exports only `GameRenderer.nativeInit` / `nativeResize`
   (shadowed by `libnova2.so`). Its actual content was not analysed (out of scope: Java layer).
6. **`GLiveMain.nativeInit()` / `IGPActivity.nativeInit()`** are declared but never invoked, and
   `libnova2.so` exports neither — these are dead. **[V]**
7. **Resource *values*** (`@string/icon_label` text etc.) were only resolved to names; only
   `N.O.V.A. 2 HD Free` was recovered by scanning the `resources.arsc` string pool. **[V]/[U]**
8. `GameRenderer.onDrawFrame`'s `System.currentTimeMillis()` result is stored and never used
   (`[I]` leftover profiling code).

---

## Appendix A — scripts (all under `tools\dex\`, Python 3.13 + androguard 4.1.4)

| script | purpose |
|---|---|
| `01_manifest.py` | decode binary `AndroidManifest.xml` with `AXMLParser`, re-emit a readable tree with **typed** attribute values (ints/bools/refs decoded — androguard's `getAttributeValue` returns `''` for numerics) |
| `02_dex_overview.py` | raw DEX header via `struct`, class table with per-class method/native/field counts, full hierarchy |
| `03_native_methods.py` | **generates `docs\analysis\native_methods.txt`**; prints every native declaration with flags and parameter breakdown |
| `04_strings_loadlib.py` | `System.loadLibrary` / `load` call sites; path/URL-like string literals with containing class+method |
| `05_disasm.py` | filtered disassembler / xref tool: `--class REGEX [--method REGEX]`, `--xrefs REGEX`, `--fields REGEX`, `--methods` |
| `06_inventory.py` | listener/callback class inventory (super, interfaces, `onXxx`, framework types touched), path/URL constants grouped by class, framework-type usage census |
| `07_so_jni_refs.py` | extracts `Java_*` exports, class-descriptor and JNI-signature literals from `libnova2.so` (the native→Java surface) |
| `08_res_ids.py` | resolves resource IDs used as immediates in the DEX against `resources.arsc` |

Run everything with the explicit interpreter (bare `py` lacks the packages):

```powershell
$py = 'C:\Users\Administrator\AppData\Local\Programs\Python\Python313\python.exe'
& $py 'J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx\tools\dex\03_native_methods.py'
```

Note: androguard's log chatter goes to **stderr**; use `2>$null` in PowerShell instead of
filtering the merged stream with `Select-String` (`-NotMatch 'DEBUG'` is case-insensitive and will
silently eat lines containing e.g. `GLDebug`).

## Appendix B — class map (131 classes)

```
com.android.vending.billing        IMarketBillingService, IMarketBillingService$Stub, a
com.gameloft...GloftN2HP           GLGame, GLGame$1, GameGLSurfaceView,
                                   GameGLSurfaceView$ConfigChooser, GameGLSurfaceView$ContextFactory,
                                   GameRenderer, GLMediaPlayer, GLMusicGroup, GLResLoader, GLSfx,
                                   GLSfxGroup, SoundInfo, GLAsyncPlayer, GLDebug, MyVideoView,
                                   SplashActivity, GLiveMain, GLiveMain$GLiveJavaScriptInterface,
                                   GLiveMain$HelloWebViewClient, IGPActivity,
                                   a, aa..az, b, ba..bm, c..z   (59 obfuscated single/double-letter
                                   classes: anonymous listeners and small helpers), bj
com.gameloft...GloftN2HP.GLUtils   Config, ConnectionTimer, Device, Encrypter, HTTP, SUtils,
                                   XPlayer, ZipFile, Base64Coder, a, b, c, d
com.gameloft...GloftN2HP.DRM.Gloft Base64, GloftDRM, StringEncrypter, a, b, c
com.gameloft...GloftN2HP.installer GameInstaller, Utils, a..i,
                                   utils/{CRC, Tracker, Tracking, a..i}
com.savegame                       SavesRestoringPortable     (3rd-party mod, see §7.4)
```
