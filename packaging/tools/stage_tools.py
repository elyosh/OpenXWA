"""Makes the folder of the tools package for one platform: the steps that are the same on every platform.

    python3 stage_tools.py stage --platform PLATFORM --out DIR --program FILE... [--library FILE]...
                                 --shaders DIR --shader-suffix SUFFIX... [--license NAME=FILE]...
    python3 stage_tools.py addon --platform PLATFORM --package DIR [--library NAME]...
    python3 stage_tools.py refresh-addon --package DIR

PLATFORM is linux-x64, windows-x64 or macos-arm64, as for package_addon.py.

`stage` makes DIR, which must not exist, with:
- the programs at the top: the game build's tools, and the cooker and opt2gltf;
- the libraries in lib/, or at the top on Windows, where a program only finds its DLLs next to it;
- the shaders with the given suffixes in shaders/;
- networks/: the weights files of the networks that the programs use. The programs look for them there
  (aeron/tools/cnn/cnn.h);
- resources/: the folders of OpenXWA's resources that xwa_mod_import reads. It looks for them there
  (tools/mod_importer/cli/main.c);
- licenses/: the licences of the third-party code in the programs, and each --license (SDL3, zstd and,
  on Windows, the MinGW runtime);
- README.md, from PACKAGE-README.md.

After `stage`, the platform's build sets the library paths and strips the programs. Then `addon` makes
the Blender add-on in blender/ with package_addon.py. It uses the package's own cooker and opt2gltf and
each --library they load (SDL), so the add-on gets the same files as the package.

`refresh-addon` replaces the add-on's copies in bin/ with the package's current files, and keeps the
add-on's other entries as they are. The macOS signing job runs it after signing the programs again.
"""

import argparse
import os
import shutil
import subprocess
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", ".."))
AERON = os.path.join(REPO, "aeron")
THIRD_PARTY = os.path.join(AERON, "third_party")
PACKAGE_ADDON = os.path.join(AERON, "tools", "gltf_cook", "package_addon.py")
PLATFORMS = ("linux-x64", "windows-x64", "macos-arm64")

# The licences of the third-party code that the programs include, found from their symbols. Some of
# it comes through aeron's runtime, such as OpenAL Soft's HRTF data and Dear ImGui.
LICENSES = {
    "bc7enc": "bc7enc/LICENSE",
    "bcdec": "bcdec/LICENSE",
    "cgltf": "cgltf/LICENSE",
    "cJSON": "cjson/LICENSE",
    "Dear-ImGui": "imgui/LICENSE.txt",
    "FidelityFX-FSR3": "fidelityfx-fsr3/LICENSE.txt",
    "ISPC-Texture-Compressor": "ispc_texcomp/LICENSE",
    "libyaml": "libyaml/License",
    "lzma": "lzma/LICENSE",
    "meshoptimizer": "meshoptimizer/LICENSE.md",
    "mikktspace": "mikktspace/LICENSE",
    "Open-Image-Denoise": "oidn-weights/LICENSE.Apache-2.0.txt",
    "OpenAL-Soft-HRTF": "openal-soft-hrtf/LICENSE.Apache-2.0.txt",
    "stb": "stb/LICENSE",
    "tinyexr": "tinyexr/LICENSE",
    "xatlas": "xatlas/LICENSE",
    "xxhash": "xxhash/LICENSE",
}


# Lists the weights files that the programs load, from the aeron folder. The light bakes of the cooker
# and of xwa_mod_import use the denoiser's. xwa_mod_import also restores textures.
NETWORKS = ["third_party/oidn-weights/rtlightmap_hdr.tza", "tools/texture_restore/texture_restore.tza"]

# Lists the folders of OpenXWA's resources folder that xwa_mod_import reads. The build copies the same
# folders beside the program (CMakeLists.txt).
IMPORTER_RESOURCES = ["assets/fonts", "remaster"]


def copy_into(path, folder):
    """Copies a file into folder, keeping its permissions. A symbolic link is copied as the file it points
    to."""
    if not os.path.isfile(path):
        raise SystemExit("no such file: " + path)
    os.makedirs(folder, exist_ok=True)
    return shutil.copy2(path, os.path.join(folder, os.path.basename(path)))


def library_folder(package, platform):
    return package if platform == "windows-x64" else os.path.join(package, "lib")


