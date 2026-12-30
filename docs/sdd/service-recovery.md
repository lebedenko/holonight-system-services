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

## Performance review

Ten repetitions per workload used a local Release build with tests enabled and isolated copies of
the existing fixtures. Times are wall-clock medians with observed ranges. The raw logs and fixture
instrumentation are under the ignored `build/release/measure/` directory.

### Bluetooth

The fake BlueZ service exposed one discovering adapter and 32 devices on a private D-Bus session.
Counters start after the initial snapshot. Each update changes one device's RSSI and sends
`PropertiesChanged`. Latency runs from the last signal to the device model's `dataChanged` signal.
Discarded replies equal completed `GetManagedObjects` calls minus published snapshots. All calls
completed successfully and no owner changes occurred.

| Workload | Calls | Discarded | Rows invalidated | Latest value latency |
| --- | ---: | ---: | ---: | ---: |
| 500 ms idle discovery | 0 | 0 | 0 | — |
| One update, immediate reply | 1 | 0 | 32 | 0.88 ms (0.78–1.08) |
| 20 updates at 10 ms intervals, 50 ms replies | 5 | 4 | 32 | 57.49 ms (57.35–57.65) |

The counts were identical in all runs. Each published update invalidated all 32 rows. The burst
produced one publication, averaging 1.6 invalidated rows per incoming update. The backend coalesced
changes while a request was in flight. The artificial reply delay accounts for most of the final
latency. The measurements exclude radio traffic, real daemon processing and delegate rendering.
The timing run used event loops to avoid polling delays in the original fixture.

### Keyboard shortcuts

The Sway fixture used a temporary managed session directory and shell scripts for validation and
reload. Timing covered the full synchronous `KeyboardShortcuts::apply()` call.

| Workload | Median | Range |
| --- | ---: | ---: |
| Successful validation and reload | 1.85 ms | 1.75–1.90 ms |
| Rejected reload, restore previous fragment and reload again | 2.78 ms | 2.69–2.88 ms |
| Successful validation with a 200 ms subprocess delay, then reload | 202.89 ms | 202.83–203.12 ms |

The delayed subprocess held the caller for its full duration. Run `apply()` off the GUI thread.
The fixture measures process launch and file operations with scripted responses. Real validation
and compositor reload times may differ. These results leave both production implementations unchanged.
