# Optional output arrangement

The independent OutputArrangement QObject keeps the compositor backend ABI
and workspace membership protocol unchanged. Link HoloNightSystem::Compositor
and create an instance on the GUI thread. A null object or unavailable
capability means the application must hide arrangement controls.

The private Wayland extension accumulates connector, description and logical
geometry until done, then replaces the entire snapshot. Submit positions in
snapshot order. Confirmation and rollback require the preview snapshot's
generation. Results precede updated snapshots. Every observer sees the busy
flag, but only the submitting object receives transaction results. Destroying
that object releases its preview. Capability loss clears the snapshot.

Shell uses requestPointerOutput to resolve shortcuts. Version 2 returns one
connector per query in order. Older versions report an empty connector so
callers can use their existing fallback. Queries do not modify the layout
generation or create a pointer motion subscription.

The install consumer checks the public API without Wayland headers. The
output_layout_smoke client exercises two independent resources, rejection,
rollback, workspace geometry and restart through the umbrella smoke script.
