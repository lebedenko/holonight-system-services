# Audio and compositor recovery

## Intent

A disconnect ends the lifetime of server IDs, pending requests and buffered events. Recovery must
publish current state without replaying work from the previous connection.

## Audio

Each PulseAudio context has a generation. Queued Qt callbacks check it on delivery. Meter samples and
retries also check the monitor generation. The mainloop lock serializes native callbacks with teardown.
Teardown invalidates the generation, detaches the monitor, cancels pending volume lookups and releases
their callback data before disconnecting the context. Native handles use the system interface for
release. The mainloop stops outside its lock.

Availability loss clears both device and stream models, invalidates the default output and resets the
meter. The controller retains its monitoring user count. The first default source report in a new context
starts one requested monitor with a fresh retry budget, even for the same source name.

Playback and recording IDs occupy separate namespaces. PulseAudio emits only
`streamRemovedByType(AudioStreamType, uint32_t)`. Legacy backends may emit `streamRemoved(uint32_t)`,
which removes both matches. Emit one form per removal. PulseAudio listeners must migrate to the typed signal.

## Compositor IPC

Sway starts a three-second deadline for connecting both sockets, another for the subscription reply and
a new deadline for every request or activation. A transport or protocol failure retires the session,
clears queued work and activation caches, publishes one unavailable snapshot and schedules one retry
with backoff. Activation requires a fresh snapshot. An explicit command rejection triggers a refresh.

Hyprland binds timers to their sockets before connecting. A rejected submission returns false without
completion. Accepted commands finish once after submission returns, with the command slot released
before notifying listeners. Event reads drain available bytes and retain incomplete lines only within
the current connection.

## Acceptance

Exercise queued callbacks across stop and restart, same-source monitor recovery, cancellation, both
directions of stream ID collision and legacy removal. Test all volume lookups through submission
failure, completion and cancellation under AddressSanitizer and LeakSanitizer.

Use local socket peers to test missing and silent endpoints, stalled subscriptions and activations,
reconnect and partial setup. Verify immediate Hyprland errors, chained commands, retired timers and
fragmented bursts exceeding 4 KiB. Run the full suite, all four install consumers and both container gates.
