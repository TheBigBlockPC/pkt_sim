"""Exercise user interactions through actual Pygame event objects."""

import os
os.environ.setdefault("SDL_VIDEODRIVER", "dummy")
os.environ.setdefault("PYGAME_HIDE_SUPPORT_PROMPT", "1")

from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import pygame as pg

from pkt_viewer import decode, load
from pkt_viewer.app import App
from pkt_viewer.view import Camera

ROOT = Path(__file__).resolve().parents[1]


class CameraTests(unittest.TestCase):
    def test_zoom_keeps_pointer_world_position(self):
        camera = Camera(34, 67, .5)
        rect = pg.Rect(246, 114, 700, 600)
        pointer = (530, 288)
        before = camera.world(pointer, rect)
        camera.zoom_at(1.8, pointer, rect)
        after = camera.world(pointer, rect)
        self.assertAlmostEqual(before[0], after[0])
        self.assertAlmostEqual(before[1], after[1])


class AppTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.document = load(ROOT / "enterprise-network.pkt")

    def setUp(self):
        self.app = App()
        self.app.document = self.document
        self.app.set_snapshot(0)
        self.app.draw()

    def tearDown(self):
        self.app.executor.shutdown(wait=True, cancel_futures=True)
        pg.quit()

    def key(self, key, text="", mod=0):
        self.app.event(pg.event.Event(pg.KEYDOWN, key=key, unicode=text, mod=mod))

    def test_selection_drag_and_reset_do_not_mutate_document(self):
        app = self.app
        node = app.snapshot.devices[0]
        original = node.position
        center = tuple(round(n) for n in app.camera.screen(app.positions[node.index], app.canvas))
        self.assertIs(app.hit_test(center), node)
        app.event(pg.event.Event(pg.MOUSEBUTTONDOWN, button=1, pos=center))
        self.assertIs(app.selected, node)
        app.event(pg.event.Event(pg.MOUSEMOTION, pos=(center[0] + 60, center[1] + 40)))
        app.event(pg.event.Event(pg.MOUSEBUTTONUP, button=1, pos=center))
        self.assertNotEqual(app.positions[node.index], original)
        self.assertEqual(node.position, original)
        self.key(pg.K_r, "r")
        self.assertEqual(app.positions[node.index], original)

    def test_search_enter_focuses_and_escape_clears(self):
        self.key(pg.K_SLASH, "/")
        for char in "ISP":
            self.key(ord(char.lower()), char)
        self.assertEqual([d.name for d in self.app.filtered_devices()], ["ISP Router"])
        self.key(pg.K_RETURN, "\r")
        self.assertEqual(self.app.selected.name, "ISP Router")
        self.assertFalse(self.app.search_active)
        self.key(pg.K_ESCAPE)
        self.assertEqual(self.app.query, "")

    def test_click_sidebar_and_config_and_scroll(self):
        app = self.app
        app.event(pg.event.Event(pg.MOUSEBUTTONDOWN, button=1, pos=(100, 241)))
        self.assertEqual(app.selected.name, "Router0")
        app.draw()
        app.event(pg.event.Event(pg.MOUSEBUTTONDOWN, button=1, pos=(app.right.x + 198, 214)))
        self.assertEqual(app.tab, "Config")
        app.draw()
        self.assertGreater(app.detail_height, app.detail_rect.height)
        with patch("pygame.mouse.get_pos", return_value=app.detail_rect.center):
            app.event(pg.event.Event(pg.MOUSEWHEEL, x=0, y=-4))
        app.draw()
        self.assertGreater(app.detail_scroll, 0)

    def test_link_selection(self):
        link = self.app.snapshot.links[0]
        self.app.choose(link)
        self.app.draw()
        self.assertIs(self.app.selected, link)
        self.assertIn(link.from_port, " ".join(line[0] for line in self.app._detail_lines()))

    def test_file_browser_navigation_and_typed_path(self):
        app = self.app
        self.key(pg.K_o, "o", pg.KMOD_CTRL)
        self.assertIsNotNone(app.browser)
        app.draw()
        self.key(pg.K_a, "a", pg.KMOD_CTRL)
        for char in str(ROOT / "enterprise-network.pkt"):
            self.key(0, char)
        self.key(pg.K_RETURN, "\r")
        self.assertIsNone(app.browser)
        app.pending.result(timeout=5)
        app.poll_load()
        self.assertEqual(app.document.profile, "modern")
        self.assertIsNone(app.pending)

    def test_bad_file_preserves_existing_document(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "broken.pkt"
            path.write_bytes(b"broken file")
            self.app.open_file(path)
            try:
                self.app.pending.result(timeout=5)
            except ValueError:
                pass
            self.app.poll_load()
            self.assertTrue(self.app.error)
            self.assertIs(self.app.document, self.document)
            self.app.draw()
            self.key(pg.K_ESCAPE)
            self.assertFalse(self.app.error)

    def test_fit_all_resize_and_help(self):
        original_zoom = self.app.camera.zoom
        self.key(pg.K_f, "F", pg.KMOD_SHIFT)
        self.assertLess(self.app.camera.zoom, original_zoom)
        self.app.event(pg.event.Event(pg.VIDEORESIZE, w=1080, h=680))
        self.app.draw()
        self.assertEqual(self.app.screen.get_size(), (1080, 680))
        self.key(pg.K_F1)
        self.app.draw()
        self.assertTrue(self.app.help_visible)
        self.key(pg.K_ESCAPE)
        self.assertFalse(self.app.help_visible)

    def test_activity_cycle_and_empty_activity_render(self):
        self.app.document = decode(b'<PACKETTRACER5_ACTIVITY><PACKETTRACER5/><PACKETTRACER5/></PACKETTRACER5_ACTIVITY>')
        self.app.set_snapshot(0)
        self.app.draw()
        self.key(pg.K_TAB, "\t")
        self.app.draw()
        self.assertEqual(self.app.snapshot.role, "Initial / reset")
        self.app.document = decode(b'<PACKETTRACER_ACTIVITY/>')
        self.app.set_snapshot(0)
        self.app.draw()
        self.assertIsNone(self.app.snapshot)

    def test_minimap_focuses_outlying_device(self):
        app = self.app
        utility = next(d for d in app.snapshot.devices if "Power Distribution" in d.kind)
        left, top, scale = app.minimap_transform
        pos = (round(app.minimap_rect.x + 10 + (utility.position[0] - left) * scale),
               round(app.minimap_rect.y + 10 + (utility.position[1] - top) * scale))
        with patch("pygame.mouse.get_pos", return_value=pos):
            app.event(pg.event.Event(pg.MOUSEBUTTONDOWN, button=1, pos=pos))
        self.assertLess(abs(app.camera.x - utility.position[0]), 100)
        self.assertLess(abs(app.camera.y - utility.position[1]), 100)

    def test_physical_tab_navigation_and_rack_device_selection(self):
        app = self.app
        app.event(pg.event.Event(pg.MOUSEBUTTONDOWN, button=1, pos=(180, 91)))
        self.assertEqual(app.workspace_mode, "Physical")
        view = app.physical_view
        app.draw()
        # Enter the city through the canvas, then visit the rack from the tree.
        rect, _ = view.hits[0]
        app.event(pg.event.Event(pg.MOUSEBUTTONDOWN, button=1, pos=rect.center))
        self.assertEqual(view.node.name, "Home City")
        self.key(pg.K_BACKSPACE)
        self.assertEqual(view.node.name, "Intercity")
        rack = next(n for n in view.workspace.nodes if n.name == "Rack")
        view.enter(rack.index)
        app.draw()
        self.assertTrue(view.rack)
        self.assertEqual(len(view.entries()), 8)
        rect, entry = next((rect, entry) for rect, entry in view.hits
                           if any(d.name == "Router0" for d in view.devices_for(entry)))
        app.event(pg.event.Event(pg.MOUSEBUTTONDOWN, button=1, pos=rect.center))
        self.assertEqual(app.selected.name, "Router0")
        app.draw()
        app.event(pg.event.Event(pg.MOUSEBUTTONDOWN, button=1, pos=(app.right.x + 278, 214)))
        app.draw()
        self.assertEqual(app.tab, "Physical")
        text = " ".join(line[0] for line in app._detail_lines())
        self.assertIn("Corporate Office", text)
        self.assertIn("Hardware", text.title())

    def test_physical_search_focus_and_logical_layout_preserved(self):
        app = self.app
        original_positions = dict(app.positions)
        camera = app.logical_camera.x, app.logical_camera.y, app.logical_camera.zoom
        self.key(pg.K_p, "p")
        self.key(pg.K_SLASH, "/")
        for char in "ISP":
            self.key(ord(char.lower()), char)
        self.key(pg.K_RETURN, "\r")
        self.assertEqual(app.selected.name, "ISP Router")
        self.assertTrue(app.physical_view.rack)
        self.key(pg.K_p, "p")
        self.assertEqual(app.workspace_mode, "Logical")
        self.assertEqual(app.positions, original_positions)
        self.assertEqual((app.logical_camera.x, app.logical_camera.y, app.logical_camera.zoom), camera)

    def test_missing_physical_tree_and_snapshot_switch(self):
        self.app.document = decode(b'<PACKETTRACER5_ACTIVITY><PACKETTRACER5/><PACKETTRACER5/></PACKETTRACER5_ACTIVITY>')
        self.app.set_snapshot(0)
        self.app.set_workspace("Physical")
        self.app.draw()
        self.key(pg.K_TAB, "\t")
        self.app.draw()
        self.assertEqual(self.app.snapshot.role, "Initial / reset")
        self.assertEqual(self.app.physical_view.entries(), [])

    def test_physical_pan_and_resize_preserve_saved_values(self):
        app = self.app
        app.set_workspace("Physical")
        saved = self.document.payload
        app.draw()
        position = (app.canvas.x + 10, app.canvas.bottom - 100)
        before = app.camera.x, app.camera.y
        app.event(pg.event.Event(pg.MOUSEBUTTONDOWN, button=3, pos=position))
        app.event(pg.event.Event(pg.MOUSEMOTION, pos=(position[0] + 80, position[1] + 50)))
        app.event(pg.event.Event(pg.MOUSEBUTTONUP, button=3, pos=position))
        self.assertNotEqual((app.camera.x, app.camera.y), before)
        app.event(pg.event.Event(pg.VIDEORESIZE, w=1080, h=680))
        app.draw()
        self.assertEqual(self.document.payload, saved)

    def hover(self, pos, tick):
        with patch("pygame.mouse.get_pos", return_value=pos), patch("pygame.time.get_ticks", return_value=tick):
            self.app.draw()

    def test_hover_tooltip_delay_and_dismiss_without_selection(self):
        app = self.app
        node = app.snapshot.devices[0]
        pos = tuple(round(v) for v in app.camera.screen(app.positions[node.index], app.canvas))
        self.hover(pos, 1000)
        self.assertIs(app.tooltip_device, node)
        self.assertIsNone(app.tooltip_rect)
        self.hover(pos, 1349)
        self.assertIsNone(app.tooltip_rect)
        self.hover(pos, 1350)
        self.assertIsNotNone(app.tooltip_rect)
        self.assertIsNone(app.selected)
        self.hover((20, 20), 1400)
        self.assertIsNone(app.tooltip_device)
        self.assertIsNone(app.tooltip_rect)

    def test_hover_sidebar_and_modals(self):
        app = self.app
        self.hover((100, 353), 1000)
        self.hover((100, 353), 1400)
        self.assertEqual(app.tooltip_device.name, "Switch0")
        self.assertIsNotNone(app.tooltip_rect)
        app.open_browser()
        self.hover((100, 353), 1500)
        self.assertIsNone(app.tooltip_rect)
        self.assertIsNone(app.tooltip_device)

    def test_physical_rack_hover_and_window_bounds(self):
        app = self.app
        app.set_workspace("Physical")
        view = app.physical_view
        view.enter(next(n.index for n in view.workspace.nodes if n.name == "Rack"))
        app.draw()
        rect, _ = next((r, e) for r, e in view.hits if any(d.name == "Access Point IT" for d in view.devices_for(e)))
        self.hover(rect.center, 1000)
        self.hover(rect.center, 1400)
        self.assertEqual(app.tooltip_device.name, "Access Point IT")
        self.assertTrue(app.screen.get_rect().contains(app.tooltip_rect))
        # Check edge placement independently of current scene geometry.
        point = (app.screen.get_width() - 4, app.screen.get_height() - 4)
        node = app.snapshot.devices[0]
        app.hover_regions = [(pg.Rect(point[0] - 1, point[1] - 1, 3, 3), node)]
        app.tooltip_device, app.tooltip_since = node, 1000
        with patch("pygame.mouse.get_pos", return_value=point), patch("pygame.time.get_ticks", return_value=1500):
            app.draw_device_tooltip()
        self.assertTrue(app.screen.get_rect().inflate(-24, -24).contains(app.tooltip_rect))

    def test_tooltips_suppressed_while_dragging_or_outside_window(self):
        app = self.app
        pos = (100, 241)
        self.hover(pos, 1000)
        self.hover(pos, 1400)
        self.assertIsNotNone(app.tooltip_rect)
        app.event(pg.event.Event(pg.WINDOWLEAVE))
        self.hover(pos, 1500)
        self.assertIsNone(app.tooltip_rect)
        app.event(pg.event.Event(pg.WINDOWENTER))
        self.hover(pos, 1600)
        self.hover(pos, 2000)
        self.assertIsNotNone(app.tooltip_rect)
        app.pan_anchor = (200, 200)
        self.hover(pos, 2100)
        self.assertIsNone(app.tooltip_rect)


if __name__ == "__main__":
    unittest.main()
