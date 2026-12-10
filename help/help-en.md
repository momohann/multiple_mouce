<!--
Help for MultiMouse for Linux: the text of the window that "Help (F1)" in the settings opens.
Same Markdown subset as the Windows help (help/help-en.md on the main branch): "# Topic" is one entry of the list on the left,
the HTML comment at the end of the line is its id, "## " a heading, "- " a bullet, "1. " a numbered item,
"> " a note, "| a | b |" a table, 4-space indent code. Both languages keep the same topics, ids and
number of headings (checked by a test).
-->

**MultiMouse for Linux help**: the same text the app's "Help (F1)" opens. 日本語: [help-ja.md](help-ja.md)

# Getting started <!-- start -->

MultiMouse gives every mouse connected to the computer its own pointer, so each one moves and is set up on its own. The Linux version uses the multi-pointer support (MPX) of the X Window System (X11) and gives each mouse a real pointer.

1. Start **MultiMouse** from the application list (`multimouse` in a terminal). The first time, the settings window opens and an icon appears in the panel.
2. Move a second mouse: its own pointer appears and is added to the list on the left of the settings. The first mouse you move is the "main" one and moves the system pointer.
3. Pick a pointer in the list and set it up on the pages on the right. Changes apply and are saved at once.
4. MultiMouse keeps running after the settings window closes. To end it, choose "Quit" in the tray menu.

> MultiMouse does not run in a Wayland session. See "Requirements" for how to use an X11 (Xorg) session.

# If something goes wrong <!-- first -->

> If you lose control, press `Ctrl+Alt+Shift+F12` first. Multi-pointer turns off and the input devices go back to how they were.

| Action | Result |
|---|---|
| `Ctrl+Alt+Shift+F12` | Turn multi-pointer on/off |
| `Ctrl+Alt+Shift+M` | Open the tray menu at the pointer |
| `Ctrl+Alt+Shift+X` | Stop every auto clicker, macro and recording |
| Start with `Shift` held, or `multimouse --safe` | Safe mode: the pointer features stay off and only the settings open |
| `multimouse --restore` in a terminal | Undo every change MultiMouse made to the input devices |

- Every pointer can use MultiMouse's own windows.
- "Troubleshooting" lists what to do for each problem.

# Settings window <!-- window -->

| Part | What it does |
|---|---|
| List on the left | Pointers (devices). "⚙ Global settings" at the top is shared by all pointers. The second line shows the kind and the state (main, own pointer, not connected...). |
| Filter box | Narrows the list by part of a name, tag or device name. |
| Show devices without a pointer | Also lists devices used before that are not connected now. |
| Identify / Highlight / Summon | Show all pointer names for a few seconds / highlight the selected pointer / move it next to the current cursor. |
| Delete settings | Deletes the selected pointer's settings (not for a connected device). |
| Help | Opens this help (`F1`). |
| Pages on the right | Switch pages with the tabs at the top (`Ctrl+PageUp` / `Ctrl+PageDown`). |

The gray text below a setting explains it.

# Pointer settings <!-- pointer -->

These pages appear when a pointer is selected in the list. Their settings apply to that pointer (device) only.

## General

- **Name, tags**: the name appears when identifying and next to the pointer. Tags are comma separated and narrow the list.
- **Use this device with MultiMouse**: when off, the device goes back to being a normal mouse that moves the system pointer.
- **Device**: product name, kind and device key (the identifier the settings are tied to).
- **Make this mouse the main one**: picks the mouse that moves the system pointer. Takes effect after a restart or when the device is plugged in again.
- A touchpad has a pointer of its own, like a mouse. Touch screens and pens move the system pointer, as on Windows.

## Movement

- **Mode**
  - **System settings (libinput)**: moves as set in the desktop's mouse settings.
  - **Hardware**: no acceleration; one count of the mouse is one pixel.
  - **Custom**: sensitivity, acceleration, acceleration start, speed cap and horizontal/vertical scale.
  - **Acceleration curve**: drag points to shape a curve, with an optional separate vertical curve.
- **Invert horizontal / vertical**: reverses the direction of movement.

## Buttons

- **Button mapping**: give the left, right, middle, back and forward buttons another button, double click, copy/paste and the like, keys (for example `Ctrl+C`), autoscroll, gesture, auto click, macro, drag lock, precision movement or nothing. Type the keys or the macro name in the box on the right.
- **Wheel**: invert vertical and horizontal scrolling, and the autoscroll speed.
- **Mouse gestures**: hold a button mapped to "Gesture" and draw a shape (for example, left means "Back"). Releasing without moving is a normal click.

