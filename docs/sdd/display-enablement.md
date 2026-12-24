# M10 connected outputs

The installed Compositor component negotiates output layout versions 1–4.
Version 4 completes each DesktopOutput with its enabled bit before publishing
the replacement OutputSnapshot. Consumers can check supportsEnablement.
A configuration contains one entry per snapshot output in the same order.
The fifth integer is 0 or 1. Generation, ownership and the asynchronous preview
result follow [M9](display-modes.md).

On earlier versions all outputs default to enabled. Reject a disable request
locally when the server only accepts mode and scale changes. Keep the v2
pointer query independent of configuration and workspace membership.

Run the installed Compositor consumer test with Wayland enabled and disabled.
Use output_layout_smoke in the umbrella harness to compare v1–3 active lists
with the complete v4 snapshot, including competing clients and stale requests.
