# Audio inventory and routes

Audio remains an independent libpulse client. Card subscriptions publish profiles and ports even when a profile
creates no capture endpoint. The endpoint model preserves the existing roles and adds the physical bus, connector,
card ID, port type, availability, monitor name, stereo test support and shared presentation. Availability 0 means
unknown, 1 means unavailable and 2 means available. Only 1 disables selection. The default snapshot reads the
same roles as the rows, including duplicate-name disambiguation.

The controller exposes active routes and independent playback and recording models. A route joins a stream to an
endpoint in its own direction. Exclude corked streams, internal tests and the Shell meter. Capture requires a
known microphone source. Output monitors stay outside the selectable input model. Application identity prefers
application ID, then binary, name and a direction-scoped stream fallback. A move failure carries direction,
stream and target. Only server events change the actual endpoint. Clients own confirmation and timeout policy.

Verify with the focused Audio suite and installed Audio consumer. Check duplicate device names, hotplug,
overlapping stream IDs, rejected capture moves and matching default snapshots.
