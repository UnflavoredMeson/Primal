# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# Linux CI image. Keep the toolchain pinned to one Arch Linux Archive snapshot; the workflow image tag is pinned too.
FROM archlinux:base

ARG ARCH_SNAPSHOT=2026/11/09

RUN echo "Server = https://archive.archlinux.org/repos/${ARCH_SNAPSHOT}/\$repo/os/\$arch" > /etc/pacman.d/mirrorlist \
    && pacman -Syyuu --noconfirm --needed \
        clang compiler-rt gcc cmake ninja llvm \
        python git nodejs sdl3 \
    && pacman -Scc --noconfirm \
    && rm -rf /var/cache/pacman/pkg/* /var/lib/pacman/sync/*