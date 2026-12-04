#!/usr/bin/env python3
"""elf_imports.py -- section 2 (undefined/imported symbols) and section 6 (the
GL / EGL API surface, libGLESv1_CM.so vs libGLESv2.so split).

Writes, for each library:
  docs/analysis/imports_needed_<lib>.txt   the deliverable: one symbol per line,
                                           sorted, de-duplicated, plain names.

every undefined dynamic symbol (SHN_UNDEF) with binding and type, grouped by the
library that must provide it.  Attribution is done by an explicit table (a pure
ELF file does not record which DT_NEEDED member a given undefined symbol came
from); the two places where the file itself can confir  it are used:

  * libStormGLOFT.so carries DT_VERNEED, so .gnu.version_r names the providing
    libraries and .gnu.version gives the per-symbol index: that attribution is
    ground truth and is cross-checked against the table below (see
    --verneed-check, printed at the end).
  * libnova2.so has no .gnu.version at all: unversioned, name-based binding
    only (so a loader needs no version handling for it).

Usage:
  python elf_imports.py                 # write both .txt files + print report
  python elf_imports.py --format gen    # also usable as gen_imports.py --libs cache
  python elf_imports.py --no-write
"""
import argparse
import os
import re
import struct
import sys

from elf_common import DOCS, LIBS, iter_dynsyms, open_elf

# ---------------------------------------------------------------------------
# 1. libstdc++.so (GNU libstdc++, the NDK's gabi++/stlport-flavoured C++ ABI)
#    and compiler runtime helpers that ship inside it / libc.so.
# ---------------------------------------------------------------------------
CXX_PREFIX = ("_Z", "__cxa_", "__gxx_", "_Unwind_", "__gnu_")
CXX_EXACT = {
    "__cxa_pure_virtual", "__cxa_guard_acquire", "__cxa_guard_release",
    "__cxa_guard_abort", "__cxa_atexit", "__cxa_finalize", "__cxa_throw",
    "__cxa_allocate_exception", "__cxa_free_exception", "__cxa_begin_catch",
    "__cxa_end_catch", "__cxa_rethrow", "__cxa_get_exception_ptr",
    "__gxx_personality_v0", "_Unwind_Resume", "_Unwind_Complete",
    "__dynamic_cast", "__cxa_bad_cast", "__cxa_bad_typeid",
    "__cxa_get_globals", "__cxa_current_exception_type",
}
CXX_RE = re.compile(r"^(_Z|__cxa_|__gxx_|_Unwind_|__gnu_)")

# libm.so: what bionic keeps out of libc.so.  Everything the engine includes via
# <math.h> lands here (glibc would have them in libm too).
LIBM = set("""
acos acosf asin asinf atan atan2 atan2f atanf ceil ceilf cos cosf cosh coshf
exp exp2 expf fabs fabsf floor floorf fmod fmodf frexp frexpf hypot ldexp ldexpf
log log10 logf modf modff pow powf sin sinf sinh sinhf sqrt sqrtf tan tanf tanh
truncf roundf lrintf lroundf nearbyintf copysignf expm1 log1p cbrt
""".split())

# libdl.so / liblog.so / libz.so / libandroid.so
LIBDL = {"dlopen", "dlclose", "dlsym", "dlerror", "dladdr"}
LIBLOG = {"__android_log_print", "__android_log_write", "__android_log_vprint",
          "__android_log_assert", "__android_log_buf_print",
          "__android_log_buf_write", "__android_log_buf_vprintf"}
LIBZ = {"zlibVersion", "deflate", "deflateInit", "deflateInit2", "deflateEnd",
        "deflateReset", "inflate", "inflateInit", "inflateInit2", "inflateEnd",
        "inflateReset", "compress", "compress2", "uncompress", "crc32",
        "adler32", "zalloc", "zfree", "zcalloc", "zcfree", "get_crc_table"}
LIBANDROID = set("""
ANativeActivity_onCreate ANativeActivity_setWindowFlags ANativeWindow_acquire
ANativeWindow_release ANativeWindow_getWidth ANativeWindow_getHeight
ANativeWindow_getFormat ANativeWindow_setBuffersGeometry
AAssetManager_open AAssetManager_fromJava AAssetManager_openDir
AAsset_close AAsset_read AAsset_seek AAsset_getLength AAsset_getBuffer
AAsset_getRemainingLength AAsset_isAllocated AAssetDir_close AAssetDir_getNextFileName
ALooper_prepare ALooper_addFd ALooper_removeFd ALooper_pollAll ALooper_pollOnce
ALooper_acquire ALooper_release ALooper_wake
ASensorManager_getInstance ASensorManager_getDefaultSensor
ASensorManager_createEventQueue ASensorManager_destroyEventQueue
ASensorEventQueue_enableSensor ASensorEventQueue_disableSensor
ASensorEventQueue_getEvents ASensorEventQueue_setEventRate ASensor_getName
AMotionEvent_getAction AMotionEvent_getX AMotionEvent_getY
AInputQueue_attachLooper AInputQueue_detachLooper AInputQueue_getEvent
AInputQueue_finishEvent AInputQueue_preDispatchEvent
AConfiguration_new AConfiguration_delete AConfiguration_fromAssetManager
AConfiguration_getLanguage AConfiguration_getCountry
ANativeWindow_fromSurface ANativeWindow_lock ANativeWindow_unlockAndPost
""".split())

