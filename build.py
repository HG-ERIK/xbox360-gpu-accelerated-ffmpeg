"""Builds everything with the Xbox 360 SDK (XDK) compiler.

    python build.py            FFmpeg libraries, shaders, x360hw.lib, player.xex, bench.xex
    python build.py ffmpeg     only the FFmpeg libraries

Environment: XEDK (default: the SDK's install folder). Output goes to build/.
"""
import concurrent.futures
import glob
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(ROOT, "build")
FFMPEG = os.path.join(ROOT, "ffmpeg")
XEDK = os.environ.get("XEDK", r"C:\Program Files (x86)\Microsoft Xbox 360 SDK")
JUL12 = os.path.join(XEDK, "TechPreview", "Jul12Compiler")
BIN = os.path.join(JUL12, "bin", "win32")
CL, LIB, LINK = (os.path.join(BIN, n + ".exe") for n in ("cl", "lib", "link"))
IMAGEXEX = os.path.join(XEDK, "bin", "win32", "imagexex.exe")
FXC = os.path.join(XEDK, "bin", "win32", "fxc.exe")

ENV = dict(os.environ)
ENV["PATH"] = os.pathsep.join([BIN, os.path.join(XEDK, "bin", "win32"), ENV["PATH"]])
ENV["INCLUDE"] = os.pathsep.join([os.path.join(JUL12, "include", "xbox"), os.path.join(XEDK, "include", "xbox")])
ENV["LIB"] = os.pathsep.join([os.path.join(JUL12, "lib", "xbox"), os.path.join(XEDK, "lib", "xbox")])

FF_COMMON = ["/nologo", "/c", "/Ox", "/Ou", "/Oc", "/Oi", "/GF", "/Gy", "/MT", "/W3", "/wd4305", "/TC",
             "/D", "WIN32", "/D", "NDEBUG", "/D", "_WINDOWS", "/D", "_XBOX"]
FF_LIBS = {   # name: (Visual Studio project of XBMC-360's FFmpeg, include dirs, forced includes, defines)
    "pthreads": ("pthreads/pthreads.vcxproj", ["../external/pthreads/"], [], ["HAVE_CONFIG_H", "PTW32_STATIC_LIB", "_LIB"]),
    "zlib": ("external/zlib/zlib.vcxproj", ["."], [], []),
    "avutil": ("libavutil/libavutil.vcxproj", [r"..\external\include", r"..\.."], ["config.h"], ["HAVE_AV_CONFIG_H"]),
    "avcodec": ("libavcodec/libavcodec.vcxproj", [r"..\..", r"..\external\zlib", r"..\external\include"],
                [r"libavutil/intmath.h", "config.h"], ["HAVE_AV_CONFIG_H"]),
    "avformat": ("libavformat/libavformat.vcxproj", [r"..\..", r"..\external\zlib", r"..\external\include"], ["config.h"], ["HAVE_AV_CONFIG_H"]),
    "swresample": ("libswresample/libswresample.vcxproj", [r"..\..", r"..\external\include"], ["config.h"], ["HAVE_AV_CONFIG_H"]),
    "swscale": ("libswscale/libswscale.vcxproj", [r"..\..", r"..\external\include"], ["config.h"], ["HAVE_AV_CONFIG_H"]),
}
APP = ["/nologo", "/c", "/O2", "/Oi", "/GF", "/Gy", "/MT", "/GR-", "/W3", "/wd4996", "/TP", "/D", "NDEBUG", "/D", "__STDC_CONSTANT_MACROS",
       "/D", "_XBOX", "/I", os.path.join(ROOT, "src"), "/I", FFMPEG,
       "/I", os.path.join(FFMPEG, "vcproj", "external", "include"), "/I", os.path.join(FFMPEG, "xbox")]
SDK_LIBS = ["xapilib.lib", "d3d9.lib", "d3dx9.lib", "xgraphics.lib", "xboxkrnl.lib", "xnet.lib", "xinput2.lib"]


