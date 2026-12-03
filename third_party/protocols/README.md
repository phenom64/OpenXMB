# Vendored Wayland protocol descriptions

`wlr-layer-shell-unstable-v1.xml` is taken from
https://gitlab.freedesktop.org/wlroots/wlr-protocols (unstable/). The only change is renaming the `get_layer_surface` argument `namespace` to
`name_space` (a C++ keyword in the generated client header; argument names do
not appear on the wire). Its licence
text is the `<copyright>` element at the top of the file. It is not shipped by
`wayland-protocols`, so it is vendored here; `wayland-scanner` turns it into the
client glue for the Wayland in-game overlay (see `cmake/WaylandOverlay.cmake`).

`xdg-shell`, `viewporter` and (optionally) `fractional-scale-v1` come from the
system `wayland-protocols` package.
