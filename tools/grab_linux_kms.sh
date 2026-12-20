#!/bin/sh
# Screenshot a Linux machine's real display from the GPU (KMS), as root. Works at the
# login screen and on Wayland, where desktop screenshot tools need a logged-in session.
#   sudo tools/grab_linux_kms.sh out.png [/dev/dri/cardN]
# Needs ffmpeg. Tiled GPU buffers (NVIDIA, most AMD) are un-tiled through Vulkan; a linear
# buffer is downloaded directly. A blanked display has no framebuffer: wake it first
# (e.g. hidkvm.py moverel 5 0).
set -eu
out=${1:?usage: grab_linux_kms.sh out.png [/dev/dri/cardN]}
cards=${2:-$(ls /dev/dri/card* 2>/dev/null)}
for c in $cards; do
  for vf in "hwmap=derive_device=vulkan,hwdownload,format=bgr0" "hwdownload,format=bgr0"; do
    if ffmpeg -hide_banner -loglevel error -y -init_hw_device vulkan=vk:0 -filter_hw_device vk \
         -device "$c" -f kmsgrab -i - -frames:v 1 -update 1 -vf "$vf" "$out" 2>/dev/null; then
      echo "$out from $c"; exit 0
    fi
  done
done
echo "no capturable display (blanked, or no ffmpeg/kmsgrab)" >&2; exit 1
