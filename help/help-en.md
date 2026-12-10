<!--
MultiMouse help: the source of the window opened by Help (F1) in the settings, built into MultiMouse.exe.
A subset of Markdown: "# Topic" is one entry of the list on the left, and the HTML comment at the end
of that line its id (the name the settings window opens it by), "## " a heading, "- " a bullet (indent 2 for nested), "1. " a numbered
step, "> " a warning, "| a | b |" a table, 4 spaces code, **bold**, `code`. Both languages keep the
same topics, ids and number of headings (checked by a test).
-->

**MultiMouse Help**: the same content as Help (F1) in the app. 日本語: [help-ja.md](help-ja.md)

# Getting started <!-- start -->

MultiMouse gives every mouse, pen and touch screen on the PC its own pointer, each moved and set up separately.

1. Start **MultiMouse** from the Start menu (portable version: `MultiMouse.exe`). The first time, the settings window opens and an icon appears in the notification area.
2. Move a mouse: its pointer appears and is added to the list on the left of the settings window.
3. Pick a pointer in the list and change its settings on the right. Changes apply and are saved at once.
4. Closing the settings window leaves MultiMouse running. To quit, choose **Exit** in the tray menu.

On the first start MultiMouse asks whether to use the helper service. With it, pointers also work over administrator windows such as Task Manager and on the lock screen.

# When something goes wrong <!-- first -->

> If you cannot use the mouse any more, press `Ctrl+Alt+Shift+F12` first. It turns multiple pointers off and gives you the normal mouse back.

| Action | Result |
|---|---|
| `Ctrl+Alt+Shift+F12` | Turns multiple pointers on or off |
| `Ctrl+Alt+Shift+M` | Opens the tray menu (arrow keys and Enter) |
| `Ctrl+Alt+Shift+X` | Stops every auto clicker, macro and recording |
| Hold `Shift` while starting | Safe mode: the pointer features stay off and only the settings window opens |

- If no mouse can reach the settings window, choose **Remove all pointer restrictions** in the tray menu. MultiMouse's own windows can always be reached by every pointer, whatever its limits.
- See **Troubleshooting** for more symptoms.

# The settings window <!-- window -->

| Part | What it does |
|---|---|
| List on the left | The pointers (devices). **⚙ Global settings** at the top holds what all pointers share. Gray: not connected; green: in use. |
| Filter box | Narrows the list by part of a name, tag or device name. |
| Also show devices without a pointer | Also lists devices never moved and inputs merged into another one. |
| Highlight by tag | Highlights all pointers with the same tag (for example "Group A"). |
| Identify / Highlight | **Identify** shows every pointer's name for a few seconds; **Highlight** highlights the selected pointer. |
| Delete settings | Deletes the selected pointer's settings. Moving the device creates them again with defaults. |
| Help | Opens this help (`F1`). |
| Pages on the right | Switch pages with the tabs at the top (`Ctrl+Tab` / `Ctrl+Shift+Tab`). |

The gray text under each setting explains it.

# Pointer settings <!-- pointer -->

These pages appear when you pick a pointer in the list. They change only that pointer (device).

## General

- **Name, tags, note**: the name appears when identifying; tags (comma separated) are for searching and highlighting groups.
- **Enable this pointer**: when off, the device's input is ignored.
- **Device information**: product name, connection and identifiers, useful when asking for help.
- **Reset look and behavior**: resets everything except the name and tags.

## Movement

- **Speed mode**
  - **Follow Windows settings**: uses Windows' pointer speed and "Enhance pointer precision".
  - **Follow the mouse's own DPI**: uses the movement the mouse reports, as set with the maker's tool.
  - **Custom**: sensitivity, acceleration, maximum gain and horizontal/vertical factors. In the acceleration curve you can drag points to draw your own curve.
- **Invert** the horizontal or vertical direction.

## Buttons

- **Button mapping**: give each button another button, a key combination (for example `Ctrl+C`), Back/Forward, auto scroll, auto clicking, a macro, drag lock, precision movement and more. Key combinations and macro names go in the box on the right.
- **Wheel**: invert vertical or horizontal scrolling; auto scroll speed.
- **Mouse gestures**: draw a shape while holding a button (for example left = Back).

## Windows & tabs

