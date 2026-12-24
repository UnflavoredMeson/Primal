# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# Build image for the Linux CI jobs (.forgejo/workflows/linux.yml). See README.md in this directory for publishing.
#
# Keep the toolchain pinned to one Arch Linux Archive snapshot: a compiler update can add warnings under -Werror or
# clang-tidy.
FROM archlinux:base

# Snapshot date (YYYY/MM/DD) of https://archive.archlinux.org/repos/.
ARG ARCH_SNAPSHOT=2026/11/09

# -Syyuu also downgrades packages in the base image that are newer than the snapshot.
RUN echo "Server = https://archive.archlinux.org/repos/${ARCH_SNAPSHOT}/\$repo/os/\$arch" > /etc/pacman.d/mirrorlist \
    && pacman -Syyuu --noconfirm --needed \
        # C++ toolchains, CMake/Ninja, and clang tools used by the build and tidy jobs
        clang compiler-rt gcc cmake ninja llvm \
        # Engine dependencies and DXC/SPIR-V validation for the shader pipeline; lavapipe, the validation layers and
        # the X server (xvfb-run) for the graphics tests
        freetype2 sdl3 vulkan-headers vulkan-icd-loader vulkan-swrast vulkan-validation-layers xorg-server-xvfb \
        directx-shader-compiler spirv-tools \
        # Python checks, Git-based source enumeration, and JavaScript workflow actions
        python git nodejs \
    && pacman -Scc --noconfirm \
    && rm -rf /var/cache/pacman/pkg/* /var/lib/pacman/sync/*