def run(cmd, cwd=None):
    r = subprocess.run(cmd, env=ENV, capture_output=True, text=True, errors="replace", cwd=cwd)
    return r.returncode, r.stdout + r.stderr


def compile_all(jobs):
    """jobs: (source, object, flags). Compiles what is older than its source; False if any failed."""
    def one(job):
        src, obj, flags = job
        if os.path.exists(obj) and os.path.getmtime(obj) >= os.path.getmtime(src):
            return src, 0, ""
        rc, out = run([CL] + flags + [src, "/Fo" + obj], cwd=os.path.dirname(obj))
        if rc and os.path.exists(obj):
            try:
                os.remove(obj)
            except OSError:
                pass
        return src, rc, out
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count()) as pool:
        for src, rc, out in pool.map(one, jobs):
            if rc:
                failed += 1
                print("FAILED " + os.path.relpath(src, ROOT))
                print("\n".join(l for l in out.splitlines() if "error" in l.lower())[:3000])
    return failed == 0


def clean_if_changed(obj_dir, flags, headers):
    """Removes the objects when the flags or a header changed since the last build of obj_dir."""
    os.makedirs(obj_dir, exist_ok=True)
    stamp = os.path.join(obj_dir, "flags.txt")
    signature = json.dumps([CL, flags, ENV["INCLUDE"], [(p, os.path.getmtime(p)) for p in sorted(headers)]])
    if not os.path.exists(stamp) or open(stamp).read() != signature:
        for f in glob.glob(os.path.join(obj_dir, "*.obj")):
            os.remove(f)
        with open(stamp, "w") as f:
            f.write(signature)