## Window

- **Standard**: works on the window under the pointer.
- **Only inside a set window**: keeps the pointer inside the window that matches the application (process name) and title text. "Take from the front window" fills in the application you are using.

## Display

- **Monitors to use**: the pointer moves only on the checked monitors. With none checked it uses all of them.
- **Monitor to map to**: maps a pen, touch screen or absolute device to one monitor.
- **Screen edges**: stop (normal), wrap to the other side, or stick at the border between monitors.

## Appearance

- The system cursor stays as it is, and each pointer gets a mark in its color next to it (when there are two or more pointers).
- **Mark shape** (colored dot beside the cursor, arrow, circle, crosshair, dot), **color, outline color, size, opacity**, always show the name.
- **Pen**: size by pressure, and the look and color of the eraser end.

## Highlight

Choose the color, radius and width of a ring or halo, and when it shows (always, a ripple on click, when moved after resting). All are off by default.

## Assist

- **Collaboration**: a "view-only" pointer does not click or scroll. While the "priority pointer" is in use, the other pointers cannot click (for teachers).
- **Accessibility**: hide when not moved, click when the pointer rests (dwell click), click sounds.
- **Keyboard pairing (experimental)**: keys typed on a paired keyboard go to the window under this pointer.

## Automation

See "Automation".

# Automation <!-- macro -->

Each mouse can run an auto clicker and macros. Turn this off on the "Features" page of the global settings.

> Automation stops at any time with another button of that mouse, `Ctrl+Alt+Shift+X`, or "Stop auto click and macros" in the tray menu.

## Auto clicker

| Setting | What it does |
|---|---|
| Button | Left, right, middle, back, forward. One click is single, double or triple. |
| Interval | In milliseconds. |
| Interval jitter | Varies each interval within this percentage. |
| Hold time | How long the button stays down in one click. |
| Count | Stops after this many clicks. 0 runs until stopped. |
| Click a fixed position | Clicks the given X and Y (0, 0 is the top left of the screen) instead of the pointer position. |
| Stop when the mouse moves | When started by a hotkey or the like, moving the mouse stops it. |
| On/off hotkey | For example `Ctrl+Alt+F1`. Empty means none. |

There are three ways to start: map "Auto click while held" or "Auto click on/off" to a button on the "Buttons" page, press the hotkey, or press "Start / stop".

## Macros

- "Add" creates a macro with a name, repeat count (0 runs until stopped), speed and hotkey.
- Write one step per line in the steps box, or insert steps from the "Insert step..." list. A mistake is reported with its line and what is wrong.
- **Record**: press "Record" and use that mouse; your actions become steps. End the recording with `Ctrl+Alt+Shift+X` or the tray menu.
- Run a macro with "Run / stop", its hotkey, or "Run macro..." on the "Buttons" page (macro name in the box on the right).

| Step | What it does |
|---|---|
| `click left` / `click right 3` | Click (the number is the count). Buttons are `left` `right` `middle` `back` `forward` |
| `double left` / `triple left` | Double click / triple click |
| `down left` ... `up left` | Hold down / release (drag). Released automatically when stopped. |
| `move 500 300` | Move to that screen position (pixels) |
| `moveby 50 0` | Move from the current position |
| `center` / `return` | Move to the center of the monitor / back to where the macro started |
| `wheel 3` / `wheel -3` / `hwheel 2` | Turn the wheel up / down / sideways (notches) |
| `keys Ctrl+C` | Send keys to the front window |
| `text Hello` | Type text |
| `wait 500` / `wait 300-800` / `wait 2s` | Wait (milliseconds; a range is random, `s` is seconds) |
| `repeat 5` ... `end` | Repeat the steps in between (0 until stopped; up to 8 levels) |
| `# note` | From `#` to the end of the line is a note |

The steps are the same as in the Windows version, Japanese step names included.

    # Example: click two places in turn, then go back
    repeat 10
      move 400 300
      click left
      wait 300-500
      move 800 300
      double left
      wait 1s
    end
    return

## Other mouse features

- **Drag lock** (mapped on the "Buttons" page): each press toggles between holding the left button down and releasing it.
- **Precision movement** (mapped on the "Buttons" page): the pointer moves slowly while the button is held. Set the speed on the "Automation" page.

# Global settings <!-- global -->

These pages appear when "⚙ Global settings" at the top of the list is selected.

## Basics

- **Enable multi-pointer**, start at login, start in the tray only, display language (after a restart), always show names.
- **Hotkeys**: on/off, highlight all pointers, show names, menu. Empty means none. A key used by another application cannot be registered; the page says so.
- **Not available on Linux**: see "Linux limitations".

