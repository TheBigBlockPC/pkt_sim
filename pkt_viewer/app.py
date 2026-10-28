"""Resizable Pygame desktop UI with an in-app file browser."""

from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from functools import lru_cache
import math
from pathlib import Path
import textwrap

import pygame as pg

from .parser import Device, Link, load, value
from .capabilities import PORT_LABELS, summarize
from .physical import PhysicalNode
from .physical_ui import PhysicalView
from .view import Camera, distance_to_segment, layout

BG = (12, 18, 29)
PANEL = (18, 26, 39)
RAISED = (27, 38, 54)
LINE = (40, 54, 73)
TEXT = (227, 235, 245)
MUTED = (142, 161, 183)
ACCENT = (77, 212, 190)
BLUE = (106, 167, 255)
AMBER = (245, 191, 107)
RED = (245, 126, 139)


def color_for(kind):
    lower = kind.lower()
    if "router" in lower:
        return BLUE
    if "switch" in lower:
        return ACCENT
    if "access" in lower or "pda" in lower:
        return (193, 155, 255)
    if "server" in lower:
        return AMBER
    return (157, 184, 211)


@lru_cache(maxsize=40)
def font(size=14, bold=False, mono=False):
    return pg.font.SysFont("DejaVu Sans Mono" if mono else "DejaVu Sans", size, bold=bold)


def visible_text(text):
    # Preserve data in the model, but display banner control characters visibly.
    return "".join(c if c >= " " or c == "\n" else f"\\x{ord(c):02x}" for c in str(text))


def shorten(text, width, size=14, bold=False, mono=False):
    text = visible_text(text).replace("\n", " ")
    face = font(size, bold, mono)
    if face.size(text)[0] <= width:
        return text
    while text and face.size(text + "…")[0] > width:
        text = text[:-1]
    return text + "…" if text else ""


def icon(surface, kind, center, color, scale=1):
    """Draw compact device glyphs using Pygame geometry."""
    cx, cy = map(round, center)
    def point(x, y):
        return (round(cx + x * scale), round(cy + y * scale))
    def line(a, b, width=2):
        pg.draw.line(surface, color, point(*a), point(*b), width)
    def rect(x, y, w, h, width=2, radius=3):
        pg.draw.rect(surface, color, pg.Rect(*point(x, y), round(w * scale), round(h * scale)), width, border_radius=radius)
    lower = kind.lower()
    if "router" in lower:
        pg.draw.ellipse(surface, color, pg.Rect(*point(-17, -11), round(34 * scale), round(22 * scale)), 2)
        for sx, sy in [(-1, -1), (1, -1), (-1, 1), (1, 1)]:
            line((sx * 3, sy * 2), (sx * 10, sy * 6))
            line((sx * 10, sy * 6), (sx * 6, sy * 6), 1)
    elif "switch" in lower:
        rect(-18, -10, 36, 20)
        for x in (-12, -4, 4, 12):
            rect(x, -4, 4, 5, 1, 0)
        line((-11, 7), (11, 7), 1)
    elif "access" in lower:
        rect(-13, 3, 26, 8)
        line((0, 2), (0, -9))
        for r in (9, 15):
            pg.draw.arc(surface, color, pg.Rect(*point(-r, -r - 6), round(2 * r * scale), round(2 * r * scale)), .5, 2.65, 2)
    elif "pda" in lower or "phone" in lower:
        rect(-8, -15, 16, 30)
        line((-3, 10), (3, 10), 1)
    elif "printer" in lower:
        rect(-15, -5, 30, 17)
        rect(-10, -15, 20, 13)
        rect(-9, 6, 18, 10)
    elif "server" in lower or "power" in lower:
        rect(-12, -16, 24, 32)
        for y in (-9, -1, 7):
            line((-6, y), (7, y))
    else:
        rect(-15, -13, 30, 21)
        if "laptop" in lower:
            line((-20, 13), (20, 13))
            line((-20, 13), (-15, 8), 1)
            line((20, 13), (15, 8), 1)
        else:
            line((0, 8), (0, 15))
            line((-9, 15), (9, 15))


class FileBrowser:
    """No tkinter or desktop-specific file chooser dependency is needed."""
    def __init__(self, directory):
        self.directory = Path(directory).resolve()
        self.path_text = str(self.directory)
        self.scroll = 0
        self.error = ""
        self.refresh()

    def refresh(self):
        try:
            self.entries = sorted(
                [p for p in self.directory.iterdir() if not p.name.startswith(".")
                 and (p.is_dir() or p.suffix.lower() in {".pkt", ".pka", ".xml"})],
                key=lambda p: (not p.is_dir(), p.name.lower()),
            )
            self.error = ""
            self.scroll = 0
        except OSError as exc:
            self.entries = []
            self.error = str(exc)

    def navigate(self, path):
        self.directory = path.resolve()
        self.path_text = str(self.directory)
        self.refresh()