def make_lib(name, objs):
    lib = os.path.join(OUT, name + ".lib")
    rsp = lib + ".rsp"
    with open(rsp, "w") as f:
        f.write("\n".join('"%s"' % o for o in objs))
    rc, out = run([LIB, "/nologo", "/OUT:" + lib, "@" + rsp])
    if rc:
        print(out)
        return None
    print("  -> %s (%d KB)" % (os.path.relpath(lib, ROOT), os.path.getsize(lib) // 1024))
    return lib


def ffmpeg_lib(name):
    proj, incs, forced, defines = FF_LIBS[name]
    proj_path = os.path.join(FFMPEG, "vcproj", proj)
    proj_dir = os.path.dirname(proj_path)
    flags = list(FF_COMMON)
    for inc in incs:
        flags += ["/I", os.path.normpath(os.path.join(proj_dir, inc))]
    flags += ["/FI" + f for f in forced]
    for d in defines:
        flags += ["/D", d]
    sources = [os.path.normpath(os.path.join(proj_dir, s)) for s in
               re.findall(r'<ClCompile Include="([^"]+)"', open(proj_path, encoding="utf-8", errors="replace").read())
               if s.lower().endswith(".c")]
    sources = list(dict.fromkeys(sources))      # the project lists some files twice
    if name == "avcodec":
        flags += ["/I", os.path.join(FFMPEG, "xbox")]
        sources.append(os.path.join(FFMPEG, "xbox", "h264_vmx.c"))
    if name == "pthreads":
        sources.append(os.path.join(FFMPEG, "xbox", "xbdm_stubs.c"))
    obj_dir = os.path.join(OUT, "ffmpeg", name)
    clean_if_changed(obj_dir, flags, glob.glob(os.path.join(FFMPEG, "**", "*.h"), recursive=True))
    jobs = [(s, os.path.join(obj_dir, os.path.splitext(os.path.relpath(s, FFMPEG))[0].replace("\\", "_") + ".obj"),
             flags) for s in sources]
    ok = compile_all(jobs)
    print("%s: %d sources%s" % (name, len(jobs), "" if ok else ", FAILED"))
    return ok and make_lib(name, [j[1] for j in jobs])


def shaders():
    """Compiles src/shaders/*.hlsl (vertex shaders with memexport) into headers next to them. The decoder shaders
    and their MBAFF variants come from tools/gen_decode_shaders.py, run when its output is missing or older."""
    gen = os.path.join(ROOT, "tools", "gen_decode_shaders.py")
    probe = os.path.join(ROOT, "src", "shaders", "dec_mc_luma0_f.h")
    if not os.path.exists(probe) or os.path.getmtime(probe) < os.path.getmtime(gen):
        rc, out = run([sys.executable, gen])
        if rc:
            print("FAILED gen_decode_shaders\n" + out[-2000:])
            return False
    ok = True
    for hlsl in glob.glob(os.path.join(ROOT, "src", "shaders", "*.hlsl")):
        name = os.path.splitext(os.path.basename(hlsl))[0]
        h = os.path.splitext(hlsl)[0] + ".h"
        if os.path.exists(h) and os.path.getmtime(h) >= os.path.getmtime(hlsl):
            continue
        rc, out = run([FXC, "/nologo", "/T", "vs_3_0", "/Vn", "g_vs_" + name, "/Fh", h, hlsl])
        if rc:
            print("FAILED " + name + "\n" + out[-2000:])
            ok = False
    return ok


def x360hw_lib():
    obj_dir = os.path.join(OUT, "x360hw")
    headers = glob.glob(os.path.join(ROOT, "src", "*.h")) + glob.glob(os.path.join(ROOT, "src", "shaders", "*.h"))
    clean_if_changed(obj_dir, APP, headers)
    jobs = [(s, os.path.join(obj_dir, os.path.splitext(os.path.basename(s))[0] + ".obj"), APP)
            for s in glob.glob(os.path.join(ROOT, "src", "*.cpp"))]
    return compile_all(jobs) and make_lib("x360hw", [j[1] for j in jobs])


def xex(name, sources):
    obj_dir = os.path.join(OUT, name)
    clean_if_changed(obj_dir, APP, glob.glob(os.path.join(ROOT, "src", "*.h"))
                     + glob.glob(os.path.join(ROOT, "examples", "common", "*.h")))
    jobs = [(s, os.path.join(obj_dir, os.path.splitext(os.path.basename(s))[0] + ".obj"), APP) for s in sources]
    if not compile_all(jobs):
        return False
    libs = [os.path.join(OUT, n + ".lib") for n in ("x360hw", "avformat", "avcodec", "swresample", "swscale", "avutil", "zlib", "pthreads")]
    exe = os.path.join(OUT, name + ".exe")
    rsp = exe + ".rsp"
    with open(rsp, "w") as f:
        f.write("\n".join('"%s"' % o for o in [j[1] for j in jobs] + libs + SDK_LIBS))
    rc, out = run([LINK, "/nologo", "/XEX:NO", "/OUT:" + exe, "/OPT:REF", "/OPT:ICF", "/STACK:524288", "/MAP:" + os.path.splitext(exe)[0] + ".map", "@" + rsp])
    if rc:
        print(out[-3000:])
        return False
    out_xex = os.path.join(OUT, name + ".xex")
    rc, out = run([IMAGEXEX, "/nologo", "/config:" + os.path.join(ROOT, "xex.xml"), "/out:" + out_xex, exe])
    if rc:
        print(out[-3000:])
        return False
    print("  -> %s (%d KB)" % (os.path.relpath(out_xex, ROOT), os.path.getsize(out_xex) // 1024))
    return True


def main():
    os.makedirs(OUT, exist_ok=True)
    what = sys.argv[1:] or ["all"]
    ok = all([ffmpeg_lib(n) for n in FF_LIBS])
    if ok and "ffmpeg" not in what:
        ok = (shaders() and x360hw_lib()
              and xex("player", [os.path.join(ROOT, "examples", "player", "main.cpp")])
              and xex("bench", [os.path.join(ROOT, "bench", "bench.cpp")]))
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