## Settings window

See "Settings window look".

## Features

Turn features on or off. A feature that is off is hidden in the settings and does nothing. Features Linux cannot provide are gray and cannot be chosen.

## Presentation

Gather pointers, screen annotation, spotlight, magnifier, stop clicks of all but the priority pointer, and stop automation, with their hotkeys and the line width, dimming, zoom and so on. When no priority pointer is connected, "stop clicks of all but the priority pointer" leaves only the pointer used last able to click. Annotation and the spotlight need window compositing.

## Devices

The main mouse, pen priority (dim the mouse pointers and stop their clicks while the pen is used), touch (palm rejection, marks at pen and touch positions), gamepad as a pointer, keyboard pairing and the device test.

## Profiles

Save the current settings under a name and switch between them (class, presentation and so on). "Per application profiles" switches by the front application (process name and title).

## Maintenance

- **Updates**: check for and install a new version. Every downloaded file is verified by SHA-256 before it replaces the old one.
- **Settings backup**: number of automatic backups, back up now, restore from a backup, export and import.
- **Diagnostic report**: saves the log, settings and device list in one zip file.
- **Troubleshooting**: puts the input devices back and applies the settings again.

# Settings window look <!-- look -->

Change these on the "Settings window" page of the global settings.

| Setting | What it does |
|---|---|
| Theme | Light / dark / system (follow the desktop theme). |
| Text size | 90 to 150 %. |
| Row spacing | Space between rows of settings. Takes effect the next time a page opens. |

# Tray menu and hotkeys <!-- tray -->

Click the MultiMouse icon in the panel, or press `Ctrl+Alt+Shift+M`.

- Use pointers (on/off) / Open settings
- Pointers (choosing one summons it next to the current cursor)
- Show pointer names / Gather pointers / Draw on screen / Spotlight / Magnifier / Stop clicks of all but the priority pointer (when the feature is on)
- Stop auto click and macros ("Stop recording" while recording)
- Help / Quit

| Hotkey (default) | Action |
|---|---|
| `Ctrl+Alt+Shift+F12` | Turn multi-pointer on/off |
| `Ctrl+Alt+Shift+F11` | Highlight all pointers |
| `Ctrl+Alt+Shift+F10` | Show pointer names |
| `Ctrl+Alt+Shift+M` | Open the tray menu |
| `Ctrl+Alt+Shift+X` | Stop all automation |
| `Ctrl+Alt+Shift+G` / `D` / `S` / `Z` / `L` | Gather pointers / annotate / spotlight / magnifier / stop the other pointers' clicks |
| `Esc` (while annotating) | End annotation mode |
| `F1` (settings window) | Open help |

# Devices and pointers <!-- devices -->

- **One pointer per device**: the several inputs of one mouse (macro buttons, a keyboard function and so on) share one pointer.
- **USB hubs**: separate mice on the same hub get separate pointers.
- **Several mice on one receiver** (Logitech Unifying and the like): Linux shows each mouse as its own device, so each gets its own pointer.
- **Main**: the first mouse moved (or the one chosen as main) moves the system pointer. Touch screens and pens move the system pointer too. A touchpad counts as a mouse.
- The pointer of an unplugged mouse is removed after 10 minutes. Plugging it in before then brings back the same pointer.
- Settings follow a mouse that is plugged into another USB port.

# Requirements <!-- requirements -->

| Item | Requirement |
|---|---|
| OS | Linux. Made mainly for Ubuntu and Debian (Fedora and Arch are expected to work) |
| Session | X11 (Xorg). Wayland is not supported |
| Python | 3.9 or later |
| Packages | GTK 3 for Python and the X libraries. The installer checks them and, after asking, installs what is missing (needs the administrator password) |

## Using an X11 session

| System | How |
|---|---|
| Ubuntu 24.04 LTS | On the login screen choose your name, then "Ubuntu on Xorg" with the gear at the bottom right, and log in |
| Ubuntu 25.10 or later (including 26.04 LTS) | The standard desktop (GNOME) has no X11 session. Install Xfce with `sudo apt install xubuntu-desktop` and choose the Xfce session on the login screen, or use Xubuntu from the start |
| Kubuntu 25.10 or later | Install `sudo apt install plasma-session-x11` and choose the X11 session on the login screen |
| Debian 12 and 13 (GNOME) | Choose "GNOME on Xorg" with the gear on the login screen |
| Xubuntu, Linux Mint (Cinnamon, MATE, Xfce) | X11 by default: nothing to change |

