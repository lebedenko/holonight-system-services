# Keyboard shortcut projections

The installed Compositor library exposes `KeyboardShortcuts.h`. Settings and
managed session tools supply canonical alternatives from Config. A blank
alternative means explicit unassignment. An absent action retains its native
default. See the [umbrella contract](../../../docs/sdd/keyboard-shortcuts.md).

## Capabilities

| Action | Desktop and labwc | Hyprland | Sway |
| --- | --- | --- | --- |
| Shell, applications and commands | Execute | exec_cmd | exec |
| Close and fullscreen | Yes | Yes | Yes |
| Minimize and show desktop | Yes | Unavailable | Unavailable |
| Maximize and cycle windows | Yes | Yes | Unavailable |
| Directional focus | Unavailable | Yes | Yes |
| Workspace navigation and moving the focused window | Yes | Yes | Yes |

The catalog describes dispatcher support. Runtime availability still depends on
the target workspace, application or window. An unsupported mapping stays in
the profile. Only a safe action ID is passed to the Shell dispatch helper.
The command and its arguments stay in the Config document.

## Conflict and apply policy

The bundled Hyprland and Sway wrappers identify their packaged entrypoint with
`:bundled:`. Both packaged files and the labwc baseline have known action IDs.
Desktop, labwc and bundled Hyprland map Super+Return to `app.terminal`.
Sway supports the action without a default. Personal Hyprland recognizes
only an ordinary Super+Return marked `HoloNight default: app.terminal`
as the terminal default. A managed replacement carries the `[terminal]`
suffix so IPC inspection can recover that association.
For personal configurations inspection reads literal Lua calls or Hyprland
bindings JSON, and simple Sway declarations, variables and unbinds. It never
runs source during inspection. Computed Lua, external includes, modes and
device-specific bindings can prevent a full inventory. The caller must show
the incomplete inspection warning. Flagged and ambiguous combinations stay
inactive. A detected native binding needs explicit replacement approval. A
layout switch always wins. Modifier-only M12 choices cannot be recorded as
an ordinary shortcut.

For keys with a known unshifted US XKB position, Sway uses bindcode and
Hyprland uses code bindings. Other keys use the canonical symbol. The
personal Hyprland renderer `renderPersonalHyprland` supplies the canonical
key, mask, position, action, dispatcher and approval to Shell in a private
Lua table. Shell resolves ownership during native loading. The managed
description records whether it displaced a symbol or a code so Settings
can reconstruct that owner from IPC. Sway unbinds by declaration kind. Labwc receives a map
of overrides and tombstones for the XML renderer. No private configuration
is written by the labwc mapping code.

The Shell helper calls `apply` for a finalized Hyprland or Sway session.
The service verifies the private directory and files, serializes updates,
atomically replaces the fragment, validates the composed wrapper and checks
the reload response. It restores the previous bytes on failure and reloads
them when activation was attempted. A failed restoration is reported
separately. Unmanaged sessions retain their native configuration.

## Verification

Run the compositor tests and installed consumer with CTest. The shortcut
suite checks canonical physical and symbol bindings, inspection limits,
approval, layout protection, invalid input, ownership and rollback using
isolated fake reload commands. The Shell session tests own native activation.
