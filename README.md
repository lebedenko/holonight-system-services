# HoloNight System Services

For current build, test, container acceptance and provider workflows, see [DEVELOPMENT.md](DEVELOPMENT.md).

Reusable Qt/C++ system integration for independent HoloNight applications. Consumers retain presentation,
QML registration, translations, filtering and application policy.

- `HoloNightSystem::Audio`: PulseAudio integration, controller, device and stream models, and value types.
- `HoloNightSystem::Compositor`: compositor snapshots, activation/workspace contracts and conservative title-bar observations.
- `HoloNightSystem::Storage`: UDisks2 discovery, drive/volume models and asynchronous manual storage operations.

## Build and consume

```sh
cmake -S . -B build/dev -G Ninja -DBUILD_TESTS=ON
cmake --build build/dev
ctest --test-dir build/dev --output-on-failure
```

Qt >=6.11 and a C++23 compiler are required. Components are enabled by default. Audio requires libpulse;
Storage requires Qt DBus; Compositor requires Qt Network and, with `BUILD_COMPOSITOR_WAYLAND=ON`,
Qt Gui/WaylandClient and wayland-client. Disable every unwanted component explicitly with `BUILD_AUDIO`,
`BUILD_STORAGE` and `BUILD_COMPOSITOR`; `BUILD_COMPOSITOR_WAYLAND=OFF` keeps IPC-only Compositor.
Tests require Qt Test and installed GTest >=1.14 CONFIG with GTest/GMock targets. Storage tests additionally
require `dbus-run-session`. No private Qt components or internal HoloNight providers are used.

See [DEVELOPMENT.md](DEVELOPMENT.md) for current native and container commands.

```cmake
find_package(HoloNightSystemServices REQUIRED COMPONENTS Storage)
target_link_libraries(my_application PRIVATE HoloNightSystem::Storage)
```

Storage requires Qt Core/DBus only. Request both `Audio Storage` to use both components. Existing package
consumers without `COMPONENTS` continue to load Audio and its libpulse dependency.

## Audio contract

On disconnect, the controller clears devices and streams, invalidates the default output ID and resets the
input level. Monitoring requests survive reconnects. PulseAudio resumes monitoring when the new context
reports its default source.

Backends must emit exactly one removal signal per stream. PulseAudio emits
`AudioBackend::streamRemovedByType(AudioStreamType type, uint32_t idx)` because playback and recording IDs
can overlap. Listeners using `streamRemoved(uint32_t)` must migrate to receive PulseAudio removals. The
controller still accepts the legacy signal from other backends and removes that ID from both models.

## Storage contract

Include `StorageController.h` and create an application-owned `HoloNight::System::StorageController`.
For tests, inject a `StorageBackend` that outlives the controller. Injected backends are not shared between
controllers; each controller starts/stops its backend. No QML types are registered by the library.

`drives()` and `volumes()` expose separate list models and typed records. IDs are opaque and valid only for the
current device lifetime. Use IDs, never rows, object paths or UUIDs, for operations. Keep hidden volumes internally:
`HintIgnore`, `HintSystem`, partition purpose, loop/container/crypto facts and mount paths are consumer filter inputs.
`HintSystem` is an authorization hint, not a hide flag. `removable` includes external SSDs independently of
`mediaRemovable`. Cleartext volumes inherit their backing drive association.

For a display name, prefer the volume's nonempty `hintName`, then filesystem `label`, then a meaningful
`partitionName`. Treat generic partition names such as “Basic data partition” as weak metadata. If none is useful,
format `capacity` into a localized name such as “249 GB Volume”; use `device` (for example `/dev/sdb1`) for
technical details or only as a final fallback. `partitionNumber` is available for context when a partition name
needs disambiguation. The library leaves name selection and translation to consumers.

