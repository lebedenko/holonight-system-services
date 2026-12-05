# Audio device icons

The PulseAudio backend publishes the selected theme name through the existing
`AudioDeviceModel::IconName` role. A port change on the same device updates that
role through the existing device-change notification. Connection labels continue
to use their existing metadata.

A specific nonempty server icon name wins. For an empty name, `audio-card` or
`audio-card-*`, the active port comes first, followed by the form factor, followed
by digital output evidence in the device identifier. Matching uses delimited
stable identifiers. Microphone tokens take priority over headphone or headset
tokens within the same port name.

HDMI and DisplayPort use `video-display`. S/PDIF and IEC 958 use `audio-spdif`.
Headphones, headsets, hands-free speakerphones, speakers and microphones use
`audio-headphones`, `audio-headset`, `audio-handsfree`, `audio-speakers` and
`audio-input-microphone`. Unclassified inputs use `audio-input-microphone`.
Unclassified outputs keep a reported card name and use `audio-speakers` when
the server name is empty.

Synthetic PulseAudio tests exercise metadata precedence and a port switch through
the device model. Install the matching HoloNight icon theme before adopting the
provider. See the [cross-project contract](../../../docs/initiatives/audio-icon-coverage.md).
