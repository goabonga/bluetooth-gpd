# bluetooth-gpd

Terminal Bluetooth manager for Linux, built on ctui.

## Commit scopes

One scope per module. Never invent another one; ask or omit it.

- `device`: Bluetooth device table and address formatting
- `store`: persistent pairing keys
- `mgmt`: Linux kernel Bluetooth Management API client
- `hog`: BLE HID devices served through ATT and uhid
- `daemon`: background service that keeps the devices connected
- `ipc`: control protocol between the daemon and the interface
- `avdtp`: A2DP stream setup and media transport over AVDTP
- `avrcp`: remote control and hardware volume of audio devices over AVCTP
- `sdp`: service discovery of Classic devices
- `hfp`: hands-free calls, voice link and headset microphone
- `audio`: SBC audio streaming to a Bluetooth sink
- `alsa`: ALSA plugin sending a PCM stream to the daemon
- `ui`: terminal interface built on ctui
- `cli`: command line and program entry point
- `config`: TOML configuration of the shortcuts and the theme
- `man`: the manual pages in `doc/`, used only as `docs(man)`

## Order of a change

A user-visible change is delivered as this sequence, each step in its own
commit and in this order:

1. implementation: `feat(scope): ...` or `fix(scope): ...` (`src/`,
   `include/`, `alsa/`, the build rules of `Makefile`);
2. tests: `test(scope): ...` (`tests/`, the test rules of `Makefile`);
3. documentation: `docs(scope): ...` (`README.md`, and `CONTRIBUTING.md`
   when the workflow changes);
4. manual page: `docs(man): ...` (`doc/*.1`, `doc/*.8`; update the date of
   the `.TH` line).

Skip a step only when it has nothing to change (an internal refactor has no
manual page change); never merge two steps into one commit. `ci`, `build`,
`chore` and `style` changes are standalone commits. Every new shortcut is
added to the shortcuts dialog (F1) and to the manual page, and every dialog
closes with Esc and with its close button, both tested.

The README and the manual pages describe what the user can do: commands,
options, keys, files, behaviour and exit status. They never describe the look
of the program (bars, layout, colours, icons) nor how it is drawn.
