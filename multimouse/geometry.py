"""Monitor geometry: barriers for allowed monitors and sticky edges, clamping, wrapping."""

from dataclasses import dataclass


@dataclass(frozen=True)
class Rect:
    name: str
    x: int
    y: int
    w: int
    h: int

    @property
    def right(self):
        return self.x + self.w

    @property
    def bottom(self):
        return self.y + self.h

    def contains(self, px, py):
        return self.x <= px < self.right and self.y <= py < self.bottom


def rects(monitors):
    return [Rect(m.name, m.x, m.y, m.width, m.height) for m in monitors]


def allowed_rects(monitors, names):
    """Monitors a pointer may use (all of them when names is empty or matches none)."""
    rs = rects(monitors)
    chosen = [r for r in rs if r.name in names] if names else []
    return chosen or rs


def _shared(a, b):
    """Segments (x1, y1, x2, y2) where monitor b touches monitor a."""
    out = []
    lo, hi = max(a.y, b.y), min(a.bottom, b.bottom)
    if hi > lo:
        if a.right == b.x:
            out.append((a.right, lo, a.right, hi))
        if b.right == a.x:
            out.append((a.x, lo, a.x, hi))
    lo, hi = max(a.x, b.x), min(a.right, b.right)
    if hi > lo:
        if a.bottom == b.y:
            out.append((lo, a.bottom, hi, a.bottom))
        if b.bottom == a.y:
            out.append((lo, a.y, hi, a.y))
    return out


def confine_segments(monitors, names):
    """Barriers between the allowed monitors and the others."""
    rs = rects(monitors)
    allowed = allowed_rects(monitors, names)
    if len(allowed) == len(rs):
        return []
    others = [r for r in rs if r not in allowed]
    segs = []
    for a in allowed:
        for b in others:
            segs.extend(_shared(a, b))
    return segs


def sticky_segments(monitors, names):
    """Borders between two allowed monitors (each once)."""
    allowed = allowed_rects(monitors, names)
    segs = []
    for i, a in enumerate(allowed):
        for b in allowed[i + 1:]:
            segs.extend(_shared(a, b))
    return segs


def window_segments(x, y, w, h):
    """The four sides of a window rectangle (the pointer stays inside)."""
    return [(x, y, x + w, y), (x, y + h, x + w, y + h), (x, y, x, y + h), (x + w, y, x + w, y + h)]


def bounds(rs):
    return (min(r.x for r in rs), min(r.y for r in rs), max(r.right for r in rs), max(r.bottom for r in rs))


def clamp(rs, px, py):
    """The nearest point to (px, py) on one of the rectangles."""
    best = None
    for r in rs:
        cx = min(max(px, r.x), r.right - 1)
        cy = min(max(py, r.y), r.bottom - 1)
        d = (cx - px) ** 2 + (cy - py) ** 2
        if best is None or d < best[0]:
            best = (d, cx, cy)
    return (best[1], best[2]) if best else (px, py)


def wrap(rs, px, py, dx, dy):
    """Where a pointer at (px, py) moving by (dx, dy) comes back when it wraps.

    None when it does not leave the area; otherwise the point on the opposite side, keeping
    the distance it went past the edge (as the Windows version does)."""
    x0, y0, x1, y1 = bounds(rs)
    nx, ny = px + dx, py + dy
    wrapped = False
    if nx < x0 and dx < 0:
        nx, wrapped = nx + (x1 - x0), True
    elif nx >= x1 and dx > 0:
        nx, wrapped = nx - (x1 - x0), True
    if ny < y0 and dy < 0:
        ny, wrapped = ny + (y1 - y0), True
    elif ny >= y1 and dy > 0:
        ny, wrapped = ny - (y1 - y0), True
    if not wrapped:
        return None
    return clamp(rs, nx, ny)


def at_edge(rs, px, py, dx, dy):
    """True when the pointer is at the outer edge of the area and pushes outwards."""
    x0, y0, x1, y1 = bounds(rs)
    return (dx < 0 and px <= x0) or (dx > 0 and px >= x1 - 1) or (dy < 0 and py <= y0) or (dy > 0 and py >= y1 - 1)


def monitor_at(rs, px, py):
    for r in rs:
        if r.contains(px, py):
            return r
    return None


def absolute_matrix(screen_w, screen_h, r):
    """Coordinate Transformation Matrix mapping an absolute device to monitor r."""
    return [r.w / screen_w, 0.0, r.x / screen_w,
            0.0, r.h / screen_h, r.y / screen_h,
            0.0, 0.0, 1.0]


def relative_matrix(sx, sy):
    return [sx, 0.0, 0.0, 0.0, sy, 0.0, 0.0, 0.0, 1.0]


def spread_around(cx, cy, n, radius=60):
    """n points in a circle around (cx, cy) (gathering pointers)."""
    import math
    if n <= 0:
        return []
    if n == 1:
        return [(cx + radius, cy)]
    return [(cx + radius * math.cos(2 * math.pi * i / n), cy + radius * math.sin(2 * math.pi * i / n))
            for i in range(n)]
