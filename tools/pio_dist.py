# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#
# PlatformIO post-build script: copies the firmware images to dist/.
#
#   dist/M5MIDIPlay-<env>-<version>.bin         app image only (for launchers / OTA)
#   dist/M5MIDIPlay-<env>-<version>-merged.bin  bootloader + partitions + app, flash at 0x0
#
# The merged image is written with the esptool that the platform ships. Older versions of
# the same board's images are removed from dist/ once the new ones are written.

import os
import re
import shutil

Import("env")  # noqa: F821  (provided by SCons)

PROJECT = "M5MIDIPlay"


def _version():
    for flag in env.get("CPPDEFINES", []):  # noqa: F821
        if isinstance(flag, (tuple, list)) and flag[0] == "M5MP_VERSION":
            return re.sub(r'[^0-9A-Za-z.\-]', "", str(flag[1]))
    return "dev"


def _dist(source, target, env):
    project_dir = env.subst("$PROJECT_DIR")
    build_dir = env.subst("$BUILD_DIR")
    dist_dir = os.path.join(project_dir, "dist")
    os.makedirs(dist_dir, exist_ok=True)

    name = "%s-%s-%s" % (PROJECT, env.subst("$PIOENV"), _version())
    app_bin = os.path.join(build_dir, "firmware.bin")
    app_out = os.path.join(dist_dir, name + ".bin")
    shutil.copyfile(app_bin, app_out)
    # Symbols for decoding crash backtraces of exactly this build (xtensa addr2line).
    shutil.copyfile(os.path.join(build_dir, "firmware.elf"), os.path.join(dist_dir, name + ".elf"))

    images = [(off, env.subst(path)) for off, path in env.get("FLASH_EXTRA_IMAGES", [])]
    images.append((env.subst("$ESP32_APP_OFFSET"), app_bin))
    merged_out = os.path.join(dist_dir, name + "-merged.bin")
    mcu = env.BoardConfig().get("build.mcu", "esp32")
    flash_size = env.BoardConfig().get("upload.flash_size", "4MB")

    args = ["--chip", mcu, "merge-bin", "-o", merged_out, "--flash-size", flash_size]
    for off, path in images:
        args += [off, path]
    cmd = '"%s" %s' % (env.subst("$OBJCOPY"), " ".join('"%s"' % a for a in args))
    if env.Execute(cmd):
        print("Merged image failed")
        return 1

    print("App image:    %s" % app_out)
    print("Merged image: %s (flash at 0x0)" % merged_out)
    _remove_old(dist_dir, env.subst("$PIOENV"), name)
    return 0


def _remove_old(dist_dir, pioenv, keep):
    # Only once the new images are written: older versions of this board's images go.
    # The version must start with a digit (or be "dev"), so another env whose name merely
    # starts with this one (e.g. "fire-x" for "fire") is never matched.
    pattern = re.compile(r"^%s-%s-(\d[^-]*|dev)(-merged)?\.(bin|elf)$" % (re.escape(PROJECT), re.escape(pioenv)))
    for f in sorted(os.listdir(dist_dir)):
        m = pattern.match(f)
        if m and not f.startswith(keep + ".") and not f.startswith(keep + "-merged."):
            os.remove(os.path.join(dist_dir, f))
            print("Removed old:  %s" % f)


env.AddPostAction("$BUILD_DIR/firmware.bin", _dist)  # noqa: F821