class App:
    def __init__(self, initial_path=None, size=(1440, 900)):
        # Cached Font objects belong to the previous SDL font session. Clear
        # them before starting another App (including automated UI runs).
        font.cache_clear()
        pg.display.init()
        pg.font.init()
        self.screen = pg.display.set_mode(size, pg.RESIZABLE)
        pg.display.set_caption("Packet Atlas · PKT network viewer")
        self.clock = pg.time.Clock()
        self.running = True
        self.document = None
        self.snapshot_index = 0
        self.positions = {}
        self.selected = None
        self.workspace_mode = "Logical"
        self.logical_camera = Camera()
        self.physical_view = PhysicalView(self)
        self.query = ""
        self.search_active = False
        self.sidebar_scroll = 0
        self.detail_scroll = 0
        self.detail_height = 0
        self.tab = "Overview"
        self.config_kind = "Running"
        self.port_labels = False
        self.notes_visible = True
        self.help_visible = False
        self.browser = None
        self.path_selected_all = False
        self.error = ""
        self.error_scroll = 0
        self.actions = []
        self.dragging = None
        self.pan_anchor = None
        self.last_mouse = None
        self.hovered = None
        self.hover_regions = []
        self.tooltip_device = None
        self.tooltip_since = 0
        self.tooltip_rect = None
        self.pointer_inside = True
        self.executor = ThreadPoolExecutor(max_workers=1)
        self.pending = None
        self.loading_name = ""
        self.geometry()
        if initial_path:
            self.open_file(initial_path)

    def geometry(self):
        w, h = self.screen.get_size()
        self.left = pg.Rect(0, 114, 246, h - 146)
        self.right = pg.Rect(w - 332, 114, 332, h - 146)
        self.canvas = pg.Rect(self.left.right, 114, w - 578, h - 146)
        self.minimap_rect = pg.Rect(self.canvas.right - 158, self.canvas.bottom - 108, 142, 90)
        self.list_rect = pg.Rect(12, 218, 222, max(1, h - 264))
        self.detail_rect = pg.Rect(self.right.x + 18, 250, self.right.width - 36, max(1, h - 300))

    @property
    def snapshot(self):
        if self.document and self.document.snapshots:
            return self.document.snapshots[self.snapshot_index]

    @property
    def camera(self):
        return self.physical_view.camera if self.workspace_mode == "Physical" else self.logical_camera

    @property
    def active_canvas(self):
        return self.physical_view.scene_rect if self.workspace_mode == "Physical" else self.canvas

    def set_workspace(self, mode):
        self.workspace_mode = mode
        self.selected = self.hovered = self.dragging = self.pan_anchor = None
        self.detail_scroll = 0
        self.physical_view.pan = None
        return None

    def text(self, text, pos, size=14, color=TEXT, bold=False, width=None, mono=False):
        text = shorten(text, width, size, bold, mono) if width is not None else visible_text(text)
        rendered = font(size, bold, mono).render(text, True, color)
        self.screen.blit(rendered, pos)
        return rendered.get_width()

    def button(self, label, rect, action, primary=False, active=False, size=13):
        rect = pg.Rect(rect)
        over = rect.collidepoint(pg.mouse.get_pos())
        fill = ACCENT if primary else ((41, 62, 79) if active or over else RAISED)
        pg.draw.rect(self.screen, fill, rect, border_radius=7)
        if active:
            pg.draw.rect(self.screen, ACCENT, rect, 1, border_radius=7)
        face = font(size, primary)
        text = face.render(label, True, BG if primary else TEXT)
        self.screen.blit(text, text.get_rect(center=rect.center))
        self.actions.append((rect, action))

    def open_file(self, path):
        if self.pending:
            return
        self.browser = None
        self.error = ""
        self.loading_name = Path(path).name
        self.pending = self.executor.submit(load, path)

    def poll_load(self):
        if not self.pending or not self.pending.done():
            return
        try:
            document = self.pending.result()
        except Exception as exc:
            self.error = str(exc)
            self.error_scroll = 0
        else:
            self.document = document
            self.query = ""
            self.set_snapshot(0)
            pg.display.set_caption(f"{Path(document.source).name} · Packet Atlas")
        self.pending = None

    def set_snapshot(self, index):
        self.snapshot_index = index
        self.selected = None
        self.sidebar_scroll = self.detail_scroll = 0
        self.positions = layout(self.snapshot.devices) if self.snapshot else {}
        self.physical_view.reset()
        self.fit()

    def fit(self, all_devices=False):
        if self.workspace_mode == "Physical":
            self.physical_view.fit(all_devices)
            return
        if not self.snapshot:
            return
        devices = self.snapshot.devices
        if not all_devices:
            devices = [d for d in devices if "power distribution" not in d.kind.lower()] or devices
        self.camera.fit([self.positions[d.index] for d in devices], self.canvas)

    def choose(self, item, focus=False):
        self.selected = item
        self.detail_scroll = 0
        if focus and isinstance(item, Device):
            if self.workspace_mode == "Physical":
                self.physical_view.focus_device(item)
            else:
                self.camera.x, self.camera.y = self.positions[item.index]
                self.camera.zoom = max(self.camera.zoom, .9)

    def filtered_devices(self):
        if not self.snapshot:
            return []
        query = self.query.casefold().strip()
        return [d for d in self.snapshot.devices
                if query in f"{d.name} {d.kind} {d.model} {d.ref_id} {d.ssid} "
                f"{' '.join(p.ip for p in d.ports)}".casefold()]

    def open_browser(self):
        directory = Path(self.document.source).parent if self.document else Path.cwd()
        self.browser = FileBrowser(directory)
        self.path_selected_all = False
        self.search_active = False

    def browser_open_path(self):
        browser = self.browser
        try:
            candidate = Path(browser.path_text.strip()).expanduser()
            if not candidate.is_absolute():
                candidate = browser.directory / candidate
            if candidate.is_dir():
                browser.navigate(candidate)
            elif candidate.is_file():
                self.open_file(candidate)
            else:
                browser.error = "That file or folder does not exist."
        except (OSError, ValueError) as exc:
            browser.error = str(exc)

    def toggle(self, attr):
        setattr(self, attr, not getattr(self, attr))

    def draw(self):
        self.geometry()
        self.actions = []
        self.hover_regions = []
        self.screen.fill(BG)
        self.draw_header()
        if self.document:
            if self.workspace_mode == "Physical":
                self.physical_view.draw()
                self.physical_view.draw_sidebar()
            else:
                self.draw_canvas()
                self.draw_sidebar()
            self.draw_inspector()
        else:
            self.draw_welcome()
        self.draw_footer()
        self.draw_device_tooltip()
        if self.pending:
            self.overlay("Opening network", [self.loading_name, "Decoding the document and resolving cable endpoints…"])
        if self.help_visible:
            self.draw_help()
        if self.error:
            self.draw_error()
        if self.browser:
            self.draw_browser()

    def add_device_hover(self, rect, device):
        if isinstance(device, Device) and rect.width > 0 and rect.height > 0:
            self.hover_regions.append((rect, device))

    def hover_device_at(self, pos):
        if self.workspace_mode == "Logical" and self.canvas.collidepoint(pos) and self.minimap_rect.collidepoint(pos):
            return None
        return next((device for rect, device in reversed(self.hover_regions) if rect.collidepoint(pos)), None)

    def draw_device_tooltip(self):
        self.tooltip_rect = None
        blocked = (self.browser or self.help_visible or self.error or self.pending or
                   self.dragging or self.pan_anchor or self.physical_view.pan or not self.pointer_inside)
        pos = pg.mouse.get_pos()
        device = None if blocked else self.hover_device_at(pos)
        now = pg.time.get_ticks()
        if device is not self.tooltip_device:
            self.tooltip_device, self.tooltip_since = device, now
        if device is None or now - self.tooltip_since < 350:
            return
        summary = summarize(device)
        width = min(360, self.screen.get_width() - 24)
        content_width = width - 32
        lines = []
        def add(text, size=12, color=TEXT, bold=False):
            # Wrap long names and unknown port enums to keep the card readable.
            buffer = ""
            for char in visible_text(text).replace("\n", " "):
                if buffer and font(size, bold).size(buffer + char)[0] > content_width:
                    lines.append((buffer, size, color, bold))
                    buffer = ""
                buffer += char
            lines.append((buffer, size, color, bold))
        add(device.name, 15, TEXT, True)
        add(f"{device.kind} · {device.model}" if device.model else device.kind, 11, MUTED)
        add("", 5)
        count = summary.module_port_count
        add(f"{count} saved module port{'s' if count != 1 else ''}", 13, ACCENT, True)
        for kind, number in summary.port_types:
            add(f"{number} × {PORT_LABELS.get(kind, kind)}", 12)
        add("", 5)
        if summary.roles:
            add(" · ".join(summary.roles), 12, BLUE)
        add(f"Wireless: {summary.wireless}", 12)
        if summary.ssid:
            add(f"Saved SSID: {summary.ssid}", 11, MUTED)
        if summary.usb_ports:
            add(f"USB: {summary.usb_ports} saved port{'s' if summary.usb_ports != 1 else ''}", 12)
        if summary.bluetooth_ports:
            state = f" · {summary.bluetooth_off} powered off" if summary.bluetooth_off else ""
            add(f"Bluetooth: {summary.bluetooth_ports} saved port{'s' if summary.bluetooth_ports != 1 else ''}{state}", 12)
        add("", 5)
        add("Saved hardware · click for full details", 10, MUTED)
        # Retain room for the footer even with unusually diverse hardware.
        max_height = self.screen.get_height() - 32
        while sum(size + 6 for _, size, _, _ in lines) + 28 > max_height and len(lines) > 3:
            lines.pop(-2)
            lines[-1] = ("More details in the Ports inspector…", 10, MUTED, False)
        height = sum(size + 6 for _, size, _, _ in lines) + 28
        x, y = pos[0] + 20, pos[1] + 22
        if x + width > self.screen.get_width() - 12:
            x = pos[0] - width - 16
        if y + height > self.screen.get_height() - 12:
            y = pos[1] - height - 16
        rect = pg.Rect(max(12, x), max(12, y), width, height)
        rect.clamp_ip(self.screen.get_rect().inflate(-24, -24))
        self.tooltip_rect = rect
        self.screen.set_clip(None)
        pg.draw.rect(self.screen, (5, 10, 17), rect.move(4, 5), border_radius=9)
        pg.draw.rect(self.screen, PANEL, rect, border_radius=9)
        pg.draw.rect(self.screen, (59, 102, 112), rect, 1, border_radius=9)
        pg.draw.rect(self.screen, ACCENT, (rect.x, rect.y + 13, 3, 24), border_radius=2)
        y = rect.y + 14
        for text, size, color, bold in lines:
            self.text(text, (rect.x + 16, y), size, color, bold)
            y += size + 6

    def draw_header(self):
        w = self.screen.get_width()
        pg.draw.rect(self.screen, PANEL, (0, 0, w, 68))
        pg.draw.circle(self.screen, ACCENT, (28, 32), 6)
        pg.draw.circle(self.screen, BLUE, (43, 22), 4)
        pg.draw.circle(self.screen, BLUE, (43, 43), 4)
        pg.draw.line(self.screen, ACCENT, (28, 32), (43, 22), 2)
        pg.draw.line(self.screen, ACCENT, (28, 32), (43, 43), 2)
        self.text("PACKET ATLAS", (59, 16), 17, bold=True)
        self.text("Network explorer", (60, 39), 11, MUTED)
        if self.document:
            self.text(Path(self.document.source).name, (258, 17), 15, bold=True, width=w - 620)
            label = "EAX verified" if self.document.authenticated else f"{self.document.profile.title()} · unauthenticated"
            self.text(label, (258, 40), 11, ACCENT if self.document.authenticated else AMBER)
        self.button("Open file", (w - 236, 18, 126, 33), self.open_browser, primary=True)
        self.button("?  Help", (w - 96, 18, 78, 33), lambda: self.toggle("help_visible"))
        pg.draw.line(self.screen, LINE, (0, 68), (w, 68))
        if self.document:
            for i, mode in enumerate(("Logical", "Physical")):
                self.button(mode, (12 + i * 114, 78, 108, 27), lambda m=mode: self.set_workspace(m),
                            active=self.workspace_mode == mode, size=12)
            x = 260
            if self.workspace_mode == "Physical":
                self.button("Up", (x, 78, 49, 27), self.physical_view.up, size=11)
                self.button("Root", (x + 57, 78, 57, 27), lambda: self.physical_view.enter(None), size=11)
                self.button("Fit scene", (x + 122, 78, 82, 27), self.fit, size=11)
                self.button("Fit all", (x + 212, 78, 65, 27), lambda: self.fit(True), size=11)
            else:
                self.button("Fit network", (x, 78, 100, 27), self.fit, size=11)
                self.button("Fit all", (x + 108, 78, 65, 27), lambda: self.fit(True), size=11)
                self.button("Port labels", (x + 181, 78, 91, 27), lambda: self.toggle("port_labels"), active=self.port_labels, size=11)
                self.button("Notes", (x + 280, 78, 61, 27), lambda: self.toggle("notes_visible"), active=self.notes_visible, size=11)
            if self.document.snapshots:
                role = self.snapshot.role
                if len(self.document.snapshots) > 1:
                    self.button(f"{role}  ›", (w - 314, 78, 296, 27),
                                lambda: self.set_snapshot((self.snapshot_index + 1) % len(self.document.snapshots)), size=11)
                else:
                    self.text(f"Saved topology  /  PT {self.document.version or 'unknown'}", (w - 308, 85), 11, MUTED)

    def draw_welcome(self):
        w, h = self.screen.get_size()
        cx = w // 2
        for i, (kind, x, y) in enumerate([("Router", cx, 207), ("Switch", cx - 120, 305), ("Pc", cx + 120, 305)]):
            if i:
                pg.draw.aaline(self.screen, LINE, (cx, 207), (x, y))
            pg.draw.circle(self.screen, PANEL, (x, y), 34)
            pg.draw.circle(self.screen, LINE, (x, y), 34, 1)
            icon(self.screen, kind, (x, y), color_for(kind))
        self.center_text("Your network, unfolded.", (cx, 403), 32, TEXT, True)
        self.center_text("Open a Packet Tracer file to explore its saved topology.", (cx, 448), 15, MUTED)
        self.button("Open .pkt file", (cx - 95, 490, 190, 44), self.open_browser, primary=True, size=15)
        self.center_text("or drop a .pkt, .pka or XML file anywhere", (cx, 558), 12, MUTED)
        samples = sorted(Path.cwd().glob("*.pkt"))[:3]
        if samples and h > 720:
            self.center_text("IN THIS FOLDER", (cx, 627), 11, MUTED, True)
            for i, sample in enumerate(samples):
                self.button(shorten(sample.name, 460, 13), (cx - 250, 654 + i * 42, 500, 34),
                            lambda p=sample: self.open_file(p))

    def center_text(self, text, center, size=14, color=TEXT, bold=False):
        surface = font(size, bold).render(visible_text(text), True, color)
        self.screen.blit(surface, surface.get_rect(center=center))

    def draw_canvas(self):
        canvas = self.canvas
        self.screen.set_clip(canvas)
        # Dots track the camera; spacing adapts to avoid a dense grid when zoomed out.
        step = 50 * self.camera.zoom
        while step < 24:
            step *= 2
        while step > 80:
            step /= 2
        origin = self.camera.screen((0, 0), canvas)
        for x in range(round(canvas.left + (origin[0] - canvas.left) % step), canvas.right, max(1, round(step))):
            for y in range(round(canvas.top + (origin[1] - canvas.top) % step), canvas.bottom, max(1, round(step))):
                pg.draw.circle(self.screen, (29, 40, 55), (x, y), 1)
        if not self.snapshot:
            self.center_text("No recognized network snapshots in this document.", canvas.center, 14, MUTED)
            self.screen.set_clip(None)
            return
        annotation_rects = []
        if self.notes_visible:
            # Some saves repeat identical notes at nearly identical positions.
            # Preserve them in the document, but avoid overprinting in the view.
            seen_notes = []
            for note in self.snapshot.notes:
                if not note.text:
                    continue
                if any(text == note.text and math.dist(position, note.position) < 8 for text, position in seen_notes):
                    continue
                seen_notes.append((note.text, note.position))
                x, y = self.camera.screen(note.position, canvas)
                note_size = max(9, min(12, round(12 * math.sqrt(self.camera.zoom))))
                note_width = max(100, min(300, round(400 * self.camera.zoom)))
                lines = [shorten(line, note_width, note_size) for line in note.text.splitlines()]
                box = pg.Rect(round(x), round(y), max(font(note_size).size(line)[0] for line in lines), len(lines) * (note_size + 5))
                if not box.colliderect(canvas) or any(box.colliderect(other) for other in annotation_rects):
                    continue
                annotation_rects.append(box.inflate(6, 4))
                for i, line in enumerate(lines):
                    self.text(line, (round(x), round(y + i * (note_size + 5))), note_size, (123, 150, 173))
        devices = self.filtered_devices()
        matches = {d.index for d in devices}
        connected = set()
        if isinstance(self.selected, Device):
            for link in self.snapshot.links:
                if link.resolved and (link.source is self.selected or link.target is self.selected):
                    connected.update((link.source.index, link.target.index))
        for link in self.snapshot.links:
            if not link.resolved:
                continue
            a = self.camera.screen(self.positions[link.source.index], canvas)
            b = self.camera.screen(self.positions[link.target.index], canvas)
            selected = link is self.selected or (isinstance(self.selected, Device) and
                                                (link.source is self.selected or link.target is self.selected))
            color = ACCENT if selected else (71, 96, 120)
            if link.functional.lower() in {"false", "0"}:
                color = RED
            if self.query and link.source.index not in matches and link.target.index not in matches:
                color = (30, 42, 56)
            pg.draw.line(self.screen, color, a, b, 3 if selected else 1)
            if self.port_labels or selected or link is self.hovered:
                for t, label in ((.22, link.from_port), (.78, link.to_port)):
                    x, y = a[0] * (1 - t) + b[0] * t, a[1] * (1 - t) + b[1] * t
                    label = shorten(label, 170, 10)
                    surface = font(10).render(label, True, TEXT if selected else MUTED)
                    rect = surface.get_rect(center=(round(x), round(y - 9)))
                    pg.draw.rect(self.screen, BG, rect.inflate(8, 4), border_radius=3)
                    self.screen.blit(surface, rect)
        radius = max(12, min(25, round(25 * self.camera.zoom)))
        label_candidates = []
        node_rects = []
        for device in self.snapshot.devices:
            center = self.camera.screen(self.positions[device.index], canvas)
            if not canvas.inflate(180, 100).collidepoint(center):
                continue
            center = tuple(map(round, center))
            chosen = device is self.selected
            hover = device is self.hovered
            dim = bool(self.query) and device.index not in matches
            color = color_for(device.kind) if not dim else (60, 77, 94)
            if chosen:
                pg.draw.circle(self.screen, (29, 67, 71), center, radius + 7)
                pg.draw.circle(self.screen, ACCENT, center, radius + 7, 2)
            pg.draw.circle(self.screen, RAISED if hover or chosen else PANEL, center, radius)
            pg.draw.circle(self.screen, color if chosen or device.index in connected else LINE, center, radius, 1)
            self.add_device_hover(pg.Rect(center[0] - radius, center[1] - radius, radius * 2, radius * 2).clip(canvas), device)
            icon(self.screen, device.kind, center, color, max(.5, min(1., self.camera.zoom)))
            if device.power.lower() in {"false", "0"}:
                pg.draw.circle(self.screen, AMBER, (center[0] + radius - 3, center[1] - radius + 3), 3)
            node_rects.append(pg.Rect(center[0] - radius, center[1] - radius, radius * 2, radius * 2))
            if self.camera.zoom >= .28 or chosen or hover or device.index in matches and self.query:
                label = shorten(device.name, 100 if self.camera.zoom < .5 else 155, 11, chosen)
                rendered = font(11, chosen).render(label, True, color if dim else TEXT)
                rect = rendered.get_rect(midtop=(center[0], center[1] + radius + 5))
                priority = 0 if chosen or hover else 1 if device.index in connected else 2 if "router" in device.kind.lower() or "switch" in device.kind.lower() else 3
                label_candidates.append((priority, rendered, rect, chosen or hover, device))
        # Show the labels that fit, instead of overprinting dense saved layouts.
        occupied = list(annotation_rects)
        for _, rendered, rect, force, device in sorted(label_candidates, key=lambda candidate: candidate[0]):
            if not force and (rect.colliderect(self.minimap_rect) or any(rect.colliderect(other) for other in occupied + node_rects)):
                continue
            pg.draw.rect(self.screen, BG, rect.inflate(6, 2), border_radius=2)
            self.screen.blit(rendered, rect)
            self.add_device_hover(rect.clip(canvas), device)
            occupied.append(rect.inflate(8, 4))
        self.draw_minimap()
        self.screen.set_clip(None)
        self.text(f"{self.camera.zoom * 100:.0f}%", (canvas.left + 18, canvas.bottom - 30), 12, MUTED)
        offscreen = sum(not canvas.collidepoint(self.camera.screen(self.positions[d.index], canvas)) for d in self.snapshot.devices)
        if offscreen:
            self.text(f"{offscreen} device{'s' if offscreen != 1 else ''} outside view · use Fit all", (canvas.left + 18, canvas.top + 17), 11, MUTED)

    def draw_minimap(self):
        if not self.positions:
            return
        rect = self.minimap_rect
        pg.draw.rect(self.screen, PANEL, rect, border_radius=7)
        pg.draw.rect(self.screen, LINE, rect, 1, border_radius=7)
        xs, ys = zip(*self.positions.values())
        # The minimap always includes utilities / outliers.
        scale = min((rect.width - 20) / max(100, max(xs) - min(xs)), (rect.height - 20) / max(100, max(ys) - min(ys)))
        self.minimap_transform = (min(xs), min(ys), scale)
        def point(pos):
            return (round(rect.x + 10 + (pos[0] - min(xs)) * scale), round(rect.y + 10 + (pos[1] - min(ys)) * scale))
        for link in self.snapshot.links:
            if link.resolved:
                pg.draw.line(self.screen, LINE, point(self.positions[link.source.index]), point(self.positions[link.target.index]))
        for device in self.snapshot.devices:
            pg.draw.circle(self.screen, ACCENT if device is self.selected else MUTED, point(self.positions[device.index]), 2)
        top_left = self.camera.world(self.canvas.topleft, self.canvas)
        bottom_right = self.camera.world(self.canvas.bottomright, self.canvas)
        view = pg.Rect(*point(top_left), max(2, round((bottom_right[0] - top_left[0]) * scale)),
                       max(2, round((bottom_right[1] - top_left[1]) * scale)))
        self.screen.set_clip(rect.inflate(-4, -4))
        pg.draw.rect(self.screen, BLUE, view, 1)
        self.screen.set_clip(self.canvas)
        self.actions.append((rect, self.minimap_focus))

    def minimap_focus(self):
        if not self.positions:
            return
        x, y = pg.mouse.get_pos()
        left, top, scale = self.minimap_transform
        self.camera.x = left + (x - self.minimap_rect.x - 10) / scale
        self.camera.y = top + (y - self.minimap_rect.y - 10) / scale

    def draw_sidebar(self):
        pg.draw.rect(self.screen, PANEL, self.left)
        pg.draw.line(self.screen, LINE, self.left.topright, self.left.bottomright)
        self.text("DEVICES", (18, 134), 11, MUTED, True)
        snapshot = self.snapshot
        self.text(str(len(snapshot.devices) if snapshot else 0), (202, 131), 16, ACCENT, True)
        search = pg.Rect(12, 166, 222, 35)
        pg.draw.rect(self.screen, BG, search, border_radius=6)
        pg.draw.rect(self.screen, ACCENT if self.search_active else LINE, search, 1, border_radius=6)
        self.text(self.query + ("|" if self.search_active and pg.time.get_ticks() % 1000 < 500 else "") if self.query or self.search_active else "Search devices…  /",
                  (24, 175), 12, TEXT if self.query else MUTED, width=194)
        self.actions.append((search, lambda: setattr(self, "search_active", True)))
        devices = self.filtered_devices()
        self.sidebar_scroll = max(0, min(self.sidebar_scroll, max(0, len(devices) * 56 - self.list_rect.height)))
        self.screen.set_clip(self.list_rect)
        for i, device in enumerate(devices):
            rect = pg.Rect(12, 218 + i * 56 - self.sidebar_scroll, 222, 50)
            if not rect.colliderect(self.list_rect):
                continue
            chosen = self.selected is device
            if chosen or rect.collidepoint(pg.mouse.get_pos()):
                pg.draw.rect(self.screen, (29, 50, 61) if chosen else RAISED, rect, border_radius=6)
            if chosen:
                pg.draw.rect(self.screen, ACCENT, (rect.x, rect.y + 10, 3, 30), border_radius=2)
            icon(self.screen, device.kind, (rect.x + 26, rect.centery), color_for(device.kind), .65)
            self.text(device.name, (rect.x + 49, rect.y + 8), 12, bold=chosen, width=163)
            self.text(device.model or device.kind, (rect.x + 49, rect.y + 28), 10, MUTED, width=163)
            self.actions.append((rect.clip(self.list_rect), lambda d=device: self.choose(d, True)))
            self.add_device_hover(rect.clip(self.list_rect), device)
        if not devices:
            self.text("No matching devices", (24, 235), 12, MUTED)
        self.screen.set_clip(None)
        if len(devices) * 56 > self.list_rect.height:
            height = max(24, self.list_rect.height ** 2 // (len(devices) * 56))
            y = self.list_rect.y + (self.list_rect.height - height) * self.sidebar_scroll / (len(devices) * 56 - self.list_rect.height)
            pg.draw.rect(self.screen, LINE, (238, y, 3, height), border_radius=2)

    def _detail_lines(self):
        """Return styled lines; wrap prose but preserve config indentation."""
        lines = []
        width = self.detail_rect.width - 8
        def add(text="", color=TEXT, size=12, bold=False, mono=False, wrap=True):
            text = visible_text(text)
            for paragraph in text.split("\n"):
                if wrap:
                    # Pixel-based wrapping also handles long reference IDs.
                    buffer = ""
                    for char in paragraph:
                        if font(size, bold, mono).size(buffer + char)[0] > width and buffer:
                            lines.append((buffer, color, size, bold, mono))
                            buffer = ""
                        buffer += char
                    lines.append((buffer, color, size, bold, mono))
                else:
                    lines.append((paragraph, color, size, bold, mono))
        def heading(text):
            add()
            add(text.upper(), MUTED, 10, True)
        def field(label, text):
            add(label, MUTED, 10)
            add(text if text != "" else "—")
            add("", size=5)
        item = self.selected
        if item is None and self.workspace_mode == "Physical":
            item = self.physical_view.node
        if isinstance(item, PhysicalNode):
            workspace = self.snapshot.physical
            field("Location", " / ".join(n.name for n in workspace.ancestors(item.index)))
            field("Saved type", item.kind)
            field("Saved position (X, Y)", f"{item.position[0]:g}, {item.position[1]:g}" if item.position else "Absent / invalid")
            field("Direct children", str(len(item.children)))
            field("Bound devices", ", ".join(self.snapshot.devices[i].name for i in item.device_indices))
            heading("Saved location properties")
            for child in item.element:
                if isinstance(child.tag, str) and not len(child) and child.tag not in {"NAME", "TYPE", "X", "Y", "UUID_STR"}:
                    field(child.tag, child.text or "")
            heading("Document reference")
            field("UUID", item.uuid)
            field("Source", item.source_path)
            add("Positions are local to the parent location. External background paths are retained as metadata.", MUTED, 11)
        elif isinstance(item, Device):
            if self.tab == "Physical":
                workspace = self.snapshot.physical
                placement = workspace.placements[item.index]
                if placement.node_index is not None:
                    node = workspace.nodes[placement.node_index]
                    field("Saved location", " / ".join(n.name for n in workspace.ancestors(node.index)))
                    field("Placement UUID", node.uuid)
                    field("Node position (X, Y)", f"{node.position[0]:g}, {node.position[1]:g}" if node.position else "Absent / invalid")
                else:
                    add(placement.reason, AMBER)
                heading("Saved placement fields")
                if placement.cpur is not None:
                    for child in placement.cpur:
                        if isinstance(child.tag, str) and not len(child):
                            field(child.tag, child.text or "")
                else:
                    add("No PHYSICAL_CPUR record is saved.", MUTED)
                heading("Hardware modules / slots")
                modules = item.element.findall("ENGINE/MODULE")
                if not modules:
                    add("No module hierarchy is saved.", MUTED)
                def hardware(branch, depth=0):
                    label = f"{branch.tag} · {value(branch, 'MODEL') or value(branch, 'TYPE') or 'unspecified'}"
                    add("  " * depth + label, ACCENT if branch.tag == "MODULE" else TEXT, 11, mono=True)
                    power = value(branch, "POWER")
                    if power:
                        add("  " * (depth + 1) + f"POWER: {power}", MUTED, 10, mono=True)
                    for child in branch:
                        if child.tag in {"MODULE", "SLOT", "SUB_SLOT", "PORT"}:
                            hardware(child, depth + 1)
                for module in modules:
                    hardware(module)
                heading("Physical UUID path")
                add(value(item.element, "WORKSPACE/PHYSICAL") or "Absent", MUTED, 10)
            elif self.tab == "Config":
                config = item.running_config if self.config_kind == "Running" else item.startup_config
                if not config:
                    add(f"No {self.config_kind.lower()} configuration lines are saved for this device.", MUTED)
                else:
                    add(f"{len(config)} saved lines", ACCENT, 11)
                    add("Long lines wrap; indentation is retained.", MUTED, 10)
                    add()
                    for line in config:
                        add(line, TEXT, 11, mono=True)
            elif self.tab == "Ports":
                add(f"{len(item.ports)} saved hardware ports", ACCENT, 12, True)
                add("Port order follows the hardware tree. Cable labels are listed in Overview.", MUTED, 11)
                for i, port in enumerate(item.ports):
                    heading(f"Port {i + 1} · {port.kind or 'unspecified type'}")
                    for tag in ("IP", "SUBNET", "MACADDRESS", "POWER", "SPEED", "BANDWIDTH", "PORT_GATEWAY", "PORT_DNS", "PORT_DHCP_ENABLE"):
                        node = port.element.find(tag)
                        if node is not None:
                            field(tag, node.text or "")
                    field("Source", port.source_path)
            else:
                field("Type / model", f"{item.kind} / {item.model or '—'}")
                field("System name", item.system_name)
                field("Saved power", item.power)
                field("Logical position", f"{item.position[0]:g}, {item.position[1]:g}" if item.position else "Absent · display fallback used")
                field("Logical cluster", item.cluster)
                if item.ssid:
                    field("Saved SSID", item.ssid)
                    add("SSID is saved configuration; association is not inferred.", MUTED, 10)
                ips = [p.ip for p in item.ports if p.ip]
                if ips:
                    field("Saved physical-port IPv4", ", ".join(ips))
                for label, path in (("Gateway", "GATEWAY"), ("DNS", "DNS_CLIENT/SERVER_IP")):
                    data = value(item.engine, path)
                    if data:
                        field(label, data)
                heading("Cable connections")
                links = [link for link in self.snapshot.links if (link.source is item or link.target is item)]
                if not links:
                    add("No resolved cable records.", MUTED)
                for link in links:
                    source = link.source is item
                    other = link.target if source else link.source
                    add(f"{link.from_port if source else link.to_port} →", ACCENT, 11)
                    add(f"{other.name if other else 'Unresolved'} · {link.to_port if source else link.from_port}", size=11)
                    add()
                vlans = item.element.findall("ENGINE/VLANS/VLAN")
                if vlans:
                    heading("Saved VLANs")
                    for vlan in vlans:
                        add(f"{vlan.get('number', '?')}   {vlan.get('name', '')}", size=11)
                heading("Document reference")
                field("SAVE_REF_ID", item.ref_id)
                field("Source", item.source_path)
                physical = value(item.element, "WORKSPACE/PHYSICAL")
                if physical:
                    field("Physical path", physical)
        elif isinstance(item, Link):
            for label, text in (("Link family", item.kind), ("Cable type", item.cable_type),
                                ("Saved functional flag", item.functional),
                                ("From", item.source.name if item.source else item.from_ref), ("Source interface", item.from_port),
                                ("To", item.target.name if item.target else item.to_ref), ("Destination interface", item.to_port),
                                ("Endpoint resolution", "Resolved" if item.resolved else "Unresolved / unrecognized"),
                                ("Source", item.source_path)):
                field(label, text)
        else:
            snapshot = self.snapshot
            add("Explore the saved network", TEXT, 17, True)
            add("Select a device or cable for details.", MUTED)
            heading("Inventory")
            if snapshot:
                for kind, count in sorted(Counter(d.kind for d in snapshot.devices).items()):
                    add(f"{count:>3}   {kind}", color_for(kind))
                heading("Document")
                field("Producer version", self.document.version)
                field("Container", "Modern · EAX verified" if self.document.authenticated else f"{self.document.profile.title()} · unauthenticated")
                field("Payload", f"{len(self.document.payload):,} bytes · original retained")
                field("Snapshot", snapshot.role)
                unresolved = sum(not l.resolved for l in snapshot.links)
                if unresolved:
                    field("Unresolved cables", str(unresolved))
            heading("Reading this view")
            add("Positions and connections come from the save file. Device colors identify families. Amber dots indicate saved power-off state.", MUTED, 11)
            add()
            add("Zoom with the wheel. Drag the background to pan. Drag devices to rearrange this view.", MUTED, 11)
            heading("Diagnostics")
            diagnostics = self.document.diagnostics + (snapshot.diagnostics if snapshot else [])
            if snapshot and self.workspace_mode == "Physical":
                diagnostics += snapshot.physical.diagnostics
            for diagnostic in diagnostics:
                add(diagnostic, AMBER, 11)
                add()
            if not diagnostics:
                add("No parser diagnostics.", ACCENT, 11)
        return lines

    def draw_inspector(self):
        rect = self.right
        pg.draw.rect(self.screen, PANEL, rect)
        pg.draw.line(self.screen, LINE, rect.topleft, rect.bottomleft)
        self.text("INSPECTOR", (rect.x + 18, 134), 11, MUTED, True)
        item = self.selected
        if item is None and self.workspace_mode == "Physical":
            item = self.physical_view.node
        title = item.name if isinstance(item, (Device, PhysicalNode)) else f"Cable {item.index + 1}" if isinstance(item, Link) else "Network overview"
        self.text(title, (rect.x + 18, 161), 18, bold=True, width=270)
        if item:
            self.button("×", (rect.right - 38, 129, 24, 24), lambda: self.choose(None), size=16)
        if isinstance(item, Device):
            for i, tab in enumerate(("Overview", "Ports", "Config", "Physical")):
                def select_tab(t=tab):
                    self.tab, self.detail_scroll = t, 0
                self.button(tab, (rect.x + 18 + i * 75, 201, 71, 29), select_tab, active=self.tab == tab, size=10)
            if self.tab == "Config":
                self.detail_rect.top = 284
                self.detail_rect.height = max(1, self.screen.get_height() - 334)
                for i, kind in enumerate(("Running", "Startup")):
                    def select_config(k=kind):
                        self.config_kind, self.detail_scroll = k, 0
                    self.button(kind, (rect.x + 18 + i * 104, 244, 96, 25), select_config, active=self.config_kind == kind, size=11)
        else:
            self.text("SAVED DOCUMENT DATA", (rect.x + 18, 205), 10, MUTED)
        lines = self._detail_lines()
        self.detail_height = sum(size + 7 for _, _, size, _, _ in lines)
        self.detail_scroll = max(0, min(self.detail_scroll, max(0, self.detail_height - self.detail_rect.height)))
        y = self.detail_rect.y - self.detail_scroll
        self.screen.set_clip(self.detail_rect)
        for text, color, size, bold, mono in lines:
            if y + size + 7 >= self.detail_rect.top and y < self.detail_rect.bottom:
                self.text(text, (self.detail_rect.x, y), size, color, bold, mono=mono)
            y += size + 7
        self.screen.set_clip(None)
        if self.detail_height > self.detail_rect.height:
            height = max(20, self.detail_rect.height ** 2 / self.detail_height)
            y = self.detail_rect.y + (self.detail_rect.height - height) * self.detail_scroll / (self.detail_height - self.detail_rect.height)
            pg.draw.rect(self.screen, LINE, (rect.right - 7, y, 3, height), border_radius=2)

    def draw_footer(self):
        w, h = self.screen.get_size()
        pg.draw.rect(self.screen, PANEL, (0, h - 32, w, 32))
        pg.draw.line(self.screen, LINE, (0, h - 32), (w, h - 32))
        if self.snapshot:
            s = self.snapshot
            self.text(f"{len(s.devices)} devices   ·   {len(s.links)} cables   ·   {sum(l.resolved for l in s.links)} resolved", (18, h - 23), 11, MUTED)
        else:
            self.text("PKT / PKA / XML", (18, h - 23), 11, MUTED)
        hint = "Wheel: zoom   ·   Drag: pan   ·   Backspace: up   ·   P: logical" if self.workspace_mode == "Physical" else "Wheel: zoom   ·   Drag: pan / move   ·   F: fit   ·   /: search"
        self.text(hint, (max(420, w - 650), h - 23), 11, MUTED)
        self.text("VIEW ONLY", (w - 92, h - 23), 10, ACCENT, True)

    def overlay(self, title, lines, width=620):
        shade = pg.Surface(self.screen.get_size(), pg.SRCALPHA)
        shade.fill((0, 0, 0, 170))
        self.screen.blit(shade, (0, 0))
        height = 124 + 28 * len(lines)
        rect = pg.Rect(0, 0, width, height)
        rect.center = self.screen.get_rect().center
        pg.draw.rect(self.screen, PANEL, rect, border_radius=12)
        pg.draw.rect(self.screen, LINE, rect, 1, border_radius=12)
        self.text(title, (rect.x + 28, rect.y + 24), 21, bold=True)
        for i, line in enumerate(lines):
            self.text(line, (rect.x + 28, rect.y + 76 + i * 28), 13, MUTED, width=width - 56)
        self.actions = []
        return rect

    def draw_help(self):
        rect = self.overlay("Explore a saved topology", [
            "Ctrl+O                   Open a PKT, PKA or XML document",
            "Wheel / + / −       Zoom at the pointer / center",
            "Background drag   Pan (middle/right drag also works)",
            "Device drag           Move a device in this view",
            "F / Shift+F             Fit network / fit every device",
            "R                            Restore saved positions",
            "/ or Ctrl+F             Search name, model, SSID or saved IP",
            "L / N                       Toggle port labels / saved notes",
            "P / Backspace       Switch workspace / up a physical location",
            "Tab                         Next activity snapshot",
            "Esc                         Close dialog / clear selection",
            "Side panels scroll independently with the mouse wheel.",
            "This viewer displays saved data; it does not simulate traffic.",
        ], 680)
        self.button("Got it", (rect.right - 120, rect.bottom - 46, 92, 30), lambda: setattr(self, "help_visible", False), primary=True)

    def draw_error(self):
        lines = textwrap.wrap(self.error, 82) or ["Unknown file error"]
        visible = max(1, min(10, (self.screen.get_height() - 260) // 28))
        self.error_scroll = max(0, min(self.error_scroll, max(0, len(lines) - visible)))
        rect = self.overlay("Could not open this file", lines[self.error_scroll:self.error_scroll + visible], 760)
        if len(lines) > visible:
            self.text("Scroll to read more", (rect.x + 28, rect.bottom - 43), 11, MUTED)
        self.button("Dismiss", (rect.right - 128, rect.bottom - 46, 100, 30), lambda: setattr(self, "error", ""), primary=True)

    def draw_browser(self):
        browser = self.browser
        w, h = self.screen.get_size()
        rect = pg.Rect(0, 0, min(840, w - 80), min(620, h - 100))
        rect.center = self.screen.get_rect().center
        shade = pg.Surface((w, h), pg.SRCALPHA)
        shade.fill((0, 0, 0, 185))
        self.screen.blit(shade, (0, 0))
        pg.draw.rect(self.screen, PANEL, rect, border_radius=12)
        pg.draw.rect(self.screen, LINE, rect, 1, border_radius=12)
        self.actions = []
        self.text("Open a network", (rect.x + 24, rect.y + 22), 23, bold=True)
        self.text("Browse folders, or type a path and press Enter.", (rect.x + 24, rect.y + 58), 12, MUTED)
        self.button("Up", (rect.x + 24, rect.y + 90, 48, 34), lambda: browser.navigate(browser.directory.parent))
        path_rect = pg.Rect(rect.x + 82, rect.y + 90, rect.width - 188, 34)
        pg.draw.rect(self.screen, BG, path_rect, border_radius=5)
        pg.draw.rect(self.screen, ACCENT, path_rect, 1, border_radius=5)
        text = browser.path_text
        while text and font(12).size(text)[0] > path_rect.width - 16:
            text = text[1:]
        self.text(text, (path_rect.x + 8, path_rect.y + 9), 12, BLUE if self.path_selected_all else TEXT)
        self.actions.append((path_rect, lambda: setattr(self, "path_selected_all", True)))
        self.button("Go", (rect.right - 96, rect.y + 90, 72, 34), self.browser_open_path, primary=True)
        list_rect = pg.Rect(rect.x + 24, rect.y + 142, rect.width - 48, rect.height - 221)
        browser.scroll = max(0, min(browser.scroll, max(0, len(browser.entries) * 38 - list_rect.height)))
        self.screen.set_clip(list_rect)
        for i, entry in enumerate(browser.entries):
            row = pg.Rect(list_rect.x, list_rect.y + i * 38 - browser.scroll, list_rect.width, 35)
            if not row.colliderect(list_rect):
                continue
            if row.collidepoint(pg.mouse.get_pos()):
                pg.draw.rect(self.screen, RAISED, row, border_radius=5)
            folder = entry.is_dir()
            self.text("DIR" if folder else entry.suffix[1:].upper(), (row.x + 10, row.y + 11), 9, MUTED if folder else ACCENT, True)
            self.text(entry.name + (" /" if folder else ""), (row.x + 61, row.y + 8), 13, width=row.width - 78)
            self.actions.append((row.clip(list_rect), lambda p=entry: browser.navigate(p) if p.is_dir() else self.open_file(p)))
        if not browser.entries:
            self.text("No matching files in this folder.", (list_rect.x + 12, list_rect.y + 14), 13, MUTED)
        self.screen.set_clip(None)
        self.text(browser.error or "Supported: .pkt, .pka and plain XML", (rect.x + 24, rect.bottom - 64), 11, RED if browser.error else MUTED, width=rect.width - 48)
        self.button("Cancel", (rect.right - 124, rect.bottom - 44, 100, 28), lambda: setattr(self, "browser", None))

    def hit_test(self, pos):
        if not self.snapshot or not self.canvas.collidepoint(pos):
            return None
        radius = max(15, min(27, round(25 * self.camera.zoom)))
        for device in reversed(self.snapshot.devices):
            center = self.camera.screen(self.positions[device.index], self.canvas)
            if math.dist(pos, center) <= radius:
                return device
        for link in self.snapshot.links:
            if link.resolved:
                a = self.camera.screen(self.positions[link.source.index], self.canvas)
                b = self.camera.screen(self.positions[link.target.index], self.canvas)
                if distance_to_segment(pos, a, b) <= 5:
                    return link
        return None

    def event(self, event):
        if event.type == pg.WINDOWLEAVE:
            self.pointer_inside = False
            return
        if event.type == pg.WINDOWENTER:
            self.pointer_inside = True
            return
        if event.type == pg.QUIT:
            self.running = False
            return
        if event.type == pg.VIDEORESIZE:
            self.screen = pg.display.set_mode((max(1080, event.w), max(680, event.h)), pg.RESIZABLE)
            self.geometry()
            return
        if event.type == pg.DROPFILE:
            self.open_file(event.file)
            return
        if event.type == pg.KEYDOWN:
            self.key(event)
            return
        if event.type == pg.MOUSEWHEEL:
            pos = pg.mouse.get_pos()
            if self.browser:
                self.browser.scroll -= event.y * 38
            elif self.error:
                self.error_scroll -= event.y
            elif not self.help_visible and not self.pending:
                if self.left.collidepoint(pos):
                    if self.workspace_mode == "Physical":
                        self.physical_view.scroll -= event.y * 40
                    else:
                        self.sidebar_scroll -= event.y * 40
                elif self.right.collidepoint(pos):
                    self.detail_scroll -= event.y * 48
                elif self.canvas.collidepoint(pos):
                    self.camera.zoom_at(1.15 ** event.y, pos, self.active_canvas)
            return
        if event.type == pg.MOUSEBUTTONDOWN:
            if event.button == 1:
                for rect, action in reversed(self.actions):
                    if rect.collidepoint(event.pos):
                        action()
                        return
            if self.browser or self.help_visible or self.error or self.pending:
                return
            self.search_active = False
            if self.workspace_mode == "Physical" and self.canvas.collidepoint(event.pos):
                self.physical_view.pointer(event)
                return
            if self.canvas.collidepoint(event.pos):
                if event.button == 1:
                    hit = self.hit_test(event.pos)
                    self.choose(hit)
                    if isinstance(hit, Device):
                        self.dragging = (hit, self.camera.world(event.pos, self.canvas), self.positions[hit.index])
                    else:
                        self.pan_anchor = event.pos
                elif event.button in (2, 3):
                    self.pan_anchor = event.pos
        if event.type == pg.MOUSEBUTTONUP:
            if self.workspace_mode == "Physical":
                self.physical_view.pointer(event)
                return
            if event.button == 1:
                self.dragging = None
            if event.button in (1, 2, 3):
                self.pan_anchor = None
        if event.type == pg.MOUSEMOTION:
            if self.workspace_mode == "Physical":
                if not (self.browser or self.help_visible or self.error or self.pending):
                    self.physical_view.pointer(event)
                return
            self.hovered = self.hit_test(event.pos)
            if self.browser or self.help_visible or self.error or self.pending:
                return
            if self.dragging:
                item, start, original = self.dragging
                current = self.camera.world(event.pos, self.canvas)
                self.positions[item.index] = (original[0] + current[0] - start[0], original[1] + current[1] - start[1])
            elif self.pan_anchor:
                self.camera.x -= (event.pos[0] - self.pan_anchor[0]) / self.camera.zoom
                self.camera.y -= (event.pos[1] - self.pan_anchor[1]) / self.camera.zoom
                self.pan_anchor = event.pos

    def key(self, event):
        ctrl = bool(event.mod & (pg.KMOD_CTRL | pg.KMOD_META))
        shift = bool(event.mod & pg.KMOD_SHIFT)
        if self.browser:
            browser = self.browser
            if event.key == pg.K_ESCAPE:
                self.browser = None
            elif event.key == pg.K_RETURN:
                self.browser_open_path()
            elif ctrl and event.key == pg.K_a:
                self.path_selected_all = True
            elif event.key == pg.K_BACKSPACE:
                browser.path_text = "" if self.path_selected_all else browser.path_text[:-1]
                self.path_selected_all = False
            elif event.unicode and event.unicode.isprintable() and not ctrl:
                browser.path_text = event.unicode if self.path_selected_all else browser.path_text + event.unicode
                self.path_selected_all = False
            return
        if event.key == pg.K_ESCAPE:
            if self.error:
                self.error = ""
            elif self.help_visible:
                self.help_visible = False
            elif self.search_active or self.query:
                self.query, self.search_active = "", False
            else:
                self.choose(None)
            return
        if self.pending or self.help_visible or self.error:
            return
        if ctrl and event.key == pg.K_o:
            self.open_browser()
            return
        if ctrl and event.key == pg.K_f:
            self.search_active = True
            return
        if self.search_active:
            if event.key == pg.K_RETURN:
                matches = self.filtered_devices()
                if matches:
                    self.choose(matches[0], True)
                elif self.workspace_mode == "Physical" and self.physical_view.workspace:
                    nodes = [n for n in self.physical_view.workspace.nodes if self.query.casefold() in n.name.casefold()]
                    if nodes:
                        self.physical_view.enter(nodes[0].index)
                self.search_active = False
            elif event.key == pg.K_BACKSPACE:
                self.query = self.query[:-1]
            elif ctrl and event.key == pg.K_a:
                self.query = ""
            elif event.unicode and event.unicode.isprintable() and not ctrl:
                self.query += event.unicode
            self.sidebar_scroll = 0
            self.physical_view.scroll = 0
            return
        if event.key == pg.K_SLASH:
            self.search_active = True
        elif event.key == pg.K_f:
            self.fit(shift)
        elif event.key == pg.K_r and self.snapshot:
            if self.workspace_mode == "Physical":
                self.physical_view.refresh()
            else:
                self.positions = layout(self.snapshot.devices)
                self.fit()
        elif event.key == pg.K_p:
            self.set_workspace("Physical" if self.workspace_mode == "Logical" else "Logical")
        elif event.key == pg.K_BACKSPACE and self.workspace_mode == "Physical":
            self.physical_view.up()
        elif event.key == pg.K_l:
            self.toggle("port_labels")
        elif event.key == pg.K_n:
            self.toggle("notes_visible")
        elif event.key == pg.K_TAB and self.document and self.document.snapshots:
            self.set_snapshot((self.snapshot_index + 1) % len(self.document.snapshots))
        elif event.key in (pg.K_PLUS, pg.K_EQUALS, pg.K_KP_PLUS):
            self.camera.zoom_at(1.2, self.active_canvas.center, self.active_canvas)
        elif event.key in (pg.K_MINUS, pg.K_KP_MINUS):
            self.camera.zoom_at(1 / 1.2, self.active_canvas.center, self.active_canvas)
        elif event.key == pg.K_F1 or event.unicode == "?":
            self.help_visible = True

    def run(self, frames=None, screenshot=None):
        count = 0
        try:
            while self.running:
                self.poll_load()
                self.draw()
                pg.display.flip()
                for event in pg.event.get():
                    self.event(event)
                self.clock.tick(60)
                # Frame-limited runs wait for the initial background decode.
                if not self.pending:
                    count += 1
                if frames is not None and count >= frames:
                    if screenshot:
                        self.draw()
                        pg.image.save(self.screen, str(screenshot))
                    break
        finally:
            self.executor.shutdown(wait=True, cancel_futures=True)
            pg.quit()
