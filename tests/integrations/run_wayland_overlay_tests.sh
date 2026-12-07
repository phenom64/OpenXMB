#!/bin/bash
# Starts a headless wlroots compositor (sway) with a private XDG_RUNTIME_DIR and
# runs the overlay test against it. OPENXMB_WAYLAND_TEST_BINARY and OPENXMB_SWAY
# are provided by CTest. Optional OPENXMB_WAYLAND_NO_LAYER_SHELL_COMPOSITOR
# (e.g. weston) additionally checks the GNOME-like "no layer-shell" fallback.
set -u
test_binary=${OPENXMB_WAYLAND_TEST_BINARY:?}
sway=${OPENXMB_SWAY:-sway}
dir=$(mktemp -d)
chmod 700 "$dir"
export XDG_RUNTIME_DIR=$dir
pids=()
cleanup() { for pid in "${pids[@]}"; do kill "$pid" 2>/dev/null; done; wait 2>/dev/null; rm -rf "$dir"; }
trap cleanup EXIT

wait_socket() {  # prints the socket name
  for _ in $(seq 100); do
    for socket in "$dir"/wayland-* "$dir"/wl-*; do
      [[ -S $socket && $socket != *.lock ]] && { basename "$socket"; return 0; }
    done
    sleep 0.1
  done
  return 1
}

echo 'output * mode 1280x720' > "$dir/sway.conf"
WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman \
  "$sway" -d -c "$dir/sway.conf" > "$dir/sway.log" 2>&1 &
pids+=($!)
socket=$(wait_socket) || { echo "sway did not create a Wayland socket"; cat "$dir/sway.log"; exit 1; }
export WAYLAND_DISPLAY=$socket
env -u DISPLAY XDG_SESSION_TYPE=wayland "$test_binary" present || { status=$?; echo "--- sway log"; tail -40 "$dir/sway.log"; exit $status; }
if [[ -n ${OPENXMB_WAYLAND_INPUT_TEST_BINARY:-} ]]; then
  env -u DISPLAY XDG_SESSION_TYPE=wayland "$OPENXMB_WAYLAND_INPUT_TEST_BINARY" || { status=$?; echo "--- sway log"; tail -40 "$dir/sway.log"; exit $status; }
fi
# The compositor must have seen our layer surface (wlroots debug log).
if grep -qi 'openxmb' "$dir/sway.log"; then
  echo "sway log confirms the layer surface:"; grep -i 'openxmb' "$dir/sway.log" | head -3
else
  echo "warning: sway log has no openxmb layer-surface line"
fi
kill "${pids[0]}" 2>/dev/null; wait "${pids[0]}" 2>/dev/null; pids=()
rm -f "$dir"/wayland-* "$dir"/wl-*

if [[ -n ${OPENXMB_WAYLAND_NO_LAYER_SHELL_COMPOSITOR:-} ]]; then
  "$OPENXMB_WAYLAND_NO_LAYER_SHELL_COMPOSITOR" --backend=headless --shell=kiosk --socket=wl-nolayer --width=1280 --height=720 \
    > "$dir/weston.log" 2>&1 &
  pids+=($!)
  socket=$(wait_socket) || { echo "second compositor did not start"; cat "$dir/weston.log"; exit 1; }
  export WAYLAND_DISPLAY=$socket
  env -u DISPLAY XDG_SESSION_TYPE=wayland "$test_binary" absent || { status=$?; tail -20 "$dir/weston.log"; exit $status; }
fi