- **Window and tab this pointer uses**: with "Windows standard" the pointer uses the window (and tab) it clicked. With "Use a specific window and tab" pick one from the list or give text contained in the app, window or tab name. It finds the window again after it was reopened.
- **Keep the pointer inside this window**: the pointer cannot leave the window. To release it, choose "Temporarily unlock window and display limits" in the tray menu.
- Two pointers tied to different tabs of the same window take turns: while one holds a button, a click of the other neither switches the tab nor reaches the window.
- **When a game or video hides the cursor**: whether this pointer stays visible then.

## Displays

- **Displays this pointer uses**: all, or only the checked displays.
- **Display for the input area**: where pen tablets, pens and touch screens (devices that point at a screen position) are mapped.
- **Screen edges**: wrap around to the other side, stop briefly at display borders, and so on.

## Appearance

- **Shape**: by default "Windows pointer" (the shape and size chosen in Windows, drawn in this pointer's color). Arrow, circle, cross and dot are also available.
- **Colors, size, opacity**, always showing the name, enlarging on high DPI.
- **Images per state**: `.cur` / `.ani` / `.ico` / `.png` and other images for normal, text select, busy and other states. Shapes such as text select follow what is under that pointer and do not affect other pointers.

## Highlight

Color, strength and size of rings and halos, and when they appear (always, a ripple on clicks, when moving after a pause, the `Ctrl` key). All off by default.

## Assist

- **Collaboration**: a "view-only pointer" does not click or scroll; while the "priority pointer" is in use, other pointers cannot click (for teachers).
- **Accessibility**: hide when not moved, click when the pointer stops (dwell click), click sounds.
- **Keyboard (experimental)**: pair a keyboard with this pointer to send its keys to this pointer's window.
- **Pen**: size by pressure, the eraser end's look, keeping the pointer out of recordings and screen sharing.

## Automation

See the **Automation** topic.

## Windows settings

Swap buttons, double-click speed, pointer speed, ClickLock, wheel scroll amount and other Windows mouse settings for this pointer only. Only items with "Override" on change; the rest follow Windows.

# Automation <!-- macro -->

Each mouse can have its own auto clicker and macros. They are installed when **Automation** is chosen in the setup (always in the portable version) and can be turned off on the **Features** page of the global settings.

> Automation stops at any time with another button of that mouse, `Ctrl+Alt+Shift+X`, or "Stop all auto clickers and macros" in the tray menu. It never sends input to administrator windows (such as Task Manager) or the lock screen.

## Auto clicker

| Setting | Meaning |
|---|---|
| Button to click | Left, right, middle, back, forward. Single / double / triple. |
| Interval | In milliseconds; clicks per second are shown on the right. |
| Interval variation | Varies each interval by up to this share. |
| Hold time | How long the button stays down per click. |
| Count | Stops after this many clicks; 0 runs until stopped. |
| Click a fixed position | Clicks the given X, Y (top left of the screen is 0, 0) instead of the pointer position. |
| Stop when the mouse moves | When started by on/off or a hotkey, moving the mouse stops it. |
| On/off hotkey | For example `Ctrl+Alt+F1`. Empty: none. |

There are three ways to start it: assign "Auto click while held" or "Auto clicker on/off" to a button on the **Buttons** page, press the hotkey, or press **Start auto clicking now**.

## Macros

- **Add** creates a macro; give it a name, a hotkey, a repeat count (0 = until stopped) and a speed (25–400 %).
- Write one action per line under **Steps**, or pick one from the list below and press **Insert step**. A mistake is reported with its line and what is wrong.
- **Record**: press **Record** and use that mouse; your actions become steps. Press **Stop recording** when done. Clicks on MultiMouse's own windows are not recorded.
- Run it with **Run**, its hotkey, or "Run a macro…" on the **Buttons** page (macro name in the box on the right).

| Step | Meaning |
|---|---|
| `click left` / `click right 3` | Click (the number is the count). Buttons: `left` `right` `middle` `back` `forward` |
| `double left` / `triple left` | Double / triple click |
| `down left` … `up left` | Hold / release a button (drag). Released automatically when stopped. |
| `move 500 300` | Move to that screen position (pixels) |
| `moveby 50 0` | Move from the current position |
| `center` / `return` | To the middle of the display / back to where the macro started |
| `wheel 3` / `wheel -3` / `hwheel 2` | Turn the wheel up / down / sideways (notches) |
| `keys Ctrl+C` | Send a key combination to the foreground window |
| `text Hello` | Type text |
| `wait 500` / `wait 300-800` / `wait 2s` | Wait (milliseconds; a range picks a random time in it; `s` = seconds) |
| `repeat 5` … `end` | Repeat the steps in between (0 = until stopped; up to 8 levels) |
| `# note` | From `#` to the end of the line is a note |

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

## Other mouse tools

- **Drag lock** (assigned on the **Buttons** page): each press holds or releases the left button.
- **Precision movement** (assigned on the **Buttons** page): the pointer moves slowly while the button is held. The speed is set on the **Automation** page.

# Global settings <!-- global -->

These pages appear when you pick **⚙ Global settings** at the top of the list.

## Basics

- **Enable multiple pointers**, **Hide the Windows cursor** (recommended), **Hide the pointer where an app shows its own cursor** (so games do not show two).
- **Simultaneous use**: "Hybrid" sends a second simultaneous press as touch, so two people can drag at once; "Mouse only" ignores it.
- **Hover hold time**: when pointers move at the same time, how long the last moved one keeps hovering.
- Start with Windows, start in the tray, always show names, and more.
- **Hotkeys**: on/off, highlight all pointers, show names, menu, stop automation. Empty: not used.
- **Language**: automatic / 日本語 / English (after a restart).

## Window

See the **Look of the settings window** topic.

## Features

Turns features on or off. Features that are off are hidden from the settings window and do nothing. Features that are not installed can be added with "Add or remove features with the setup...".

## Presenting

Gather pointers, draw on the screen, spotlight, magnifier, stop clicks of all but the priority pointer, show who holds the real cursor, keyboard pairing. Each has a hotkey and a "… now" button.

## Device

Pen first (fade the mice and ignore their clicks while the pen is in use), touch (a pointer per finger, palm rejection), gamepads as pointers.

## Profiles

Save the current settings under a name and switch between them (class, presentation, ...). "Switch per app" changes the profile with the foreground app.

## Maintenance

- **Backup**: automatic backups, back up now, restore, export and import.
- **Troubleshooting**: save diagnostics (log, settings and device list in one zip), device test.
- **Updates**: check for a new version and update. The installed version runs the setup; the portable version replaces `MultiMouse.exe` and the English text file. Downloads are checked against their SHA-256 first. **Update from file...** updates from a file you have.
- **Helper service**: pointers over administrator windows, the taskbar and the lock screen (needs administrator approval). Turning it off removes the service and its copied files.
- **Uninstall…**, open the settings or log folder.

# Look of the settings window <!-- look -->

Change it on the **Window** page of the global settings. Changes apply at once.

| Setting | Meaning |
|---|---|
| Theme | Light / dark / follow Windows. High contrast uses the Windows colors. |
| Text and window size | 90–150 %. Text, buttons and boxes grow together. |
| Row spacing | Space between settings. More is easier to read; less fits more on a page. |
| Slider size | Size of the slider knobs. "Large" suits touch and pens. |

# Tray menu and hotkeys <!-- tray -->

Right-click the MultiMouse icon in the notification area, or press `Ctrl+Alt+Shift+M`.

- Update to new version … (only when one is available)
- Open settings / Enabled / Show pointer names / Highlight all pointers
- Gather pointers / Drawing mode / Spotlight / Magnifier / Stop clicks of all but the priority pointer (when that feature is on)
- Stop all auto clickers and macros (when automation is on)
- Profiles (when there are any)
- **Temporarily unlock window and display limits**: every pointer moves freely for a while, without changing settings. Choose it again to end it.
- **Remove all pointer restrictions**: removes window/tab ties, display limits, screen edge behavior, view-only and locks of other pointers, also for devices not connected now (asks first).
- Window and tab per pointer (not fixed / fixed to the last window / keep inside the window, ...)
- Device test / Help / Exit

| Hotkey (default) | Action |
|---|---|
| `Ctrl+Alt+Shift+F12` | Multiple pointers on/off |
| `Ctrl+Alt+Shift+F11` | Highlight all pointers |
| `Ctrl+Alt+Shift+F10` | Show pointer names |
| `Ctrl+Alt+Shift+M` | Open the tray menu |
| `Ctrl+Alt+Shift+X` | Stop all automation |
| `Ctrl+Alt+Shift+G` / `D` / `S` / `Z` / `L` | Gather / draw / spotlight / magnifier / stop the other pointers' clicks |
| `F1` (settings window) | Open the help |

# Devices and pointers <!-- devices -->

- **One device, one pointer**: over USB or Bluetooth, all inputs of one mouse (its macro buttons, built-in auto clicker, keyboard functions, ...) share one pointer.
- **USB hubs**: separate mice on the same hub get separate pointers.
- **Several mice on one receiver** (Logitech Unifying and the like): Windows sees one device, so there is one pointer. Use one receiver per mouse.
- A pen has a pointer while it is near the screen; a touch screen has one per finger.
- A **touchpad** has one pointer of its own, like a mouse. Moving, tapping and two-finger scrolling follow the Windows touchpad settings and act at that pointer.
- Inputs that cannot be told apart, such as remote control or other software, share one pointer.
- A mouse moved to another USB port keeps its settings.

# Troubleshooting <!-- trouble -->

| Problem | What to do |
|---|---|
| The mouse does not move as expected | Turn MultiMouse off with `Ctrl+Alt+Shift+F12` and fix the settings, or hold `Shift` while starting it (safe mode). |
| No pointer can reach the settings window | Tray menu (`Ctrl+Alt+Shift+M`) → **Remove all pointer restrictions**. |
| Cannot click on Task Manager and similar windows | Turn on the helper service under **Maintenance**, or use **Restart as administrator**. |
| No pointers on the lock screen | Turn on the helper service. Without it, the lock screen shows the normal Windows cursor. |
| Auto clicking or a macro does not stop | Press `Ctrl+Alt+Shift+X` or another button of that mouse. |
| The cursor does not come back | Run `MultiMouse.exe --restore`, or sign out. |
| Windows Defender blocked it | See "If Windows Defender detects it" under "Files and security". |
| Unknown cause | Use **Save diagnostics...** under **Maintenance** and attach the zip to your report. |

# Uninstall <!-- uninstall -->

- **Installed version**: in Windows **Settings → Apps → Installed apps**, choose **Uninstall** for MultiMouse. It quits MultiMouse, removes the helper service, autostart, shortcuts, the program folder, temporary files, downloaded updates and the settings and logs, and restores the mouse settings (you can keep the settings).
- **Portable version**: press **Uninstall…** on the **Maintenance** page. It removes autostart, the helper service and the restore record, restores the mouse settings and deletes the MultiMouse files (the unpacked folder goes too when nothing else is in it).
- If the exe is already gone, `tools\MultiMouse-Cleanup.bat` does the same clean-up.

# Files and security <!-- files -->

## Locations

| What | Where |
|---|---|
| Settings | `%APPDATA%\MultiMouse\config.json` (backups in `backups\`) |
| Log | `%LOCALAPPDATA%\MultiMouse\multimouse.log` |
| Program | All users: `C:\Program Files\MultiMouse\` / this user: `%LOCALAPPDATA%\Programs\MultiMouse\` |

## Network and safety

- MultiMouse connects to the internet only to check for updates (it reads the latest version number; on by default, turn off with "Check automatically" under **Maintenance**) and to download an update you chose. It never sends settings, logs or what you type.
- Macro steps are stored in the settings file. Before loading a settings file from someone else, check its macros.
- This help is built into MultiMouse.exe and needs neither the internet nor a browser.
- What you type is never recorded or sent. Keys are read only to detect hotkeys and for keyboard pairing.

## If Windows Defender detects it

MultiMouse reads input and runs with UI Access, which antivirus software can mistake for malware.

1. Compare the hash of the downloaded file with `SHA256SUMS.txt` at the download location. Do not use the file if they differ.

   ```powershell
   Get-FileHash .\MultiMouse-Setup.exe -Algorithm SHA256
   ```

2. If they match, it is most likely a false positive: report it as "Home customer" at https://www.microsoft.com/wdsi/filesubmission.
3. Update the definitions ("Windows Security" > "Virus & threat protection" > "Protection updates") and try again.

> Excluding a whole folder is not recommended: real malware placed in it would go undetected too.