For icons, use `hintIconName` or `hintSymbolicIconName` when the selected theme supplies the requested icon.
Otherwise, use drive `media`, `mediaCompatibility`, `optical`, `removable` and `mediaRemovable` to choose a
standard optical, flash, removable drive or hard disk icon. Consumers own theme lookup and visual style; the
library provides the raw UDisks facts. See the [Icon Naming Specification](https://specifications.freedesktop.org/icon-naming/latest/).

`mount`, `unmount`, `eject` and `powerOff` return request IDs immediately; `operationFinished(StorageResult)`
reports completion, raw error names/messages and the mount path. Upstream state is refreshed before reporting
completion. Consumers translate errors and navigation explanations. `availableChanged` and
`operationStateChanged` notify availability and changes to `busy(targetId)`.

Before power-off, obtain `removalScope(driveId, true)`, display the affected drives and volumes, and pass that
exact scope to `powerOff(driveId, confirmedScope)`. Changed topology invalidates confirmation. Eject targets only
its drive; power-off also affects matching nonempty sibling IDs. Both unmount every mounted affected volume
sequentially, stop on failure, and reject a newly mounted volume before the final operation. They never force or
lazily unmount. Conflicting local requests fail with Busy; unrelated drives may operate concurrently. Local busy
state is not a cross-process lock. UDisks2 results remain authoritative.

## Runtime requirements

Storage consumers require UDisks2 (`udisks2` on Arch Linux), system D-Bus and an existing polkit authentication
agent for operations requiring authorization. Discovery can activate the installed D-Bus service. The library
does not provide an agent, escalate privileges itself, auto-mount media, unlock encrypted storage or retry failed
operations. A missing daemon leaves Storage unavailable; applications remain independent.

The private backend uses the upstream [Drive API](https://storaged.org/udisks/docs/gdbus-org.freedesktop.UDisks2.Drive.html),
[Block API](https://storaged.org/udisks/docs/gdbus-org.freedesktop.UDisks2.Block.html) and
[Partition API](https://storaged.org/udisks/docs/gdbus-org.freedesktop.UDisks2.Partition.html).
See [the local SDD](docs/sdd/udisks2-storage/README.md) for acceptance evidence and pending ecosystem checks.

## Compositor contract

Include `<holonight_system/compositor/CompositorFactory.h>` and link `HoloNightSystem::Compositor`. `createCompositorBackend()` selects the backend using desktop tokens before session markers; conflicting evidence uses generic Wayland. Explicit backend selection is available for shell plugins. Concrete backends, transports and protocol bindings remain private. No running shell or daemon is required.

Snapshot window identifiers are opaque. Window inventory retains native PID/app identity, titles and fullscreen state. Activation matching remains independent of application presentation. Applications control their own content headings.

The labwc backend optionally observes `holonight_workspace_membership_v1`.
Version 2 also publishes the paired foreign toplevel capture ID when available. Activation continues to use the window ID.
Workspace IDs come from ext-workspace. Pinned and unresolved windows have no
exclusive ID. Incomplete assignments leave occupancy unknown. Output occupancy
is independent and stays unavailable on labwc.

Backend events and reconnects refresh snapshots, with concurrent refreshes coalesced. Disconnections publish unavailable snapshots.

Sway allows three seconds each for connection, subscription and every request or activation response.
Transport failure clears pending work and publishes an unavailable snapshot. Window activation requires
a fresh snapshot after reconnect. Hyprland delivers one completion per accepted command after submission
returns, including connection errors. Rejected submissions produce no completion.

`KeyboardShortcuts::apply()` blocks its caller while validating, reloading and, on failure, rolling back
the configuration. Run it off the GUI thread. See the [recovery design and performance review](docs/sdd/service-recovery.md).

For compositor-only builds use `-DBUILD_AUDIO=OFF -DBUILD_STORAGE=OFF`. `-DBUILD_COMPOSITOR_WAYLAND=OFF` excludes generated Wayland protocol implementations while keeping the API and socket backends; unavailable explicit protocol backends report disconnected snapshots. Wayland implementations link directly to Qt Gui/WaylandClient and wayland-client, without a dependency on holonight-qt.

## Bluetooth

Use `find_package(HoloNightSystemServices REQUIRED COMPONENTS Bluetooth)` and link
`HoloNightSystem::Bluetooth`. Build only this component with `BUILD_BLUETOOTH=ON`
and `BUILD_AUDIO=OFF`, `BUILD_STORAGE=OFF`, `BUILD_COMPOSITOR=OFF`. Dependencies are
Qt Core and Qt DBus; presentation belongs to the application.

BlueZ must run on the system bus. Without it the controller exposes unavailable,
empty models and recovers when the daemon appears. No adapter is powered on at
startup, and power/rfkill/authorization errors are returned to the caller.
Each application registers a KeyboardDisplay agent; only the shell should request
default-agent status. If requesting that role fails, a diagnostic is emitted and
application-initiated pairing still uses the application's own agent.

Blueman can remain installed and running. Discovery sessions are shared by BlueZ;
this client releases only sessions it acquired. Enabling discoverability writes a
180-second timeout first. No host service or Blueman configuration is changed.
See [the Bluetooth contract](docs/sdd/bluetooth/README.md) for lifetime and agent rules,
and the upstream [Adapter API](https://raw.githubusercontent.com/bluez/bluez/master/doc/org.bluez.Adapter.rst)
and [Agent API](https://bluez.readthedocs.io/en/latest/agent-api/).

## Optional workspace placement

On HoloNight Desktop, query the backend for `WorkspaceWindowPlacer` while
subscribed through `WorkspaceLayoutProvider`. Read both on the layout change
signal. Membership v5 supplies output IDs, usable areas and window policies
in the same batch. Older versions yield empty placement capabilities.
A zero request cookie means no submission. Match nonzero cookies to
`placementEvents.finished` and use committed membership for selection.
Disconnect or observation closure invalidates outstanding requests.
The ordinary inventory and integration ABI remain unchanged.
