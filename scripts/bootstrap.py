#!/usr/bin/env python3
"""Build pinned dependencies without changing the reference repositories."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import venv

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / ".work"
DEPS = WORK / "deps"
LOCK = json.loads((ROOT / "dependencies.lock.json").read_text())
WINDOWS = sys.platform == "win32"
TOOLS = WORK / "tools" / "venv"
BIN = TOOLS / ("Scripts" if WINDOWS else "bin")
ENV = dict(os.environ)
ENV["PATH"] = str(BIN) + os.pathsep + ENV["PATH"]


def run(args, cwd=ROOT, **kwargs):
    print("+", " ".join(map(str, args)), flush=True)
    subprocess.run(list(map(str, args)), cwd=cwd, env=ENV, check=True, **kwargs)


def tools():
    WORK.mkdir(exist_ok=True)
    if not TOOLS.exists():
        venv.create(TOOLS, with_pip=True)
    if not all((BIN / (name + (".exe" if WINDOWS else ""))).exists() for name in ["cmake", "ninja", "scons", "meson"]):
        run([BIN / ("python.exe" if WINDOWS else "python"), "-m", "pip", "install",
             "cmake==4.4.3", "ninja==1.13.2", "scons==4.11.1", "meson==1.12.0"])
    DEPS.mkdir(exist_ok=True)


def checkout(name):
    item = LOCK[name]
    target = DEPS / name
    if not target.exists():
        local = ROOT / "ref" / item.get("reference", name)
        run(["git", "clone", "--no-checkout", local if (local / ".git").exists() else item["url"], target])
        run(["git", "checkout", "--detach", item["commit"]], cwd=target)
    actual = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=target, text=True).strip()
    if actual != item["commit"]:
        raise RuntimeError(f"{target} must be at {item['commit']}; existing checkout was left untouched")
    if (target / ".gitmodules").exists():
        run(["git", "submodule", "update", "--init", "--recursive"], cwd=target)
    return target


def archive(name):
    item = LOCK[name]
    target = DEPS / item["source"]
    if target.exists():
        return target
    downloaded = DEPS / item["archive"]
    if not downloaded.exists():
        print("Downloading", item["url"], flush=True)
        with urllib.request.urlopen(item["url"]) as response, downloaded.open("wb") as output:
            shutil.copyfileobj(response, output)
    if hashlib.sha256(downloaded.read_bytes()).hexdigest() != item["sha256"]:
        raise RuntimeError(f"Checksum mismatch: {downloaded}")
    with tarfile.open(downloaded) as package:
        package.extractall(DEPS, filter="data")
    return target


def cmake(source, build, flags, jobs, install=True):
    run(["cmake", "-S", source, "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", *flags])
    run(["cmake", "--build", build, "--parallel", jobs])
    if install:
        run(["cmake", "--install", build])


def dependencies(jobs):
    cmake(archive("tbb2021"), WORK / "build/tbb2021", [
        f"-DCMAKE_INSTALL_PREFIX={DEPS / 'tbb2021'}", "-DTBB_TEST=OFF", "-DTBB_STRICT=OFF"], jobs)
    cmake(archive("usd"), WORK / "build/usd", [
        f"-DCMAKE_INSTALL_PREFIX={DEPS / 'usd'}", f"-DCMAKE_PREFIX_PATH={DEPS / 'tbb2021'}",
        "-DPXR_ENABLE_PYTHON_SUPPORT=OFF", "-DPXR_BUILD_IMAGING=OFF", "-DPXR_BUILD_USD_IMAGING=OFF",
        "-DPXR_BUILD_TESTS=OFF", "-DPXR_BUILD_EXAMPLES=OFF", "-DPXR_BUILD_TUTORIALS=OFF",
        "-DPXR_BUILD_USD_TOOLS=OFF", "-DPXR_BUILD_USD_VALIDATION=OFF", "-DPXR_BUILD_MONOLITHIC=OFF",
        "-DPXR_BUILD_EXEC=OFF"], jobs)
    cmake(archive("assimp"), WORK / "build/assimp", [
        f"-DCMAKE_INSTALL_PREFIX={DEPS / 'assimp'}", "-DASSIMP_BUILD_TESTS=OFF", "-DASSIMP_BUILD_ASSIMP_TOOLS=OFF",
        "-DASSIMP_WARNINGS_AS_ERRORS=OFF", "-DASSIMP_BUILD_ALL_IMPORTERS_BY_DEFAULT=OFF",
        "-DASSIMP_BUILD_FBX_IMPORTER=ON", "-DASSIMP_BUILD_OBJ_IMPORTER=ON", "-DASSIMP_BUILD_GLTF_IMPORTER=ON",
        "-DASSIMP_BUILD_ALL_EXPORTERS_BY_DEFAULT=OFF", "-DASSIMP_BUILD_ZLIB=ON", "-DASSIMP_BUILD_MINIZIP=ON",
        "-DUNZIP_FOUND=OFF", "-DZLIB_FOUND=OFF"], jobs)
    checkout("godot-cpp")


def patch(checkout_path, name):
    path = ROOT / "patches" / name
    if subprocess.run(["git", "apply", "--reverse", "--check", str(path)], cwd=checkout_path,
                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0:
        return
    run(["git", "apply", "--check", path], cwd=checkout_path)
    run(["git", "apply", path], cwd=checkout_path)


def godot(jobs):
    source = checkout("godot")
    patch(source, "godot-external-frame.patch")
    run(["scons", "platform=" + ("windows" if WINDOWS else "linuxbsd"), "target=editor", "arch=x86_64",
         "dev_build=no", "debug_symbols=no", "optimize=speed", "vulkan=yes", "opengl3=yes",
         # The external-frame bridge is Vulkan-only; D3D12 and AccessKit need SDKs the Linux build doesn't.
         *(["d3d12=no", "accesskit=no"] if WINDOWS else ["use_llvm=yes"]), f"-j{jobs}"], cwd=source)


def materials(source):
    destination = ROOT / "app/materials"
    for part in ["Base", "mdl"]:
        shutil.copytree(source / "src/mdl" / part, destination, dirs_exist_ok=True)
    shutil.copytree(source / "src/mdl/PACKAGE-LICENSES", destination / "PACKAGE-LICENSES", dirs_exist_ok=True)


def stage_remix_features():
    # NGX discovers its feature libraries beside libremix.so, not through its
    # linker's RUNPATH. Keep the development runtime usable like the upstream
    # packaged runtime. Atomic replacement is safe for an already-running app.
    directory = WORK / "build/remix/src/linux"
    if not directory.exists():
        return
    for feature in ["dlss", "dlssd", "dlssg"]:
        for library in (DEPS / "remix-sdk/prefix/lib").glob(f"libnvidia-ngx-{feature}.so.*"):
            target = directory / library.name
            if target.exists() and target.stat().st_size == library.stat().st_size and target.stat().st_mtime_ns == library.stat().st_mtime_ns:
                continue
            temporary = target.with_name(target.name + ".staging")
            shutil.copy2(library, temporary)
            os.replace(temporary, target)


def remix(jobs):
    source = checkout("remix")
    materials(source)
    if WINDOWS:
        raise RuntimeError("Build the Windows Remix runtime with its upstream build instructions; the shared-frame runtime patch currently targets Linux")
    patch(source, "remix-editor-frame.patch")
    patch(source, "remix-material-lifetime.patch")
    patch(source, "remix-usd-light-color.patch")
    shutil.copyfile(ROOT / "native/shared_frame.h", source / "src/linux/editor_shared_frame.h")
    sdk = DEPS / "remix-sdk"
    # The dependency script compiles the shaders, which include NRD through
    # src/dxvk/external/nrd: link it first. It points at the NRD sources the
    # script downloads, so it dangles until then.
    nrd = source / "src/dxvk/external/nrd"
    if not nrd.exists() and not nrd.is_symlink():
        nrd.parent.mkdir(parents=True, exist_ok=True)
        nrd.symlink_to(sdk / "sources/nrd", target_is_directory=True)
    run(["bash", source / "scripts-linux/build-dependencies.sh", sdk])
    build = WORK / "build/remix"
    args = ["meson", "setup"]
    if (build / "meson-private/coredata.dat").exists():
        args += ["--reconfigure"]
    saved = ENV.copy()
    ENV.update(CC="clang", CXX="clang++")
    try:
        run([*args, build, source, "-Dbuildtype=release", "-Denable_d3d9=false", "-Dwerror=true",
             "-Dlinux_native_bootstrap=false", f"-Dlinux_deps_root={sdk / 'prefix'}"])
        run(["meson", "compile", "-C", build, "-j", jobs])
        stage_remix_features()
    finally:
        ENV.clear()
        ENV.update(saved)


def openremix_library_path():
    return WORK / "build/openremix/src/native" / ("remix.dll" if WINDOWS else "libremix.so")


def openremix_deps_prefix(source):
    return Path(os.environ.get("OPENREMIX_DEPS_ROOT", source / "_work/deps/windows/prefix"))


def stage_openremix_runtime(library, source):
    """Windows has no RPATH: the runtime loads its dependencies from its own folder.

    Collect the DLL with SDL3 and the toolkit's OpenUSD/TBB libraries (the ones it
    was built against) in one place and return the staged DLL's path."""
    target = WORK / "openremix-runtime"
    target.mkdir(parents=True, exist_ok=True)
    sdl = openremix_deps_prefix(source) / "bin/SDL3.dll"
    for path in [library, sdl if sdl.is_file() else library.parent / "SDL3.dll",
                 *(DEPS / "usd/lib").glob("*.dll"), *(DEPS / "tbb2021/bin").glob("*.dll")]:
        if path.is_file(): shutil.copy2(path, target / path.name)
    shutil.copytree(DEPS / "usd/lib/usd", target / "usd", dirs_exist_ok=True)
    # DLSS is optional: the runtime looks for dlss/<version>/ beside itself, and falls back without it.
    for candidate in [os.environ.get("OPENREMIX_DLSS_DIR"), library.parent / "dlss", source / "_work/packages/windows/bin/dlss"]:
        if candidate and Path(candidate).is_dir():
            shutil.copytree(candidate, target / "dlss", dirs_exist_ok=True)
            break
    return target / library.name


