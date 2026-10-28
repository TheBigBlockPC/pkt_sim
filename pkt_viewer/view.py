"""Camera and display-only layout; never mutates the decoded document."""

from dataclasses import dataclass
import math


@dataclass
class Camera:
    x: float = 0
    y: float = 0
    zoom: float = 1

    def screen(self, point, rect):
        return (rect.centerx + (point[0] - self.x) * self.zoom,
                rect.centery + (point[1] - self.y) * self.zoom)

    def world(self, point, rect):
        return (self.x + (point[0] - rect.centerx) / self.zoom,
                self.y + (point[1] - rect.centery) / self.zoom)

    def zoom_at(self, factor, point, rect):
        before = self.world(point, rect)
        self.zoom = max(.04, min(6., self.zoom * factor))
        after = self.world(point, rect)
        self.x += before[0] - after[0]
        self.y += before[1] - after[1]

    def fit(self, points, rect):
        points = list(points)
        if not points:
            self.x = self.y = 0
            self.zoom = 1
            return
        xs, ys = zip(*points)
        self.x, self.y = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2
        self.zoom = max(.04, min(1.6, max(40, rect.width - 160) / max(100, max(xs) - min(xs)),
                                max(40, rect.height - 160) / max(100, max(ys) - min(ys))))


def layout(devices):
    """Use saved coordinates, with an explicit grid fallback for absent values."""
    result = {}
    saved = [d.position for d in devices if d.position is not None]
    start_x = min((p[0] for p in saved), default=0)
    start_y = max((p[1] for p in saved), default=-120) + 160
    missing = 0
    for device in devices:
        if device.position is not None:
            result[device.index] = device.position
        else:
            result[device.index] = (start_x + (missing % 6) * 140, start_y + (missing // 6) * 120)
            missing += 1
    return result


def distance_to_segment(point, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    length = dx * dx + dy * dy
    t = max(0, min(1, ((point[0] - a[0]) * dx + (point[1] - a[1]) * dy) / length)) if length else 0
    return math.hypot(point[0] - a[0] - t * dx, point[1] - a[1] - t * dy)