To see the type of the current session, run `echo $XDG_SESSION_TYPE` in a terminal (`x11` works).

# Linux limitations <!-- linux -->

The Linux version uses the same settings file format and features as the Windows version. The features below cannot be provided by the X Window System, so they are missing or work differently.

| Windows feature | Linux version |
|---|---|
| Wayland | Not supported. An X11 (Xorg) session is needed. |
| Pointers on the lock and login screens, helper service, administrator windows | Not available. The lock and login screens do not separate pointers. |
| Tab level targets, settings for when an application hides the cursor | Not available. Pointers work per window. |
| Cursor images per state, drawing the Windows pointer shape in color | Not available. A colored mark appears next to the system cursor. |
| Per-pointer double-click speed, scroll lines and pointer trails | Not available (in X11 these are application settings). |
| A touch pointer per finger, sending simultaneous use as touch | Not available. Touch moves the system pointer. |
| Hiding from screen capture, real cursor owner indicator | Not available. Every pointer is a real pointer, so no owner indicator is needed. |
| Annotation, spotlight, pointer marks | Need window compositing. Without it the marks are small colored dots and annotation and the spotlight are unavailable. |

Some applications may behave oddly when several pointers are used at once, because many X11 applications assume a single pointer.

# Troubleshooting <!-- trouble -->

| Problem | What to do |
|---|---|
| The mouse does not move as expected | Turn it off with `Ctrl+Alt+Shift+F12` and fix the settings, or start with `Shift` held (safe mode). |
| A mouse stopped working or a setting stays changed | Run `multimouse --restore` in a terminal. If that does not help, log out and in again. |
| "Does not run in a Wayland session" at start | Log in again with an X11 (Xorg) session. See "Requirements" for how. |
| The installer says to install the required packages | Install them with the commands shown, or run it again in a terminal and answer "Y". |
| "MultiMouse cannot start because these were not found" at start | Run `sh MultiMouse-Linux-Setup.sh --check` (with the zip: `./install.sh --check` in the extracted folder) and install the packages it shows. |
| No icon in the panel | Install an AppIndicator extension (on GNOME, "AppIndicator and KStatusNotifierItem Support"), or open the menu with `Ctrl+Alt+Shift+M`. |
| Annotation and spotlight are unavailable | Turn on window compositing in the desktop. |
| A hotkey does nothing | "Basics" in the global settings lists keys that could not be registered. Choose another key. |
| The gamepad does not work | Turn on "Use gamepads as pointers" in the global settings, Devices. On distributions without systemd, membership of the `input` group may be needed. |
| The magnifier makes things slow | While shown, the magnifier keeps reading the screen. Make it smaller in the global settings, Presentation, or close it when done. |
| Cause unknown | Use "Save diagnostic report..." under "Maintenance" and attach the zip to your question. |

# Uninstalling <!-- uninstall -->

1. Quit MultiMouse ("Quit" in the tray menu, or `multimouse --quit`).
2. In a terminal, run `~/.local/share/multimouse/install.sh --uninstall` (`sh MultiMouse-Linux-Setup.sh --uninstall` with the download kit does the same). It restores the input device settings and removes autostart, the application list entry, the `multimouse` command and the program.
3. To delete the settings as well, add `--purge` after `--uninstall`.

> If you used the zip without installing it, turn off "Start at login" on the global "Basics" page, quit MultiMouse and delete the extracted folder. The settings stay in `~/.config/multimouse/`.

# Files and security <!-- files -->

## Where things are stored

| What | Where |
|---|---|
| Settings | `~/.config/multimouse/settings.json` (backups in `backups/`) |
| Log, restore record | `~/.local/state/multimouse/` |
| Program | `~/.local/share/multimouse/` (command: `~/.local/bin/multimouse`) |
| Autostart | `~/.config/autostart/multimouse.desktop` |

The settings file has the same format as on Windows, and an exported file can be imported in the Windows version (device identifiers differ between the systems, so pointer settings do not carry over).

## Network and safety

- MultiMouse goes online only to check for updates (it only reads the latest published version number; turn off "Check at start and every few hours" under "Maintenance") and to download an update you chose. Settings, logs and input are never sent.
- Updates are fetched over https and every file is verified by SHA-256 before it is replaced.
- MultiMouse does not use administrator (root) rights. It changes input device settings through the X server and undoes them when it ends or is turned off.
- Macro steps are stored in the settings file. Check the macros in a settings file from someone else before importing it.
- Keys typed are never recorded or sent. They are only used to detect hotkeys and for keyboard pairing.