def register_runtime(renderer, library):
    # One entry per renderer: registering one keeps the others.
    (ROOT / "build").mkdir(exist_ok=True)
    path = ROOT / "build/runtime_paths.json"
    try: paths = json.loads(path.read_text())
    except (OSError, ValueError): paths = {}
    paths[renderer] = str(library.resolve())
    path.write_text(json.dumps(paths) + "\n")


def register_openremix(library, source):
    if WINDOWS: library = stage_openremix_runtime(library, source)
    register_runtime("openremix", library)


def remix_plus(source):
    # Remix Plus (github.com/RemixProjGroup/dxvk-remix) as the Remix renderer: the editor
    # gets its own worker built against Remix Plus's API headers (CMake
    # REMIX_PLUS_INCLUDE_DIR, see editor) and loads the runtime's d3d9.dll in place.
    library = source / "_output/d3d9.dll"
    if not (source / "public/include/remix/remix_c.h").exists() or not library.is_file():
        raise RuntimeError(f"Expected a built Remix Plus checkout with _output/d3d9.dll: {source}")
    register_runtime("remix", library)


def wine():
    return os.environ.get("REMIX_WINE", "wine")


def remix_plus_worker(source):
    """Remix Plus's worker is a Windows program (its API headers include windows.h).

    Off Windows, cross-build it and its tests with clang-cl and the xwin Windows SDK,
    through the wrapper the runtime's own Linux builds use (DXVK_XWIN_ROOT names the
    SDK). The editor runs the worker under Wine (README, Remix Plus on Linux)."""
    compiler = source / "scripts-common/xwin/clang-cl"
    include = source / "public/include"
    if not compiler.is_file():
        raise RuntimeError(f"Expected Remix Plus's clang-cl wrapper: {compiler}")
    header = (include / "remix/remix_c.h").read_text(errors="replace")
    defines = ["/DREMIX_PLUS_API=1", "/DNOMINMAX"]
    # As CMake does for a Windows build: check the worker's struct layouts against headers that declare them.
    if all(f"}} remixapi_MaterialInfo{name}EXT;" in header for name in ["TextureTransform", "OpaqueClearCoat", "SpriteSheet"]):
        defines.append("/DREMIX_PLUS_HEADER_MATERIAL_EXTS=1")
    if "} remixapi_MaterialInfoOpaqueSkyLitParticleEXT;" in header: defines.append("/DREMIX_PLUS_HEADER_SKY_LIT_PARTICLE=1")
    if "} remixapi_MaterialInfoOpenPbrEXT;" in header: defines.append("/DREMIX_PLUS_HEADER_OPEN_PBR=1")
    objects = ROOT / "build/plus-win"
    objects.mkdir(parents=True, exist_ok=True)
    common = [compiler, "/nologo", "/std:c++17", "/EHsc", "/O2", "/MD", "/clang:-fuse-ld=lld", *defines,
              f"/I{ROOT / 'native'}", f"/I{ROOT / 'build/generated'}", f"/I{ROOT / 'build/_deps/json-src/single_include'}",
              f"/I{include}", f"/Fo{objects}/"]
    run([*common, ROOT / "native/renderer_main.cpp", ROOT / "native/channel.cpp", f"/Fe{ROOT / 'build/remix-renderer-plus.exe'}", "user32.lib"])
    run([*common, ROOT / "tests/remix_plus_submission_tests.cpp", f"/Fe{ROOT / 'build/remix_plus_submission_tests.exe'}"])