# ARM EABI / compiler-rt helpers: bionic's libc.so exports these.
AEABI_RE = re.compile(r"^(__aeabi_|__bswap|__clz|__ashl|__ashr|__lshr|"
                      r"__aeabi_unwind)")

# ---------------------------------------------------------------------------
# 2. The GL split.  ES 1.1-only and ES 2.0-only entry points; anything imported
#    that is in neither set but is a gl* name is reported as "common".
# ---------------------------------------------------------------------------
GL_ES11_ONLY = set("""
glAlphaFunc glClearDepthx glClientActiveTexture glClipPlanef glColor4f
glColor4ub glColorPointer glColor4x glDisableClientState glEnableClientState
glFogf glFogfv glFogx glFogxv glFrustumf glGetClipPlanef glGetFixedv glGetLightfv
glGetMaterialfv glGetPointerv glGetTexEnvfv glGetTexEnviv glLightModelf
glLightModelfv glLightf glLightfv glLoadIdentity glLoadMatrixf glLogicOp
glMaterialf glMaterialfv glMaterialx glMaterialxv glMatrixMode glMultMatrixf
glMultiTexCoord4f glMultiTexCoord4x glNormal3f glNormal3x glNormalPointer
glOrthof glPointParameterf glPointParameterfv glPointParameterx
glPointParameterxv glPointSize glPointSizex glPolygonOffsetx glPopMatrix
glPushMatrix glRotatef glRotatex glScalef
glScalex glShadeModel glTexCoordPointer glTexEnvx glTexEnvxv glTexParameterx
glTranslatef glTranslatex glVertexPointer
""".split())

GL_ES11_EXT = set("""
glBindFramebufferOES glBindRenderbufferOES glCheckFramebufferStatusOES
glDeleteFramebuffersOES glDeleteRenderbuffersOES glFramebufferRenderbufferOES
glFramebufferTexture2DOES glGenerateMipmapOES glGenFramebuffersOES
glGenRenderbuffersOES glGetBufferPointervOES glMapBufferOES
glRenderbufferStorageOES glUnmapBufferOES glTexImage3DOES glTexSubImage3DOES
glCompressedTexImage3DOES glCompressedTexSubImage3DOES glGetTexGenfvOES
glTexGenfOES glTexGenfvOES glTexGeniOES glTexGenivOES glTexGenxOES glTexGenxvOES
glGetTexGenxvOES glGetTexGenivOES glDrawTexfOES glDrawTexfvOES glDrawTexiOES
glDrawTexivOES glDrawTexsOES glDrawTexsvOES glDrawTexxOES glDrawTexxvOES
""".split())

GL_ES2_ONLY = set("""
glAttachShader glBindAttribLocation glBindFramebuffer glBindRenderbuffer
glBlendEquationSeparate glBlendFuncSeparate glCheckFramebufferStatus
glCompileShader glCreateProgram glCreateShader glDeleteFramebuffers
glDeleteProgram glDeleteRenderbuffers glDeleteShader glDetachShader
glDisableVertexAttribArray glEnableVertexAttribArray glFramebufferRenderbuffer
glFramebufferTexture2D glGenFramebuffers glGenRenderbuffers glGenerateMipmap
glGetActiveAttrib glGetActiveUniform glGetAttachedShaders glGetAttribLocation
glGetFramebufferAttachmentParameteriv glGetProgramInfoLog glGetProgramiv
glGetRenderbufferParameteriv glGetShaderInfoLog glGetShaderPrecisionFormat
glGetShaderSource glGetShaderiv glGetUniformLocation glGetUniformfv
glGetUniformiv glGetVertexAttribPointerv glGetVertexAttribfv glGetVertexAttribiv
glIsFramebuffer glIsProgram glIsRenderbuffer glIsShader glLinkProgram
glReleaseShaderCompiler glRenderbufferStorage glShaderBinary glShaderSource
glStencilFuncSeparate glStencilMaskSeparate glStencilOpSeparate glUniform1f
glUniform1fv glUniform1i glUniform1iv glUniform2f glUniform2fv glUniform2i
glUniform2iv glUniform3f glUniform3fv glUniform3i glUniform3iv glUniform4f
glUniform4fv glUniform4i glUniform4iv glUniformMatrix2fv glUniformMatrix3fv
glUniformMatrix4fv glUseProgram glValidateProgram glVertexAttrib1f
glVertexAttrib1fv glVertexAttrib2f glVertexAttrib2fv glVertexAttrib3f
glVertexAttrib3fv glVertexAttrib4f glVertexAttrib4fv glVertexAttribPointer
""".split())


