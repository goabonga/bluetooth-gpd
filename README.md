# bluetooth-gpd

[![ci](https://github.com/goabonga/bluetooth-gpd/actions/workflows/ci.yml/badge.svg)](https://github.com/goabonga/bluetooth-gpd/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/goabonga/bluetooth-gpd)](https://github.com/goabonga/bluetooth-gpd/releases)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

Terminal Bluetooth manager for Linux, built on ctui.

## Build

Requires a C11 and a C++11 compiler, GNU make, pkg-config, ncursesw, libsbc (`sbc`),
alsa-lib, json-c, toml11 and the
[ctui](https://github.com/goabonga/ctui) library, found through `ctui.pc`
when installed, else in `../ctui`. `CTUI_DIR=path` always uses that checkout
instead, even when ctui is installed, to develop against a local ctui; it is
built on demand.

```bash
make
./build/bluetooth --demo
./build/bluetooth --version
```

`make install` installs `bluetooth`, `bluetooth-daemon`, the ALSA plugin, the
systemd service of the daemon and its support files (a sysusers.d file for its
user, a udev rule and a modules-load.d file for `/dev/uhid`) under `$(PREFIX)`
(default `/usr/local`), honouring `DESTDIR`. Without `DESTDIR` it also
creates the user of the daemon, loads the `uhid` module, applies the udev rule
and reloads systemd (as root; a step that fails is skipped).
It also puts configuration for sound servers in
`$(PREFIX)/share/bluetooth-gpd`, which nothing reads until you copy it (see
[Sound servers](#sound-servers)).
`make uninstall` removes the files and reloads udev and systemd.
The manual pages `bluetooth(1)` and `bluetooth-daemon(8)` describe the
options, the keys, the files and the exit status.

## Usage

Two programs share the work. Neither uses BlueZ, libbluetooth or D-Bus: the
daemon talks to the Linux kernel Bluetooth Management API directly.

- `bluetooth-daemon` owns the adapter, the pairing keys and the connections
  of the paired BLE devices. It keeps them connected, tries again every five
  seconds when a link drops, and keeps running when no interface is open.
- `bluetooth` is the terminal interface. It needs no privilege: it shows the
  state the daemon sends and turns keys into commands for it.

The daemon is a system service. It runs as its own user, `bluetooth`, which
systemd gives the `CAP_NET_ADMIN` capability the kernel requires to open the
management socket; the daemon drops it as soon as the socket is open. Its
pairing keys are in `/var/lib/bluetooth`, private to it.

The interface and the other programs talk to it through Unix sockets in
`/run/bluetooth` (`bluetooth.sock` for the control protocol), which the
users of the group `bluetooth` can use: add yours to it.

```bash
sudo make install PREFIX=/usr
sudo usermod -aG bluetooth $USER      # then log in again
sudo systemctl mask --now bluetooth.service
sudo systemctl enable --now bluetooth-daemon
bluetooth
```

```bash
bluetooth-daemon [--adapter hci0] [--state-dir DIR] [--socket PATH] [--lead MS] [--trace FILE]
bluetooth [--demo] [--ascii] [--socket PATH]
bluetooth --dump-config | --check-config
```

`bluetooth --demo` runs without the daemon on three fake devices. `--ascii`
replaces the powerline glyphs. The daemon keeps the pairing keys per adapter
in the directory of `--state-dir` (`$XDG_STATE_HOME/bluetooth` when it is
not given), private and locked while it runs; the service uses
`/var/lib/bluetooth`. The name of a paired device is saved next to its keys
(in a `.names` file) when a scan or a connection reports it, so the device
is listed by its name, not its address, when the daemon starts again.
`BLUETOOTH_RUNTIME_DIR` replaces `/run/bluetooth`
for the programs that look for the sockets. Use one Bluetooth manager per
adapter: loading keys replaces the kernel's key lists. `bluetoothd` receives
the same authentication requests and refuses them, so pairing fails at once:
the interface shows a warning when it runs, and
`sudo systemctl mask --now bluetooth.service` fixes it (stopping it is not
enough, D-Bus starts it again). `--trace FILE` logs the management packets
(without keys or PINs). Without the daemon, the interface waits for it and
connects as soon as it runs.

| Key | Action |
| --- | --- |
| Up/Down, k/j | Select a device |
| s | Start or stop scanning (Classic and LE) |
| v | Make the adapter visible for two minutes, or hide it, so that other devices can pair |
| p | Pair the selected device |
| c | Connect a paired device: a BLE device is served as an input device (HID over GATT), a Classic one opens its audio stream (A2DP) |
| t | Play a three second test tone on the selected Classic audio device |
| + / - | Raise or lower by 5 % the volume of the selected audio device, else of the first one |
| [ / ] | Shorten or lengthen by 10 ms the playback lead of the audio |
| d | Disconnect the selected device, which then stays disconnected until `c` or a restart of the daemon |
| r | Turn the automatic connection of the selected paired BLE input device off, or on again; the choice is saved |
| x | Forget the device and its pairing, after confirmation |
| o | Turn the adapter on or off |
| a | Switch to the next adapter |
| Tab | Show all devices or the paired ones |
| Esc | Cancel the pairing in progress |
| F1, ? | Show the keyboard shortcuts in a dialog, which Esc, Enter, q, F1, ? or its close button close |
| q | Quit the interface; the daemon keeps the devices connected |

A BLE keyboard, mouse or game controller (HID over GATT, such as a Flipper
Zero in keyboard mode) is connected by the daemon right after its pairing
and again whenever it is paired and in range: the daemon reads its report
map and forwards its reports to the kernel through `/dev/uhid`. That
automatic connection is a setting of each device, on by default and saved
next to the pairing keys (in a `.settings` file), so it is kept when the
daemon restarts: once turned off, the device is only connected when a
connection is asked, one attempt each time. The udev rule
`71-bluetooth-uhid.rules` gives that device to the group `bluetooth`, and
the module `uhid` is loaded at boot (`modprobe uhid` loads it at once).

A Classic headset or speaker (A2DP sink) is connected with `c`: the daemon
negotiates an SBC stream (44.1 or 48 kHz, joint stereo first, bitpool up to
53) and `t` plays a test tone through it, encoded with libsbc and paced in
real time. Up to four audio devices can be connected at the same time, each
with its own stream, volume and microphone. The volume is set on the
device when it has an absolute volume (AVRCP), and the buttons of the device
then update the volume shown; otherwise the daemon applies it before the
encoding, as a gain from -50 dB at 1 % to silence at 0.

The playback buttons of a connected headset or speaker (play, pause, stop,
next and previous track, rewind, fast forward, volume up, volume down and
mute: the AVRCP pass through commands) are accepted and passed to the
programs that follow the [control protocol](#control-protocol), such as a
player: the daemon does nothing else with them. A button held down counts
once, and again after two seconds without its release.

The daemon sends the audio ahead of real time, to absorb its own polling
delay: this playback lead is 60 ms, and it adds to the delay of the device
itself. `bluetooth-daemon --lead MS` sets it, from 10 to 200 ms: a short
lead such as 20 ms brings the sound closer to the picture of a video, at the
risk of dropouts when the machine is busy. `[` and `]` change it while the
daemon runs, and a stream being played follows at once; the interface shows
it next to the audio devices. The lead is the same for every audio device
and is not kept across restarts of the daemon.

## Configuration

The keys of the interface can be changed in
`$XDG_CONFIG_HOME/bluetooth-gpd/config.toml`
(`~/.config/bluetooth-gpd/config.toml` when `XDG_CONFIG_HOME` is not set).
Values that are not given keep their defaults. `bluetooth --dump-config` prints the default file, to start from,
and `bluetooth --check-config` validates the file and tells which one it read.
An invalid file stops the program with the reason.

```toml
[keybindings]
quit = ["q"]
scan = ["w", "Ctrl+S"]
help = []                # no shortcut

[theme]
background = "#101020"
accent = 75
```

`[keybindings]` binds each action to a shortcut or to a list of up to four.
The actions are `help`, `quit`, `scan`, `visible`, `pair`, `connect`, `tone`,
`volume_up`, `volume_down`, `lead_up`, `lead_down`, `disconnect`,
`autoconnect`, `forget`, `power`, `adapter`, `filter` and `cancel`; an empty list disables an action, except `quit`, which
needs one. A shortcut is a character (`q`), `Ctrl+` and a letter, `F1` to
`F24`, or one of `Backspace`, `Delete`, `Enter`, `Tab`, `Space`, `Esc`, `Left`,
`Right`, `Up`, `Down`, `Home`, `End`, `PageUp` and `PageDown`. Two actions
cannot share a shortcut, and the keys that select a device (`Up`, `Down`,
`j`, `k`, `PageUp`, `PageDown`, `Home`, `End`, `Enter`) cannot be bound. The
shortcuts dialog lists the keys that are bound.

`[theme]` sets the colours: `foreground` and `background`, then the palette
entries `bar`, `dark`, `soft`, `inactive`, `text`, `green`, `red`, `yellow`,
`info`, `green_bright`, `yellow_bright`, `red_bright`, `accent`, `cyan` and
`black`. A colour is an xterm-256 index from 0 to 255 (-1 or `"default"` is
the colour of the terminal), one of the names `black`, `red`, `green`,
`yellow`, `blue`, `magenta`, `cyan`, `white` and their `bright_` variants, or
`"#RRGGBB"`.

## Playing audio

Applications play through the ALSA PCM `bluetooth_out` (`make install`
puts `libasound_module_pcm_bluetooth.so` in `$(ALSA_PLUGIN_DIR)`, default
`$(PREFIX)/lib/alsa-lib`, and the definitions in
`$(SYSCONFDIR)/alsa/conf.d/99-bluetooth.conf`, default `/etc`; ALSA only loads
plugins from its own directory, so use `PREFIX=/usr`):

```bash
aplay -D bluetooth_out music.wav
```

```
application -> bluetooth_out -> plug -> bluetooth plugin --(socket)--> bluetooth-daemon -> SBC -> headset
```

`bluetooth_out` plays on the device connected last. To choose one when
several are connected, define a PCM with the address of the device:

```
pcm.speaker { type plug slave.pcm { type bluetooth device "AA:BB:CC:DD:EE:FF" } }
```

The plugin talks to the audio socket of the daemon,
`/run/bluetooth/bluetooth-audio.sock` (`--audio-socket PATH`; `server "PATH"`
in the PCM definition). It sends `BGPDPCM2` and the address of the device,
14 hexadecimal digits as in the control protocol (all zeros for the device
connected last) and a newline, receives the sample rate negotiated with the
device (4 bytes, little-endian, 0 when it cannot be served) and then writes
signed 16-bit little-endian stereo PCM, which the daemon encodes and sends at
the speed of the stream. The PCM cannot be opened until the device is
connected (`c` in the interface), and it has only that rate: `plug` converts
the rest. The stream is suspended once the client has left and its audio has
been played. A program such as `mixer-daemon` can use `bluetooth_out` as its
output PCM.

Pairing prompts (confirmation code, PIN of 1 to 16 characters, passkey of up
to 6 digits) open a dialog in the interface. A device that starts the pairing
itself (after `v` made the adapter visible) is asked the same way, as an
incoming pairing; requests are rejected when no interface is open to answer
them. Address types are `BR` (Classic), `LE-P` (public LE) and `LE-R` (random LE); the flags are
P paired, C connected, S key saved and A connected automatically.

## Headset microphone

Recording from the PCM `bluetooth_in` starts everything the microphone needs
on the audio device connected last, or the one named by `device` in the
PCM definition (`c` first):

```bash
arecord -D bluetooth_in -f S16_LE -r 16000 -c 1 -d 5 voice.wav
```

The daemon finds the Hands-Free service of the headset (SDP), connects its
RFCOMM channel, answers its AT commands to establish the service level
connection, agrees on the codec (mSBC wide band at 16 kHz when the headset
supports it, else CVSD at 8 kHz) and opens the SCO voice link. The PCM then
receives the microphone as mono 16-bit samples at the rate of the link
(`plug` converts to the rate you ask), and opening it can take several
seconds. Closing it ends the voice and hands-free links. The audio socket
for it is `/run/bluetooth/bluetooth-capture.sock` (`--capture-socket PATH`;
`capture_server "PATH"` in the PCM definition): the client sends `BGPDCAP2`,
the address of the device and a newline as for playback, receives the sample
rate (4 bytes, little-endian; 0 when there is no headset or the link failed)
and then the PCM. Calls and the earpiece are
not handled: the sound still plays through the A2DP stream, and some
headsets lower its quality or pause it while the voice link is open.

## Sound servers

Browsers and desktop applications play through a sound server, which does not
list `bluetooth_out` and `bluetooth_in` by itself. `make install` puts
ready-made configuration in `$(PREFIX)/share/bluetooth-gpd` and enables none
of it: copy what you use.

For PipeWire, `pipewire/50-bluetooth.conf` creates the sink `bluetooth_out`
and the source `bluetooth_in` on the two PCMs:

```bash
mkdir -p ~/.config/pipewire/pipewire.conf.d
cp /usr/share/bluetooth-gpd/pipewire/50-bluetooth.conf ~/.config/pipewire/pipewire.conf.d/
systemctl --user restart pipewire
```

Its limits come from the PCMs, which can only be opened while the audio
device is connected:

- PipeWire opens both PCMs when it starts, so connect the device first (`c`
  in the interface). A node whose PCM cannot be opened is left out until
  PipeWire is restarted.
- Opening `bluetooth_in` starts the voice link of the headset, and PipeWire
  waits for it while it starts. Delete the second object from your copy to do
  without the microphone.
- Nothing makes the sink the default output: choose it in the sound settings
  of the desktop.
- When the device disconnects, the nodes stay listed and fail. They work
  again once the device is back and PipeWire has closed and reopened the
  PCM; restarting PipeWire does it in any case.

For PulseAudio, `pulse/bluetooth.pa` loads `module-alsa-sink` and
`module-alsa-source` on the same PCMs, with the same limits. Copy it into
`/etc/pulse/default.pa.d/`, which the stock `default.pa` reads, and restart
PulseAudio:

```bash
sudo install -Dm644 /usr/share/bluetooth-gpd/pulse/bluetooth.pa /etc/pulse/default.pa.d/bluetooth.pa
```

The same modules can be loaded into a server that already runs, once the
audio device is connected, with PulseAudio or with the PulseAudio server of
PipeWire:

```bash
pactl load-module module-alsa-sink device=bluetooth_out sink_name=bluetooth_out
pactl load-module module-alsa-source device=bluetooth_in source_name=bluetooth_in channels=1 mmap=no
```

The PipeWire drop-in was checked with PipeWire 1.6 against a stand-in for the
sockets of the daemon: the sink plays and the source records at the rate of
the device. The two `pactl` commands were checked the same way with the
PulseAudio server of PipeWire, where they create the same nodes. Nothing here
has been tried with a real headset or under a session manager such as
WirePlumber, and the PulseAudio script has not been run by PulseAudio itself.

## Control protocol

Other programs can follow and drive the daemon on its control socket
(`/run/bluetooth/bluetooth.sock`, text lines). The daemon sends a snapshot
of its state whenever it changes: tab-separated records `state`, `adapter`,
`status`, `warning`, `prompt`, one `device` per device
(`ADDR14 flags rssi name`, the address being 14 hexadecimal digits: six
little-endian bytes and the type, and the flags the sum of 1 paired, 2 key
saved, 4 connected, 8 RSSI known and 16 no automatic connection), one `audio` record per
audio device in use (`ADDR14 connecting|ready|streaming volume name`, the
volume being 0 to 100, or -1 when unknown), `lead` with the playback lead of the audio in
milliseconds, `button` with the playback button pressed last on an audio
device (`ADDR14 name count`, the name being `play`, `pause`, `stop`, `next`,
`previous`, `rewind`, `forward`, `volume_up`, `volume_down` or `mute`, and
the count the number of presses since the daemon started, from 1 to
999999999 and then from 1 again: a new count is a new press; the record is
absent until a button is pressed), and `end`. A snapshot replaces the previous one. The client sends one
command per line: `scan`, `power`, `adapter`, `visible`, `cancel`,
`accept [input]`, `reject`, `pair`, `connect`, `disconnect`, `unpair` and `tone`
followed by an address, `volume ADDR14 N` (N from 0 to 100), `lead N`
(the playback lead in milliseconds, from 10 to 200: the audio is sent that far ahead of
real time, 60 ms unless it is changed; the streams being played follow at once) and
`autoconnect ADDR14 N` (0 turns the automatic connection of a paired HID
device off, 1 turns it on). `include/ipc.h` is the reference.

## Tests

```bash
make test
```

The unit tests run with AddressSanitizer and UndefinedBehaviorSanitizer;
pass `SANITIZE=` to disable them on platforms that reject them.

## Code quality

```bash
make format-check   # clang-format
make lint           # clang-tidy
make format         # apply clang-format
```

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md).

## License

[MIT](LICENSE)