def openremix(jobs, source, library=None):
    if library:
        if not library.is_file(): raise RuntimeError(f"OpenRemix library not found: {library}")
        register_openremix(library, source)
        return
    if not (source / "public/include/remix/remix_editor_ext.h").exists():
        raise RuntimeError("Set --openremix-source to the OpenRemix checkout containing the editor/USD integration")
    build = WORK / "build/openremix"
    args = ["meson", "setup"]
    if (build / "meson-private/coredata.dat").exists(): args += ["--reconfigure"]
    compiler_files = list((WORK / "build/usd/CMakeFiles").glob("*/CMakeCXXCompiler.cmake"))
    if not compiler_files:
        raise RuntimeError("Build the OpenUSD dependency first: bootstrap.py deps")
    gnu_stl = not WINDOWS and any('set(CMAKE_CXX_COMPILER_ID "GNU")' in path.read_text() for path in compiler_files)
    saved = ENV.copy()
    # Windows: clang-cl in the Visual Studio environment, as OpenRemix's own build uses.
    ENV.update(CC="clang-cl", CXX="clang-cl") if WINDOWS else ENV.update(CC="clang", CXX="clang++")
    options = ["-Dbuildtype=release", "-Dusd=true", f"-Dusd_gnu_stl={str(gnu_stl).lower()}",
               f"-Dusd_root={DEPS / 'usd'}", f"-Dusd_tbb_root={DEPS / 'tbb2021'}",
               f"-Djson_include={ROOT / 'build/_deps/json-src/include'}"]
    if WINDOWS:
        # SDL3 and the other native dependencies come from OpenRemix's own prefix.
        prefix = openremix_deps_prefix(source)
        if not prefix.is_dir():
            raise RuntimeError(f"OpenRemix dependencies not found: {prefix}. Build OpenRemix once, or set OPENREMIX_DEPS_ROOT")
        options += [f"-Ddeps_root={prefix}", "-Duse_system_sdl=true"]
    else:
        options += ["-Dgpu_tests=true"]
    try:
        run([*args, build, source, *options])
        run(["meson", "compile", "-C", build, "-j", jobs])
        register_openremix(openremix_library_path(), source)
    finally:
        ENV.clear(); ENV.update(saved)