def classify(name):
    """symbol -> (library bucket, ES note).  Curated, see the sets above."""
    if name.startswith("gl") and len(name) > 2 and name[2].isupper():
        if name in GL_ES11_EXT:
            return "libGLESv1_CM.so", "ES1.1 ext (OES)"
        if name in GL_ES11_ONLY:
            return "libGLESv1_CM.so", "ES1.1 only"
        if name in GL_ES2_ONLY:
            return "libGLESv2.so", "ES2 only"
        return "libGLESv1_CM.so+libGLESv2.so", "common ES1.1/ES2"
    if name.startswith("egl"):
        return "libEGL.so", ""
    if name == "__gnu_Unwind_Find_exidx":
        # bionic keeps the ARM EHABI exidx lookup in libc.so (exidx_dynamic.c);
        # it is weak here, so a NULL binding is also survivable.
        return "libc.so", "weak, EHABI"
    if name in ("__cxa_atexit", "__cxa_finalize", "__cxa_thread_atexit_impl"):
        # C++ ABI names, but bionic implements and exports them from libc.so.
        return "libc.so", "C++ ABI name in bionic libc"
    if CXX_RE.match(name) or name in CXX_EXACT:
        return "libstdc++.so", ""
    if name in LIBLOG:
        return "liblog.so", ""
    if name in LIBZ:
        return "libz.so", ""
    if name in LIBDL:
        return "libdl.so", ""
    if name in LIBANDROID:
        return "libandroid.so", ""
    if name in LIBM:
        return "libm.so", ""
    if AEABI_RE.match(name):
        return "libc.so", "ARM EABI helper"
    return "libc.so", ""


# ---------------------------------------------------------------------------
# 3. DT_VERNEED / DT_VERSYM: the only ground truth the file itself carries.
# ---------------------------------------------------------------------------
VER_NAMES = ["local", "global"]


