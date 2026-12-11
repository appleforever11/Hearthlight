<p align="center">
  <img src="assets/banner.png" alt="Hearthlight" width="100%">
</p>

**Hearthlight** is [Fizeau](https://github.com/averne/Fizeau)'s screen-color engine rebuilt for
Nintendo Switch 2 homebrew, behind a simpler interface. *Warm light for late nights.*

| | |
|---|---|
| ![](screenshots/01-home-night.png) | ![](screenshots/02-home-pinned-candle.png) |
| Night, following the clock | Candle, pinned with one tap |
| ![](screenshots/06-fine-tune.png) | ![](screenshots/07-schedule.png) |
| Every setting, as a slider | The day/night schedule |

> ### Read this first
>
> **1. This alpha tints only Hearthlight's own screen.** It does **not** yet tint the HOME
> menu, games, or anything outside the app. On Switch 2 there is no known way for homebrew
> to color the whole display, and finding one is the open problem this project exists for.
> See [Where it is stuck](#where-it-is-stuck).
>
> **2. The `.nro` has not been run on a Switch 2 by its author yet.** Off the console it has
> been checked three ways: structurally; by its app code and its entry point passing self-tests
> on a desktop; and by running the `.nro`'s own machine code in an ARM64 emulator, where it drew
> the same frames as the desktop build, pixel for pixel, and its entry point came out of the
> desktop tests' eighteen sessions with the same results. None of that is the real console:
> its display, touch and homebrew loader meet the build for the first time when someone runs
> it. If you try it, please say what happened in an issue: it helps more than you'd think.
>
> **3. The screenshots are renders of the app's real UI code on a desktop**, not photos of a
> console. The Switch 2 build draws with the same code.

![Night, candle, day and the filter held off](screenshots/tint-comparison.png)

## What works in this alpha

- **The complete Fizeau color engine**, with the same math: color temperature (1000–10000 K),
  saturation, hue, contrast, gamma, luminance, color range, output channels and the
  single-channel filter.
- **Six looks**: Day, Evening, Night, Candle, and two customs you edit in the app.
- **One-tap presets.** Tap or click a look to pin it. Tap it again to go back to the schedule.
- **A day/night schedule** driven by the console clock, with smooth half-hour fades at dusk and
  dawn. Handheld and docked can share a schedule or keep their own.
- **Strength**: blends the whole effect back toward untouched, so "a little warmer" is one slider.
- **Dim when idle**, after 1, 5, 10 or 30 minutes.
- **Hold Y** to see the original while comparing.
- Touch and gamepad, with the focus ring showing where a controller is.
- Settings saved to `sdmc:/switch/Hearthlight/config.ini`, a plain INI you can also edit by hand.
- An **About** screen with diagnostics and two probes that list which display and system
  services this process can reach. That list is the evidence behind the roadblock below.

## What does not work yet

- **Tint outside the app.** HOME menu, games and other homebrew are not colored.
- **A background service or overlay.** Hearthlight only runs while it is open.

## Where it is stuck

**How Fizeau does it on Switch 1.** Fizeau is a system module. It programs the Tegra display
controller's color management unit directly (through `/dev/nvdisp-disp0`), so every frame the
compositor sends to the panel passes through its color transform, whatever app drew it.

**Why that path is closed on Switch 2** (firmware 23.x, kaiHEN homebrew):

1. **An app only gets its own layer.** Display output goes through a new compositor (VI2), and
   an app reaches it only through a per-process graphics supervisor. That gives the app its own
   layer on the display, with no color, LUT or gamma controls on it.
2. **The manager services are denied.** A normal app process is not allowed to open the video
   manager services (`vi:s`, `vi:m`) or the display devices that Fizeau uses.
3. **Background plugins cannot reach the display at all.** A resident kaiHEN plugin has no way
   to own a layer, so an overlay on top of other apps is not available either.
4. **No color command is known.** Neither libounce nor any public documentation describes a
   color transform anywhere in Switch 2's display path.

**What it would take.** Reverse engineering Switch 2's compositor to find one of three things:
a color-transform command on a layer or display, a way for a background process to own an
overlay layer, or a hook inside the compositor itself. Hearthlight's engine, presets and
schedule are ready and waiting for that piece.

The **About → Probe display / Probe services** buttons print exactly which services a homebrew
process can open on your console. Results from different setups are welcome in an issue.

If you know VI2's command tables, or have reversed another part of the Switch 2 display path,
please get in touch.

## Install

You need a Switch 2 with homebrew menu access (kaiHEN and its menu are what this is built for)
and a way to reach the SD card.

1. Download `Hearthlight-0.1.0-alpha.nro` from [Releases](../../releases).
2. Put it on the SD card as `sdmc:/switch/Hearthlight/Hearthlight.nro`.
   Renaming it is optional: in a folder of its own, the homebrew menu shows it under
   either name.
3. Open the homebrew menu and choose Hearthlight.

If your computer is on the same network as the console, the homebrew menu can take the file over
the network instead: press Y in the menu, then send the `.nro` with devkitPro's `nxlink`. Sent that
way, the app knows where it came from and sends its log back: `nxlink -a <the console's address> -s
Hearthlight.nro` prints it as the app runs, so a first run can be watched from the computer.

Hearthlight writes only inside `sdmc:/switch/Hearthlight/`: its settings file, and `last-run.txt`,
a short note of how its last run went. It changes nothing else on the console.

## Trying it on a console

The alpha has not had its first run on hardware yet, so a report is worth a lot. An issue
with these notes helps most:

- Did it open, and did the picture look right (colors not swapped, nothing cut off)?
- Did touches land where you tapped? Did the focus ring show for the controller?
- With "Dim when idle" set: after that long without input, did the picture get darker, and
  did a touch bring it back?
- With the HOME menu opened over it and closed again: did it come back unchanged?
- On the About tab, the lines under Diagnostics, and what the two probe buttons print.
- Anything odd after sleep, or when the console is docked.

If it does not open, closes at once, or shows nothing: `last-run.txt` is in the app's folder on the
card. It says how far the run got (the display, touch, the first frame), and it keeps what the probe
buttons printed. If the console's libraries gave up, or the processor faulted, the log ends with
the error and the addresses where it happened. Please include all of it.

## Controls

| Input | Home | Everywhere else |
|---|---|---|
| Tap / D-pad + A | Choose a look, move the Strength slider, open the schedule | Change the focused control |
| **L / R** | Previous / next look (pins it) | |
| **X** | Auto (follow the clock) or Pinned | |
| **Hold Y** | Show the original | Show the original |
| **−** | Pause / resume the filter | |
| **B** | | Back to Home |
| **+** | Save and exit | Save and exit |

On a slider, Left and Right change the value and Up and Down move on. Times move in 15-minute steps.

## For Fizeau users

| Fizeau | Hearthlight |
|---|---|
| Color temperature, saturation, hue, contrast, gamma, range, luminance | Same, on the Fine-tune tab |
| Components, filters | "Channels" and "Filter", same behaviour: unticked channels are left unchanged |
| Profiles with custom names | Six looks; names are edited in `config.ini` |
| Dusk / dawn schedule with fades | Same idea, shown on a timeline; the fade windows are 30 minutes |
| Dimming timeout | "Dim when idle": off, 1, 5, 10 or 30 minutes, down to Fizeau's own dim level |
| Handheld / docked settings | One schedule for both, or a separate docked one |
| System-wide tint | **Not yet** (see above) |
| Overlay menu for changing settings in game | Not included: with no system-wide tint, it would have nothing to control |

## Build from source

**Switch 2 `.nro`**: a devkitPro installation with libounce.

```sh
export DEVKITPRO=/opt/devkitpro
make            # -> Hearthlight.nro
```

**On a desktop**: the same app code builds into a simulator that runs the self-tests and
renders the screenshots. It needs a C++20 compiler and zlib.

```sh
make -f Makefile.host test           # engine, interaction and entry-point tests
make -f Makefile.host platform-test  # the Switch 2 entry point alone, one scenario per line
make -f Makefile.host shots          # screenshots/ (needs Python with Pillow)
```

**The `.nro`'s own code, in an emulator**: needs devkitPro, and Python with the packages
`unicorn`, `pyelftools` and `numpy`.

```sh
make                                # the .nro, and build/*.o: the object files it was made from
make -f Makefile.host frames         # the frames of a scripted session, drawn on the desktop
make -C tests -f Makefile.aarch64    # those object files again, with a test bench linked in
make -C tests -f Makefile.aarch64 emulate   # ...run in an ARM64 emulator, and compared
```

`tests/emulate_aarch64.py` is as close as a desktop gets to running the `.nro`. It links the
application's object files in the `.nro`'s order with a small test bench (`tests/frames_shim.cpp`),
after first checking that every byte of the `.nro` is in that executable at the same address,
so what runs is what ships. It loads the executable into an emulator at a nonzero address and
starts it at `_start`: the `.nro`'s own start-up code relocates it, which is checked against an
independent reading of the relocation table. Where the start-up needs the console's services it
stops, the bench takes over, and a scripted session (`tests/frames.txt`: taps, drags, every
button, the HOME menu, the dock) runs through. Every frame of that session comes out identical
to the desktop build's, byte for byte. What it does not reach is everything only the console
has: the display, touch and input services, the applet's focus handling, the SD card.

The entry-point tests build `src/platform/switch_main.cpp` against `sim/mock/`, a stand-in for
the libounce calls it makes whose rules are taken from libounce's source: the display's waits
and two-second timeouts, the touch screen's activation and coordinate range, the applet's
focus state. They then run `main()` through sessions of their own: tapping presets and running
the probes, the HOME menu opening over the app and closing again, the system asking the app to
quit before a change is saved, a console with no clock, no HEN or no touch screen, and one
that reports touch in the wrong coordinate space. Two more are about dying well: a display that
stops taking frames, which the libraries answer by ending the process (the entry point has put its
own routine in place of theirs, so the error and where it came from reach the card first), and a
processor fault, reported the same way by a handler the entry point puts in the library's place.
The third has the app arrive over the network from `nxlink`, and expects the computer that sent it to
receive the log, line for line, as the card keeps it.

`tests/emulate_entry.py` runs those same eighteen sessions through the `.nro`'s own `main()`. With
`make -f Makefile.host traces`, the entry-point tests record each session as a trace: the card and
the console as the app finds them, the console's settings at every poll, and what the app then did.
The emulator answers the console's side from Python (the clock, the gamepad and touch screen, the
display's two images and their waits, the card's files, the service manager, and requests laid out
at the thread pointer the way the libraries lay them out) and lets everything else run as compiled:
`main()`, the libraries' inline code that builds those requests, the C library's formatting and
parsing of the config file. It then checks that the app did what it did on the desktop: the same
files on the card, byte for byte; the same frames; the same questions to the service manager; the
same clock at every poll; the same way of ending. All eighteen come out the same. Two controls show
the check is not passing for nothing: with the tint routine silenced in the emulator's memory
(`emulate-entry CONTROL=--untinted`) every session that drew a frame is reported different, and so
is a trace with one button press added to it. Like the desktop tests, this checks the build against
a model of the console, written from libounce's headers and source, so it would repeat a mistake in
reading them: what the console's services really answer is learned only on the console.

`python3 tools/check_nro.py Hearthlight.nro` repeats what kaiHEN's loader checks in an `.nro`'s
header before it loads the file. `python3 tools/where.py Hearthlight.elf 0x1230c` names the
function an address in `last-run.txt` came from; it needs the `.elf` of the very build that wrote
the log, which `make` leaves next to the `.nro`.

`tools/fontgen.py` regenerates the embedded bitmap font from Inter, and
`tools/make_icon.py` regenerates the icon and banner.

## Credits and license

- **Color engine and schedule logic** are ported from [Fizeau](https://github.com/averne/Fizeau)
  by averne.
- Hearthlight's code is licensed under the **GNU General Public License v2 or later**;
  see [LICENSE](LICENSE).
- Built with [libounce](https://github.com/ouncebrew/libounce) (ISC) and the
  [kaiHEN](https://github.com/ouncebrew/kaihen) headers (ISC).
- Typeface: [Inter](https://rsms.me/inter) by Rasmus Andersson, SIL Open Font License 1.1;
  see [licenses/Inter-OFL.txt](licenses/Inter-OFL.txt).

Hearthlight is not affiliated with Nintendo.