def editor(jobs, openremix_source=None, openremix_library=None, remix_plus_source=None):
    source = DEPS / "remix"
    if not source.exists():
        source = ROOT / "ref/dxvk-remix-gmod"
    materials(source)
    flags = [f"-DCMAKE_PREFIX_PATH={DEPS / 'usd'};{DEPS / 'tbb2021'};{DEPS / 'assimp'}",
             f"-DGODOT_CPP_DIR={DEPS / 'godot-cpp'}", f"-DREMIX_SOURCE_DIR={source}"]
    if (DEPS / "godot/thirdparty/vulkan/include").exists():
        flags += [f"-DVulkan_INCLUDE_DIR={DEPS / 'godot/thirdparty/vulkan/include'}"]
    if openremix_source: flags += [f"-DOPENREMIX_SOURCE_DIR={openremix_source.resolve()}"]
    if openremix_library: flags += [f"-DOPENREMIX_LIBRARY={openremix_library.resolve()}"]
    # Off Windows the Plus worker is cross-built instead (remix_plus_worker).
    if remix_plus_source and WINDOWS: flags += [f"-DREMIX_PLUS_INCLUDE_DIR={(remix_plus_source / 'public/include').resolve()}"]
    cmake(ROOT, ROOT / "build", flags, jobs, install=False)


