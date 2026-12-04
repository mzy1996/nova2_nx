#!/usr/bin/env python3
"""Rewrite nova2_jni.c for N.O.V.A. 2: header, resource paths, the method table
and the class hierarchy."""
import io, os, re

P = r"J:\6209e33a1e2f044f985e059d72c07f8d\nova2_nx\source\nova2_jni.c"
src = io.open(P, encoding="utf-8").read().splitlines(True)

MARK_TABLE = "static const Nova2Method k_methods[] = {"
i0 = next(i for i, l in enumerate(src) if l.startswith(MARK_TABLE))
i1 = next(i for i, l in enumerate(src) if i > i0 and l.rstrip() == "};")

TABLE = r'''static const Nova2Method k_methods[] = {
    /* ---- the data folder, the package, the device -------------------- */
    {"getPath", NULL, h_sd_path},
    {"getAbsolutePath", NULL, h_sd_path},
    {"getSDFolder", NULL, h_sd_path},
    {"getExternalStorageDirectory", NULL, h_sd_path},
    {"getFilesDir", NULL, h_sd_path},
    {"getExternalFilesDir", NULL, h_sd_path},
    {"getCacheDir", NULL, h_sd_path},
    {"getPackageName", NULL, h_package},
    {"getCountry", NULL, h_country},
    {"getDeviceModel", NULL, h_device_model},
    {"getAndroidRelease", NULL, h_android_release},
    {"getBuildId", NULL, h_android_release},

    /* ---- context / resource handles ---------------------------------- */
    {"getContext", NULL, h_object},
    {"getResources", NULL, h_object},
    {"getAssets", NULL, h_object},
    {"getDefault", NULL, h_object},
    {"getByName", NULL, h_object},
    {"getParent", NULL, h_object},
    {"getSource", NULL, h_object},
    {"getInstance", NULL, h_object},
    {"getSystemService", NULL, h_object},
    {"getWindow", NULL, h_object},
    {"getWindowManager", NULL, h_object},
    {"getDefaultDisplay", NULL, h_object},
    {"getConfiguration", NULL, h_object},
    {"getContentResolver", NULL, h_object},
    {"getTelephonyManager", NULL, h_object},

    /* ---- the display ------------------------------------------------- */
    {"getWidth", NULL, h_width},
    {"getHeight", NULL, h_height},
    {"getDisplayWidth", NULL, h_width},
    {"getDisplayHeight", NULL, h_height},
    {"getManufacture", NULL, h_manufacture},

    /* ---- time -------------------------------------------------------- */
    {"GetCurrentTime", NULL, h_current_time},
    {"currentTimeMillis", NULL, h_current_time},
    {"uptimeMillis", NULL, h_uptime},

    /* ---- the activity ------------------------------------------------ */
    {"Exit", NULL, h_exit},
    {"sendAppToBackground", NULL, h_exit},
    {"finish", NULL, jni_h_void},

    /* ---- Gameloft Live / IGP / store / browser: nothing to reach ----- */
    {"IsWifiEnabled", NULL, jni_h_zero},
    {"isWifiEnabled", NULL, jni_h_zero},
    {"IsNetworkTypeValid", NULL, jni_h_zero},
    {"isCheatEnable", NULL, jni_h_zero},
    {"isUseNativeDRM", NULL, jni_h_zero},
    {"hasHardwareKeyboard", NULL, jni_h_false},
    {"launchGetGames", NULL, jni_h_void},
    {"OpenBrowser", NULL, jni_h_void},
    {"openBrowser", NULL, jni_h_void},
    {"OpenGLive", NULL, jni_h_void},
    {"launchGLLive", NULL, jni_h_void},
    {"OpenIGP", NULL, jni_h_void},
    {"launchIGP", NULL, jni_h_void},
    {"NotifyTrophy", NULL, jni_h_void},
    {"initialize_Trophy", NULL, jni_h_void},
    {"LaunchBilling", NULL, jni_h_void},
    {"ReleaseBillingContext", NULL, jni_h_void},
    {"sendSMS", NULL, jni_h_void},
    {"SendSMS", NULL, jni_h_void},
    {"sendUnlockMessage", NULL, jni_h_void},
    {"nativeSmsUnlockerEnd", NULL, jni_h_void},
    {"createNomedia", NULL, jni_h_void},
    {"OpenYouTube", NULL, jni_h_void},
    {"showAd", NULL, jni_h_void},
    {"hideAd", NULL, jni_h_void},

    /* ---- what the engine asks about this device ---------------------- */
    /* getVersion(): the []byte form the engine reads its version string out
     * of; getTextureCompression(): "atc"/"dxt"/"pvrt"/"etc"/"raw", answered
     * NOVA2_TEX_COMPRESSION (see port_config.h: Mesa on the console has no
     * Adreno ATC, so the engine is told "raw" and its own decode path is the
     * one to bring up). */
    {"getVersion", NULL, h_version_bytes},
    {"getTextureCompression", NULL, h_tex_compression},
    {"getHostName", NULL, h_host_name},
    {"getWifiIP", NULL, h_empty_str},
    {"getIMEI", NULL, h_empty_str},
    {"getDeviceId", NULL, h_empty_str},
    {"getUniqueCode", NULL, h_zero_string},
    {"getSDKVersion", NULL, h_sdk_version},
    {"isTablet", NULL, jni_h_false},
    {"isEmulator", NULL, jni_h_false},

    /* ---- DRM (installer.GDRMPolicy / GameInstaller) ------------------- */
    /* The engine's own license check runs through these. Every answer says
     * "the license is valid": the port runs the player's own copy on the
     * player's own console, and there is no server left to ask. */
    {"UpdatePreferences", NULL, h_update_prefs},
    {"UpdatePreferences2", NULL, h_update_prefs},
    {"nativeAllow", NULL, jni_h_true},
    {"nativeStart", NULL, jni_h_void},
    {"getPublicKey", NULL, h_empty_bytes},
    {"nativeGetDevID", NULL, h_empty_bytes},
    {"nativeGDrmGetDevID", NULL, h_empty_bytes},
    {"initNative", NULL, jni_h_void},
    {"initNativeAP", NULL, jni_h_void},
    {"processServer", NULL, jni_h_zero},

    /* ---- keyboard ---------------------------------------------------- */
    {"getKeyboardText", NULL, h_empty_bytes},
    {"setKeyboard", NULL, jni_h_void},
    {"isKeyboardVisible", NULL, jni_h_zero},
    {"onKeyboardFinish", NULL, jni_h_void},
    {"swapEGLBuffers", NULL, jni_h_void},

    /* ---- resources (GLResLoader) ------------------------------------- */
    {"getResourceFull", NULL, h_resource_full},
    {"getRawResource", NULL, h_resource_full},
    {"getResourceBytes", NULL, h_resource_bytes},
    {"getResourceLength", NULL, h_resource_length},
    {"getSoundRaw", NULL, h_sound_raw},
    {"getResourceLengthSoundRaw", NULL, jni_h_zero},
    {"GetDoubleOptionText1", NULL, h_empty_bytes},
    {"GetDoubleOptionText2", NULL, h_empty_bytes},
    {"GetDoubleOptionText3", NULL, h_empty_bytes},

    /* ---- audio: loading ---------------------------------------------- */
    {"registerSoundFile", NULL, h_register_sound},
    {"loadMusic", NULL, h_load_music},
    {"loadSound", NULL, h_load_sound},
    {"loadSoundPool", NULL, h_load_sound},
    {"loadSoundGroup", NULL, h_load_sound},
    {"loadBackground", NULL, h_load_sound},
    {"unloadMusic", NULL, h_unload_music},
    {"unloadSound", NULL, h_unload_sound},
    {"resetSound", NULL, h_reset_sound},

    /* ---- audio: playing ---------------------------------------------- */
    {"playMusic", NULL, h_play_music},
    {"playSound", NULL, h_play_sound},
    {"playSoundAsync", NULL, h_play_sound},
    {"pauseMusic", NULL, h_pause_music},
    {"resumeMusic", NULL, h_resume_music},
    {"stopMusic", NULL, h_stop_music},
    {"pauseSound", NULL, h_pause_sound},
    {"resumeSound", NULL, h_resume_sound},
    {"stopSound", NULL, h_stop_sound},
    {"pauseEmitter", NULL, h_pause_sound},
    {"resumeEmitter", NULL, h_resume_sound},
    {"stopEmitter", NULL, h_stop_sound},

    /* ---- audio: transport -------------------------------------------- */
    {"Pause", NULL, h_pause_all},
    {"PauseMusicBG", NULL, h_pause_all},
    {"pauseAllMusic", NULL, h_pause_all},
    {"pauseAllSound", NULL, h_pause_all},
    {"pauseAllSounds", NULL, h_pause_all},
    {"PauseAll", NULL, h_pause_all},
    {"suspend", NULL, h_pause_all},
    {"pauseAllSFX", NULL, h_pause_all},
    {"PlayBGMusic", NULL, h_resume_all},
    {"ResumeMusicBG", NULL, h_resume_all},
    {"resumeAllSound", NULL, h_resume_all},
    {"resumeAllMusic", NULL, h_resume_all},
    {"ResumeAll", NULL, h_resume_all},
    {"resume", NULL, h_resume_all},
    {"resumeAllSFX", NULL, h_resume_all},
    {"resumeSoundEngine", NULL, h_resume_all},
    {"onRecoverAudio", NULL, h_resume_all},
    {"recoverAudio", NULL, h_resume_all},
    {"reinit", NULL, jni_h_void},
    {"StopMusicBG", NULL, h_stop_all},
    {"stopAllMusic", NULL, h_stop_all},
    {"stopAll", NULL, h_stop_all},
    {"stopAllSounds", NULL, h_stop_all_sounds},
    {"stopAllSFX", NULL, h_stop_all_sounds},
    {"destroySoundPool", NULL, h_stop_all},
    {"initSoundPoolArray", NULL, jni_h_void},
    {"updateSoundEngine", NULL, jni_h_void},
    {"update", NULL, jni_h_void},

    /* ---- audio: volume / pitch / state ------------------------------- */
    {"setVolume", NULL, h_set_volume},
    {"setVolumeMusic", NULL, h_set_volume},
    {"setVolumeOneMusic", NULL, h_set_volume},
    {"setMasterVolume", NULL, h_set_master_volume},
    {"getMasterVolume", NULL, h_get_master_volume},
    {"getVolumeMusic", NULL, h_get_master_volume},
    {"setPitch", NULL, h_set_pitch},
    {"setEmitterVolume", NULL, jni_h_void},
    {"setEmitterPitch", NULL, jni_h_void},
    {"isSoundLoaded", NULL, h_is_sound_loaded},
    {"isSoundPlaying", NULL, h_is_sound_playing},
    {"isMusicPlaying", NULL, h_is_music_playing},
    {"isMusicLoaded", NULL, h_is_sound_loaded},
    {"isMediaPlaying", NULL, h_is_media_playing},
    {"isEmitterPlaying", NULL, h_is_media_playing},
    {"isFinishBackground", NULL, h_true},
    {"getSoundStatus", NULL, h_sound_status},
    {"getMusicDuration", NULL, h_music_duration},
    {"getSoundDuration", NULL, h_sound_duration},
    {"getSoundReady", NULL, h_sound_ready},
    {"getEmitter", NULL, h_sound_ready},
    {"getEmitterReady", NULL, h_sound_ready},

    /* ---- playlists (the music player the engine drives) -------------- */
    {"GetNumPlaylists", NULL, jni_h_zero},
    {"GetPlayListName", NULL, h_empty_str},
    {"GetNumSongs", NULL, jni_h_zero},
    {"GetSongName", NULL, h_empty_bytes},
    {"DisablePlaylist", NULL, jni_h_void},
    {"SetPlaylist", NULL, jni_h_void},
    {"ChangeMusic", NULL, jni_h_void},

    /* ---- saving ------------------------------------------------------ */
    {"WriteFile", NULL, h_write_file},
};

'''
src[i0:i1 + 1] = [TABLE]

io.open(P, "w", encoding="utf-8").write("".join(src))
print("table replaced: lines", i0 + 1, "-", i1 + 1)