def parse_versions(elf, data):
    """-> {symbol_index: (library, version)} from .gnu.version + .gnu.version_r.

    Empty dict when the object is unversioned (libnova2.so).
    """
    vn = None
    vs = None
    for s in elf.iter_sections():
        if s.name in (".gnu.version",):
            vs = s
        if s.name in (".gnu.version_r",):
            vn = s
    if vs is None or vn is None:
        return {}
    # parse .gnu.version_r
    off = vn["sh_offset"]
    end = off + vn["sh_size"]
    need = {}
    p = off
    libs = []
    while p < end:
        (version, cnt, file_off, aux_off, next_off) = struct.unpack_from("<HHIII", data, p)
        fname = data[data.find(b"\0", vn["sh_offset"] + file_off) - 0:]
        # find the string at .dynstr + file_off: file_off is relative to dysntr
        dstr = elf.get_section_by_name(".dynstr")
        s0 = dstr["sh_offset"] + file_off
        e0 = data.find(b"\0", s0)
        fname = data[s0:e0].decode("latin-1")
        libs.append(fname)
        a = p + aux_off
        for _ in range(cnt):
            (h, flags, other, name_off, anext) = struct.unpack_from("<IHHII", data, a)
            s1 = dstr["sh_offset"] + name_off
            e1 = data.find(b"\0", s1)
            vername = data[s1:e1].decode("latin-1")
            need[other & 0x7fff] = (fname, vername)
            if not anext:
                break
            a += anext
        if not next_off:
            break
        p += next_off
    vsoff = vs["sh_offset"]
    nsyms = vs["sh_size"] // 2
    vals = struct.unpack_from("<%dH" % nsyms, data, vsoff)
    out = {}
    for i, v in enumerate(vals):
        if v >= 2 and v in need:
            out[i] = need[v]
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--format", choices=("plain", "gen"), default="plain",
                    help="plain: one symbol per line (deliverable).  "
                         "gen: 'name weak' lines as gen_imports.py --libs writes")
    ap.add_argument("--no-write", action="store_true")
    a = ap.parse_args()

    for lib in LIBS:
        img, path = open_elf(lib)
        elf, data = img.elf, img.data
        und = []
        for _, s in iter_dynsyms(elf):
            if not s.name or s["st_shndx"] != "SHN_UNDEF":
                continue
            und.append((s.name, s["st_info"]["bind"], s["st_info"]["type"],
                        s["st_info"]["bind"] == "STB_WEAK"))
        und.sort()
        names = sorted({u[0] for u in und})

        print("=" * 78)
        print("%s: %d undefined dynamic symbols (%d unique names)" % (
            lib, len(und), len(names)))
        print("=" * 78)

        ver = parse_versions(elf, data)
        nlibs = len({v[0] for v in ver.values()}) if ver else 0
        print("symbol versioning: %s" % (
            "%d versioned undefined symbols, %d providing libraries "
            "(DT_VERNEED is authoritative for this object)" % (len(ver), nlibs)
            if ver else "none (unversioned: binding is by name only)"))

        idx_of = {}
        for i, s in iter_dynsyms(elf):
            if s.name and s["st_shndx"] == "SHN_UNDEF":
                idx_of.setdefault(s.name, i)

        groups = {}
        diffs = []
        for name, bind, typ, weak in und:
            tbl, es = classify(name)
            mine = tbl
            i = idx_of.get(name)
            if ver and i in ver:
                vl = ver[i][0]
                if vl != tbl and vl not in tbl:
                    diffs.append((name, tbl, vl, ver[i][1]))
                mine = vl
            groups.setdefault(mine, []).append((name, bind, typ, es, tbl))
        order = ["libc.so", "libstdc++.so", "libm.so", "libGLESv1_CM.so",
                 "libGLESv2.so", "libGLESv1_CM.so+libGLESv2.so", "libEGL.so",
                 "libdl.so", "liblog.so", "libz.so", "libandroid.so"]
        print("\nimports by providing library:")
        tot = 0
        for g in order:
            if g in groups:
                w = sum(1 for x in groups[g] if x[1] == "STB_WEAK")
                tot += len(groups[g])
                print("  %-30s %3d%s" % (g, len(groups[g]),
                                         "  (%d weak)" % w if w else ""))
        print("  %-30s %3d" % ("TOTAL", tot))
        other = [g for g in groups if g not in order]
        if other:
            print("  UNCLASSIFIED: %s" % other)
            return 2

        for g in order:
            rows = groups.get(g)
            if not rows:
                continue
            print("\n-- %s (%d) --" % (g, len(rows)))
            for name, bind, typ, es, tbl in rows:
                print("   %-38s %-10s %-10s %s" % (name, bind, typ, es))

        if diffs:
            print("\nattribution overridden by DT_VERNEED "
                  "(table vs .gnu.version_r): %d" % len(diffs))
            for name, tbl, vl, vn in diffs:
                print("   %-30s table=%-16s verneed=%s(%s)" % (name, tbl, vl, vn))

        # ---- unversioned symbols (no DT_VERNEED entry: bound by name only) --
        if ver:
            unv = [n for n in names if idx_of.get(n) not in ver]
            print("\nunversioned (name-only) imports: %d%s" % (
                len(unv), (": " + " ".join(unv)) if unv else ""))

        # ---- GL / EGL surface (section 6) ------------------------------
        gl = [n for n in names if n.startswith("gl") and n[2:3].isupper()]
        egl = [n for n in names if n.startswith("egl")]
        es11 = [n for n in gl if classify(n)[1].startswith("ES1.1")]
        es2 = [n for n in gl if classify(n)[1].startswith("ES2")]
        com = [n for n in gl if classify(n)[1].startswith("common")]
        print("\nGL surface: %d gl* entry points = %d ES1.1-exclusive + "
              "%d ES2-exclusive + %d common;  %d egl* entry points" % (
                  len(gl), len(es11), len(es2), len(com), len(egl)))
        print("  ES1.1-exclusive: %s" % " ".join(es11))
        print("  EGL: %s" % (" ".join(egl) or "none"))

        # ---- the deliverable -------------------------------------------
        if not a.no_write:
            out = os.path.join(DOCS, "imports_needed_%s.txt" % lib.replace(".so", ""))
            os.makedirs(DOCS, exist_ok=True)
            with open(out, "w", encoding="utf-8", newline="\n") as f:
                if a.format == "gen":
                    f.write("# symbol weak(0/1) -- regenerate with "
                            "gen_imports.py --libs\n")
                    for name, bind, typ, weak in und:
                        f.write("%s %d\n" % (name, int(weak)))
                else:
                    for name in names:
                        f.write(name + "\n")
            print("\nwrote %s (%d lines, format=%s)" % (
                os.path.relpath(out), len(und), a.format))
        print()
    return 0


if __name__ == "__main__":
    sys.exit(main())
