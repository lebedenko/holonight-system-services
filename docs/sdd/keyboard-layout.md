# Desktop keyboard configuration client

The installed Compositor component exports KeyboardLayout. Its Wayland client
binds holonight_keyboard_layout_v1 when advertised. Generation zero indicates
an unavailable capability. A request carries the generation, ordered layout
and variant lists, default index, XKB group option and scope.

A successful configuration request broadcasts the new snapshot before returning success.
Failures leave the previous generation valid. A client that submitted an old
generation can use its latest snapshot to resolve the conflict. Loss of the
global clears availability and completes outstanding requests as denied.

Version 2 adds selectLayout. Check canSelect before requesting a runtime
group change. The compositor checks the snapshot generation and the group's
XKB name because the Shell observes seat events on a separate connection.
Each request receives one result. Selecting a group leaves the snapshot intact.

The installed consumer verifies linking without a Wayland session.
The keyboard_layout_smoke executable exercises competing clients, failure,
restart and absence of the global under the umbrella's isolated launcher.