def godot_binary():
    candidates = sorted((DEPS / "godot/bin").glob("godot.*editor*x86_64*"))
    candidates = [p for p in candidates if p.is_file() and (p.suffix == ".exe" if WINDOWS else os.access(p, os.X_OK))]
    if not candidates:
        raise RuntimeError("Build Godot first: python scripts/bootstrap.py godot")
    return candidates[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=["all", "deps", "godot", "remix", "openremix", "remix-plus", "editor", "test", "gpu-test", "run", "portable"], nargs="?", default="all")
    parser.add_argument("--jobs", type=int, default=min(os.cpu_count() or 4, 8))
    parser.add_argument("--openremix-source", type=Path, default=Path(os.environ.get("OPENREMIX_SOURCE_DIR", DEPS / "openremix")))
    parser.add_argument("--remix-plus-source", type=Path, default=Path(os.environ["REMIX_PLUS_SOURCE_DIR"]) if "REMIX_PLUS_SOURCE_DIR" in os.environ else None,
                        help="Built Remix Plus checkout: the Remix renderer uses its d3d9.dll and the embedded viewport")
    parser.add_argument("--openremix-library", type=Path, default=Path(os.environ["OPENREMIX_RUNTIME_PATH"]) if "OPENREMIX_RUNTIME_PATH" in os.environ else None)
    args = parser.parse_args()
    if platform.machine().lower() not in ["x86_64", "amd64"]:
        parser.error("The Remix editor currently requires x86_64")
    tools()
    if args.target == "portable":
        if WINDOWS:
            parser.error("Portable packaging currently supports Linux x86_64")
        if not (BIN / "patchelf").exists() and not shutil.which("patchelf"):
            run([BIN / "python", "-m", "pip", "install", "patchelf==0.17.2.4"])
        run([sys.executable, ROOT / "scripts/package_portable.py", "--openremix-source", args.openremix_source, "--openremix-library", args.openremix_library or openremix_library_path()])
        return
    if args.target in ["all", "test", "gpu-test"]:
        ENV["REMIX_STUDIO_SETTINGS_DIR"] = tempfile.mkdtemp(prefix="studio-test-settings-", dir=WORK)
    if args.target in ["all", "deps"]: dependencies(args.jobs)
    if args.target in ["all", "godot"]: godot(args.jobs)
    if args.target in ["all", "remix"]: remix(args.jobs)
    if args.target == "remix-plus" and not args.remix_plus_source:
        raise RuntimeError("Set --remix-plus-source to a built Remix Plus checkout")
    if args.target in ["all", "editor", "remix-plus"]: editor(args.jobs, args.openremix_source, args.openremix_library, args.remix_plus_source)
    if args.target in ["all", "remix-plus"] and args.remix_plus_source:
        if not WINDOWS: remix_plus_worker(args.remix_plus_source.resolve())
        remix_plus(args.remix_plus_source)
    if args.target in ["all", "openremix"]: openremix(args.jobs, args.openremix_source, args.openremix_library)
    if args.target in ["all", "test"]:
        run(["ctest", "--test-dir", ROOT / "build", "--output-on-failure"])
        # The cross-built Plus worker's tests are a Windows program: ctest does not know them.
        if not WINDOWS and (ROOT / "build/remix_plus_submission_tests.exe").exists() and shutil.which(wine()):
            saved = ENV.get("WINEDEBUG")
            ENV.setdefault("WINEDEBUG", "-all")
            try: run([wine(), ROOT / "build/remix_plus_submission_tests.exe"])
            finally:
                if saved is None: ENV.pop("WINEDEBUG", None)
        # A fresh checkout has no .godot folder: Godot loads the editor's
        # GDExtension only once an import has listed it there.
        if not (ROOT / "app/.godot/extension_list.cfg").exists():
            run([godot_binary(), "--headless", "--path", ROOT / "app", "--import"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/large_scene_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/ingestion_smoke.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/drop_ingestion_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/mesh_revert_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/skinned_capture_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/skeleton_overlay_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/layout_geometry_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/layer_panel_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/camera_controls_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/transform_gizmo_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/keyboard_transform_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/surface_placement_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/asset_catalog_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/project_sessions_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/renderer_transport_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/render_settings_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/game_link_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/parent_picker_test.gd"])
        run([godot_binary(), "--headless", "--path", ROOT / "app", "--script", "res://tests/logic_editor_test.gd"])
    if args.target == "gpu-test":
        stage_remix_features()
        run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/capture_categories_smoke.gd"])
        run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/alpha_smoke.gd"])
        run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/render_settings_ui_smoke.gd"])
        run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/keyboard_transform_ui_smoke.gd"])
        run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/light_guides_smoke.gd"])
        run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/light_updates_smoke.gd"])
        run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/light_placement_smoke.gd"])
        run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/placement_ui_smoke.gd"])
        run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/multiple_captures_ui_smoke.gd"])
        run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/project_session_ui_smoke.gd"])
        run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/authoring_ui_smoke.gd"])
        run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/layout_view_smoke.gd"])
        run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/gpu_smoke.gd"])
        run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/capture_textures_smoke.gd"])
        # Remix Plus in the viewport, where its worker and runtime are set up (bootstrap.py remix-plus).
        plus_worker = ROOT / ("build/remix-renderer-plus.exe")
        try: plus_runtime = json.loads((ROOT / "build/runtime_paths.json").read_text()).get("remix", "")
        except (OSError, ValueError): plus_runtime = ""
        if plus_worker.exists() and plus_runtime.lower().endswith(".dll") and (WINDOWS or shutil.which(wine())):
            run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/remix_plus_viewport_smoke.gd"])
            run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/remix_plus_handover_stress.gd"])
        if not WINDOWS:
            if args.openremix_library: ENV["OPENREMIX_RUNTIME_PATH"] = str(args.openremix_library.resolve())
            run([godot_binary(), "--gpu-validation", "--gpu-abort", "--path", ROOT / "app", "--script", "res://tests/openremix_smoke.gd"])
            run([godot_binary(), "--path", ROOT / "app", "--script", "res://tests/light_updates_smoke.gd", "--", "--openremix"])
    if args.target == "run":
        stage_remix_features()
        run([godot_binary(), "--path", ROOT / "app"])


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, subprocess.CalledProcessError) as error:
        print(error, file=sys.stderr)
        sys.exit(1)
