# M9 output configuration client

Link the installed Compositor target. Check OutputSnapshot.supportsConfiguration
after each replacement. Version 1 supplies positions and version 2 adds pointer
queries. Version 3 supplies DisplayMode values, current state and ownsPreview.
No Wayland support or a missing private global leaves the feature unavailable.

Submit one OutputConfiguration in snapshot order per output. Use the same
generation, positive mode IDs from that output only, and scale in 120ths.
Zero in either field preserves the current value. Discard mode IDs on snapshot
replacement. A hardware failure reports a failed preview, while degraded
recovery requires reading the replacement state. Finish a preview with the
new generation. The compositor enforces its deadline.

Run the installed consumer with Wayland enabled and disabled. The headless
probe binds all three versions, compares two observers, and verifies preview
ownership, rollback, persistence and workspace geometry.
