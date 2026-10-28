"""Physical workspace navigation and schematic rack rendering."""

import math
import pygame as pg

from .physical import text
from .view import Camera


class PhysicalView:
    def __init__(self, app):
        self.app = app
        self.camera = Camera()
        self.current = None
        self.scroll = 0
        self.pan = None
        self.hovered = None
        self.positions = {}
        self.hits = []
        self.separated = False
        self.fallback = False

    @property
    def workspace(self):
        return self.app.snapshot.physical if self.app.snapshot else None

    @property
    def node(self):
        if self.workspace and self.current is not None and self.current >= 0:
            return self.workspace.nodes[self.current]
        return None

    @property
    def scene_rect(self):
        rect = self.app.canvas.copy()
        rect.top += 102
        rect.height = max(1, rect.height - 144)
        return rect

    @property
    def rack(self):
        return self.node is not None and self.node.kind == "4" and "rack" in self.node.name.casefold()

    def reset(self):
        self.current = self.workspace.roots[0] if self.workspace and self.workspace.roots else None
        self.scroll = 0
        self.pan = self.hovered = None
        self.refresh()

    def entries(self):
        if not self.workspace:
            return []
        if self.current == -1 or not self.workspace.nodes:
            return [("device", d.index) for d in self.app.snapshot.devices
                    if self.workspace.placements[d.index].node_index is None]
        return [("node", i) for i in (self.node.children if self.node else self.workspace.roots)]

    def refresh(self):
        self.positions = {}
        self.separated = False
        self.fallback = False
        for order, entry in enumerate(self.entries()):
            kind, index = entry
            position = self.workspace.nodes[index].position if kind == "node" else None
            if position is not None and any(abs(v) > 10_000_000 for v in position):
                position = None
            if self.rack:
                position = (0, order * 78)
            elif position is None:
                position = ((order % 4) * 180, (order // 4) * 140)
                self.fallback = True
            # Closely stacked locations are separated only in the display.
            while not self.rack and any(math.dist(position, previous) < 76 for previous in self.positions.values()):
                position = (position[0] + 96, position[1])
                self.separated = True
            self.positions[entry] = position
        self.fit()

    def fit(self, all_devices=False):
        points = []
        for entry, position in self.positions.items():
            devices = self.devices_for(entry)
            if not all_devices and devices and all("power distribution" in d.kind.casefold() for d in devices):
                continue
            points.append(position)
        if self.rack and points:
            points += [(-250, -50), (250, max(p[1] for p in points) + 50)]
        self.camera.fit(points or self.positions.values(), self.scene_rect)

    def enter(self, index):
        self.current = index
        self.pan = None
        self.hovered = None
        self.app.choose(self.node)
        self.refresh()

    def up(self):
        if self.node:
            self.enter(self.node.parent)
        else:
            self.enter(None)

    def focus_device(self, device):
        placement = self.workspace.placements[device.index] if self.workspace else None
        if placement and placement.node_index is not None:
            node = self.workspace.nodes[placement.node_index]
            self.enter(node.parent)
            position = self.positions.get(("node", node.index))
        else:
            self.enter(-1)
            position = self.positions.get(("device", device.index))
        if position:
            self.camera.x, self.camera.y = position
            self.camera.zoom = max(.9, self.camera.zoom)
        self.app.selected = device

    def devices_for(self, entry):
        kind, index = entry
        if kind == "device":
            return [self.app.snapshot.devices[index]]
        return [self.app.snapshot.devices[i] for i in self.workspace.nodes[index].device_indices]

    def activate(self, entry):
        devices = self.devices_for(entry)
        if len(devices) == 1:
            self.app.choose(devices[0])
        elif entry[0] == "node":
            self.enter(entry[1])

    def draw_sidebar(self):
        from .app import BG, PANEL, RAISED, LINE, TEXT, MUTED, ACCENT, color_for, icon
        app = self.app
        pg.draw.rect(app.screen, PANEL, app.left)
        pg.draw.line(app.screen, LINE, app.left.topright, app.left.bottomright)
        app.text("PHYSICAL LOCATIONS", (18, 134), 11, MUTED, True)
        search = pg.Rect(12, 166, 222, 35)
        pg.draw.rect(app.screen, BG, search, border_radius=6)
        pg.draw.rect(app.screen, ACCENT if app.search_active else LINE, search, 1, border_radius=6)
        app.text(app.query or "Search locations / devices…", (24, 175), 11, TEXT if app.query else MUTED, width=198)
        app.actions.append((search, lambda: setattr(app, "search_active", True)))
        rows = []
        if self.workspace:
            matches = {d.index for d in app.filtered_devices()}
            allowed = set()
            for node in self.workspace.nodes:
                if not app.query or app.query.casefold() in node.name.casefold() or any(i in matches for i in node.device_indices):
                    allowed.update(n.index for n in self.workspace.ancestors(node.index))
            for node in self.workspace.nodes:
                if node.index in allowed:
                    rows.append((node, len(self.workspace.ancestors(node.index)) - 1))
        rows.append((None, 0))
        self.scroll = max(0, min(self.scroll, max(0, len(rows) * 38 - app.list_rect.height)))
        app.screen.set_clip(app.list_rect)
        for row_index, (node, depth) in enumerate(rows):
            rect = pg.Rect(12, app.list_rect.y + row_index * 38 - self.scroll, 222, 35)
            if not rect.colliderect(app.list_rect):
                continue
            chosen = node is not None and (app.selected is node or self.current == node.index)
            if chosen or rect.collidepoint(pg.mouse.get_pos()):
                pg.draw.rect(app.screen, (29, 50, 61) if chosen else RAISED, rect, border_radius=5)
            x = rect.x + 10 + min(depth, 6) * 12
            device = app.snapshot.devices[node.device_indices[0]] if node and len(node.device_indices) == 1 else None
            if device:
                icon(app.screen, device.kind, (x + 9, rect.centery), color_for(device.kind), .45)
            else:
                app.text("›" if node else "?", (x + 2, rect.y + 7), 14, ACCENT)
            label = node.name if node else "Unplaced devices"
            app.text(label, (x + 23, rect.y + 9), 11, TEXT, chosen, width=rect.right - x - 28)
            def activate(n=node, d=device):
                if d:
                    self.focus_device(d)
                else:
                    self.enter(n.index if n else -1)
            app.actions.append((rect.clip(app.list_rect), activate))
            app.add_device_hover(rect.clip(app.list_rect), device)
        if not self.workspace or not self.workspace.nodes:
            app.text("No saved location hierarchy", (22, app.list_rect.y + 45), 10, MUTED, width=210)
        app.screen.set_clip(None)
        if len(rows) * 38 > app.list_rect.height:
            height = max(22, app.list_rect.height ** 2 / (len(rows) * 38))
            y = app.list_rect.y + self.scroll / (len(rows) * 38 - app.list_rect.height) * (app.list_rect.height - height)
            pg.draw.rect(app.screen, LINE, (238, y, 3, height), border_radius=2)

    def draw(self):
        from .app import BG, PANEL, RAISED, LINE, TEXT, MUTED, ACCENT, BLUE, AMBER, color_for, font, icon, shorten
        app = self.app
        canvas, scene = app.canvas, self.scene_rect
        self.hits = []
        if not self.workspace:
            app.center_text("No network snapshot is available.", canvas.center, 14, MUTED)
            return
        app.screen.set_clip(canvas)
        ancestors = self.workspace.ancestors(self.current) if self.node else []
        crumbs = "  /  ".join(n.name for n in ancestors)
        app.text(crumbs or "Physical workspace", (canvas.x + 22, canvas.y + 20), 11, MUTED, width=canvas.width - 44)
        title = self.node.name if self.node else "Unplaced devices" if self.current == -1 or not self.workspace.nodes else "All locations"
        app.text(title, (canvas.x + 22, canvas.y + 46), 23, bold=True, width=canvas.width - 44)
        app.text("Rack contents · schematic order" if self.rack else "Saved physical locations · click a location to enter", (canvas.x + 22, canvas.y + 80), 11, ACCENT)
        app.screen.set_clip(scene)
        for x in range(scene.x + 20, scene.right, 40):
            for y in range(scene.y + 20, scene.bottom, 40):
                pg.draw.circle(app.screen, (29, 40, 55), (x, y), 1)
        if self.rack and self.positions:
            top_left = self.camera.screen((-235, -48), scene)
            bottom_right = self.camera.screen((235, max(p[1] for p in self.positions.values()) + 48), scene)
            rack_rect = pg.Rect(round(top_left[0]), round(top_left[1]), round(bottom_right[0] - top_left[0]), round(bottom_right[1] - top_left[1]))
            pg.draw.rect(app.screen, PANEL, rack_rect, border_radius=6)
            pg.draw.rect(app.screen, LINE, rack_rect, 3, border_radius=6)
        occupied = []
        matched = {d.index for d in app.filtered_devices()}
        for order, entry in enumerate(self.entries()):
            devices = self.devices_for(entry)
            node = self.workspace.nodes[entry[1]] if entry[0] == "node" else None
            device = devices[0] if len(devices) == 1 else None
            name = device.name if device else node.name
            center = tuple(round(v) for v in self.camera.screen(self.positions[entry], scene))
            chosen = app.selected is device if device else app.selected is node
            color = color_for(device.kind) if device else BLUE
            dim = bool(app.query) and device is not None and device.index not in matched
            if dim:
                color = LINE
            if self.rack:
                rect = pg.Rect(0, 0, round(414 * self.camera.zoom), max(24, round(60 * self.camera.zoom)))
                rect.center = center
                pg.draw.rect(app.screen, (29, 50, 61) if chosen else RAISED, rect, border_radius=5)
                pg.draw.rect(app.screen, ACCENT if chosen else LINE, rect, 2 if chosen else 1, border_radius=5)
                for x in (rect.x + 9, rect.right - 9):
                    pg.draw.circle(app.screen, MUTED, (x, rect.centery), 2)
                icon(app.screen, device.kind if device else "Server", (rect.x + 43, rect.centery), color, min(.8, self.camera.zoom))
                if rect.width > 210:
                    app.text(name, (rect.x + 76, rect.centery - 17), 12, TEXT, chosen, width=rect.width - 112)
                    app.text(device.model if device else f"Saved type {node.kind}", (rect.x + 76, rect.centery + 3), 10, MUTED, width=rect.width - 112)
                    pg.draw.circle(app.screen, AMBER if device and device.power.lower() in {"false", "0"} else color, (rect.right - 26, rect.centery), 3)
            else:
                radius = max(13, min(30, round(28 * self.camera.zoom)))
                rect = pg.Rect(center[0] - radius, center[1] - radius, radius * 2, radius * 2)
                if device:
                    pg.draw.circle(app.screen, RAISED if chosen else PANEL, center, radius)
                    pg.draw.circle(app.screen, ACCENT if chosen else LINE, center, radius, 2 if chosen else 1)
                    icon(app.screen, device.kind, center, color, min(1, max(.5, self.camera.zoom)))
                else:
                    pg.draw.rect(app.screen, RAISED, rect, border_radius=6)
                    pg.draw.rect(app.screen, ACCENT if chosen else BLUE, rect, 2, border_radius=6)
                    app.center_text("›", center, max(14, round(radius * .9)), BLUE)
                rendered = font(11, chosen).render(shorten(name, 140, 11, chosen), True, MUTED if dim else TEXT)
                label = rendered.get_rect(midtop=(center[0], rect.bottom + 6))
                if chosen or self.hovered == entry or not any(label.colliderect(other) for other in occupied):
                    pg.draw.rect(app.screen, BG, label.inflate(6, 2), border_radius=2)
                    app.screen.blit(rendered, label)
                    occupied.append(label.inflate(8, 4))
            if rect.colliderect(scene):
                self.hits.append((rect, entry))
                app.add_device_hover(rect.clip(scene), device)
        if not self.positions:
            app.center_text("No saved objects in this location.", scene.center, 14, MUTED)
        app.screen.set_clip(canvas)
        footer = ("Schematic rack · saved slot and coordinates in inspector" if self.rack else
                  "No physical hierarchy saved · unplaced device inventory" if not self.workspace.nodes else
                  "Coordinates unavailable / too large · display grid used" if self.fallback else
                  "Display overlap separated · inspect for saved X/Y" if self.separated else
                  "Location map · external background artwork is not bundled")
        app.text(footer, (canvas.x + 20, canvas.bottom - 23), 10, MUTED, width=canvas.width - 40)
        app.screen.set_clip(None)

    def pointer(self, event):
        if event.type == pg.MOUSEBUTTONDOWN and event.button in (1, 2, 3):
            if event.button == 1:
                for rect, entry in reversed(self.hits):
                    if rect.collidepoint(event.pos):
                        self.activate(entry)
                        return
                self.app.choose(self.node)
            self.pan = event.pos
        elif event.type == pg.MOUSEBUTTONUP:
            self.pan = None
        elif event.type == pg.MOUSEMOTION:
            self.hovered = next((entry for rect, entry in reversed(self.hits) if rect.collidepoint(event.pos)), None)
            if self.pan:
                self.camera.x -= (event.pos[0] - self.pan[0]) / self.camera.zoom
                self.camera.y -= (event.pos[1] - self.pan[1]) / self.camera.zoom
                self.pan = event.pos