def stage(args):
    if os.path.exists(args.out):
        raise SystemExit("the package folder already exists: " + args.out)
    licenses = {name: os.path.join(THIRD_PARTY, path) for name, path in LICENSES.items()}
    for entry in args.license:
        name, separator, path = entry.partition("=")
        if not separator or not name:
            raise SystemExit("--license takes NAME=FILE")
        licenses[name] = path

    for path in args.program:
        copy_into(path, args.out)
    for path in args.library:
        copy_into(path, library_folder(args.out, args.platform))

    shaders = sorted(name for name in os.listdir(args.shaders) if name.endswith(tuple(args.shader_suffix)))
    if not shaders:
        raise SystemExit("no shaders ending in {} in {}".format(", ".join(args.shader_suffix), args.shaders))
    for name in shaders:
        copy_into(os.path.join(args.shaders, name), os.path.join(args.out, "shaders"))
    for path in NETWORKS:
        copy_into(os.path.join(AERON, path), os.path.join(args.out, "networks"))
    for path in IMPORTER_RESOURCES:
        source = os.path.join(REPO, "resources", path)
        if not os.path.isdir(source):
            raise SystemExit("no such folder: " + source)
        shutil.copytree(source, os.path.join(args.out, "resources", path))

    license_folder = os.path.join(args.out, "licenses")
    os.makedirs(license_folder)
    for name, path in sorted(licenses.items()):
        if not os.path.isfile(path):
            raise SystemExit("no such licence file: " + path)
        shutil.copyfile(path, os.path.join(license_folder, name + ".txt"))
    shutil.copyfile(os.path.join(HERE, "PACKAGE-README.md"), os.path.join(args.out, "README.md"))


def addon(args):
    exe = ".exe" if args.platform == "windows-x64" else ""
    command = [sys.executable, PACKAGE_ADDON, "--platform", args.platform,
               "--cooker", os.path.join(args.package, "aeron_gltf_cook" + exe),
               "--opt2gltf", os.path.join(args.package, "opt2gltf" + exe),
               "--out", os.path.join(args.package, "blender")]
    for name in args.library:
        command += ["--library", os.path.join(library_folder(args.package, args.platform), name)]
    # The add-on's programs link zstd and load SDL.
    for name in ("zstd", "SDL3"):
        command += ["--license", "{}={}".format(name, os.path.join(args.package, "licenses", name + ".txt"))]
    subprocess.run(command, check=True, stdout=subprocess.DEVNULL)


def refresh_addon(args):
    folder = os.path.join(args.package, "blender")
    packages = [name for name in sorted(os.listdir(folder)) if name.endswith(".zip")]
    if not packages:
        raise SystemExit("no add-on package in " + folder)
    for name in packages:
        path = os.path.join(folder, name)
        refreshed = path + ".new"
        with zipfile.ZipFile(path) as old, zipfile.ZipFile(refreshed, "w") as new:
            for info in old.infolist():
                data = old.read(info)
                if info.filename.startswith("bin/"):
                    base = info.filename[len("bin/"):]
                    candidates = (os.path.join(args.package, base), os.path.join(args.package, "lib", base))
                    current = [p for p in candidates if os.path.isfile(p)]
                    if not current:
                        raise SystemExit("the package has no " + base + " for " + name)
                    with open(current[0], "rb") as stream:
                        data = stream.read()
                new.writestr(info, data)
        os.replace(refreshed, path)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    steps = parser.add_subparsers(dest="step", required=True)

    stage_parser = steps.add_parser("stage", help="make the package folder, without the add-on")
    stage_parser.add_argument("--platform", required=True, choices=PLATFORMS)
    stage_parser.add_argument("--out", required=True, help="the package folder to make")
    stage_parser.add_argument("--program", action="append", required=True,
                              help="a program to ship (repeatable)")
    stage_parser.add_argument("--library", action="append", default=[],
                              help="a library the programs load (repeatable)")
    stage_parser.add_argument("--shaders", required=True, help="the build's shader folder")
    stage_parser.add_argument("--shader-suffix", action="append", required=True,
                              help="the suffix of the shaders to ship, such as .spv (repeatable)")
    stage_parser.add_argument("--license", action="append", default=[], metavar="NAME=FILE",
                              help="another licence, such as SDL3's (repeatable)")

    addon_parser = steps.add_parser("addon", help="make the Blender add-on in the package's blender/")
    addon_parser.add_argument("--platform", required=True, choices=PLATFORMS)
    addon_parser.add_argument("--package", required=True, help="the package folder")
    addon_parser.add_argument("--library", action="append", default=[], metavar="NAME",
                              help="a library in the package that the cooker and opt2gltf load (repeatable)")

    refresh_parser = steps.add_parser("refresh-addon", help="put the package's files in the add-on's bin/")
    refresh_parser.add_argument("--package", required=True, help="the package folder")

    args = parser.parse_args()
    {"stage": stage, "addon": addon, "refresh-addon": refresh_addon}[args.step](args)


if __name__ == "__main__":
    main()
