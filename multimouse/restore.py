"""What MultiMouse changed on input devices, so it can be put back.

Original property values and button maps are written down (by device name)
before they are changed. A clean exit puts them back and deletes the record;
after a crash the next start (or "multimouse --restore") does it.
"""

import json
import os

from . import config


class Record:
    def __init__(self, path=None):
        self.path = path or os.path.join(config.state_dir(), "restore.json")
        self.props = {}      # device name -> {property: values}
        self.maps = {}       # device name -> button map
        self.floating = []   # device names detached from their master
        self.disabled = []   # device names turned off (palm rejection)
        self._dirty = False

    def load(self):
        try:
            with open(self.path, encoding="utf-8") as f:
                d = json.load(f)
        except (OSError, ValueError):
            return False
        self.props = d.get("props") or {}
        self.maps = d.get("maps") or {}
        self.floating = d.get("floating") or []
        self.disabled = d.get("disabled") or []
        return True

    def empty(self):
        return not (self.props or self.maps or self.floating or self.disabled)

    def save(self):
        if not self._dirty:
            return
        self._dirty = False
        if self.empty():
            self.delete()
            return
        try:
            config.atomic_write(self.path, json.dumps({
                "props": self.props, "maps": self.maps, "floating": self.floating, "disabled": self.disabled,
            }, ensure_ascii=False))
        except OSError:
            pass

    def delete(self):
        try:
            os.remove(self.path)
        except OSError:
            pass

    def note_prop(self, name, prop, values):
        d = self.props.setdefault(name, {})
        if prop not in d:
            d[prop] = values
            self._dirty = True

    def note_map(self, name, mapping):
        if name not in self.maps:
            self.maps[name] = list(mapping)
            self._dirty = True

    def set_floating(self, name, on):
        if on and name not in self.floating:
            self.floating.append(name)
            self._dirty = True
        elif not on and name in self.floating:
            self.floating.remove(name)
            self._dirty = True

    def set_disabled(self, name, on):
        if on and name not in self.disabled:
            self.disabled.append(name)
            self._dirty = True
        elif not on and name in self.disabled:
            self.disabled.remove(name)
            self._dirty = True

    def apply(self, display):
        """Puts every recorded value back and removes MultiMouse's master devices."""
        from . import x11
        devs = display.devices()
        core_ptr = next((d.id for d in devs if d.use == x11.XIMasterPointer and d.name == "Virtual core pointer"), 2)
        core_kbd = next((d.id for d in devs if d.use == x11.XIMasterKeyboard and d.name == "Virtual core keyboard"), 3)
        for d in devs:
            if d.use == x11.XIMasterPointer and d.name.startswith("MultiMouse:"):
                display.remove_master(d.id, core_ptr, core_kbd)
        display.sync()
        devs = display.devices()
        for d in devs:
            if d.is_master:
                continue
            if d.name in self.floating and d.use == x11.XIFloatingSlave:
                display.attach(d.id, core_ptr if d.is_pointer else core_kbd)
            for prop, values in self.props.get(d.name, {}).items():
                display.set_prop(d.id, prop, values)
            if d.name in self.maps:
                display.set_button_map(d.id, self.maps[d.name])
            if d.name in self.disabled:
                display.set_prop(d.id, "Device Enabled", [1])
        display.sync()
        self.props, self.maps, self.floating, self.disabled = {}, {}, [], []
        self.delete()
