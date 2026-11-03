"""Offline .ptdev packaging and source-contract regressions (no GUI required)."""

import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
import zipfile

from tools.package_devices import DescriptorError, ROOT, read_descriptor, write_package


class DeviceDescriptorTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.source = self.root / "sources"
        self.device = self.source / "cisco-1941"
        shutil.copytree(ROOT / "devices/cisco-1941", self.device)

    def change(self, name, update):
        path = self.device / name
        document = json.loads(path.read_text())
        update(document)
        path.write_text(json.dumps(document))

    def cli(self, *arguments):
        return subprocess.run([sys.executable, str(ROOT / "tools/package_devices.py"),
                               "--source", str(self.source), *map(str, arguments)],
                              cwd=self.root, capture_output=True, text=True)

    def test_catalog_hardware_and_svg_assets(self):
        expected = {"cisco-2960-24tt-l": (26, 0), "cisco-2960-48tt-l": (50, 0),
                    "cisco-1941": (2, 0), "cisco-2911": (3, 0),
                    "netgear-cm500": (1, 1), "netgear-cm600": (1, 1)}
        self.assertEqual({p.name for p in (ROOT / "devices").iterdir() if p.is_dir()}, set(expected))
        for name, counts in expected.items():
            with self.subTest(name=name):
                files = read_descriptor(ROOT / "devices" / name)
                ports = json.loads(files["hardware.json"])["ports"]
                self.assertEqual(tuple(sum(p["medium"] == medium for p in ports)
                                       for medium in ("ethernet", "coax")), counts)
                for path, contents in files.items():
                    if path.endswith(".svg"):
                        self.assertEqual(ET.fromstring(contents).tag, "{http://www.w3.org/2000/svg}svg")

    def test_archive_round_trip_and_reproducibility(self):
        first, second = self.root / "first.ptdev", self.root / "second.ptdev"
        files = read_descriptor(self.device)
        write_package(files, first)
        for path in self.device.rglob("*"):
            if path.is_file():
                os.utime(path, (1700000000, 1700000000))
                path.chmod(0o600)
        write_package(read_descriptor(self.device), second)
        self.assertEqual(first.read_bytes(), second.read_bytes())
        with zipfile.ZipFile(first) as archive:
            self.assertIsNone(archive.testzip())
            self.assertEqual(archive.namelist(), sorted(files))
            self.assertEqual({p: archive.read(p) for p in archive.namelist()}, files)
            for entry in archive.infolist():
                self.assertEqual(entry.date_time, (1980, 1, 1, 0, 0, 0))
                self.assertEqual(entry.external_attr >> 16, 0o100644)

    def test_cli_selection_and_check_from_other_working_directory(self):
        output = self.root / "output"
        checked = self.cli("--check", "--output", output)
        self.assertEqual(checked.returncode, 0, checked.stderr)
        self.assertFalse(output.exists())
        built = self.cli("cisco-1941", "--output", output)
        self.assertEqual(built.returncode, 0, built.stderr)
        self.assertEqual([p.name for p in output.iterdir()], ["cisco-1941.ptdev"])

    def test_missing_and_unsafe_references(self):
        for reference in ("assets/missing.svg", "../outside.svg", "/tmp/outside.svg", "assets\\icon.svg"):
            with self.subTest(reference=reference):
                self.change("device.json", lambda d: d["assets"].update(icon=reference))
                with self.assertRaises(DescriptorError):
                    read_descriptor(self.device)

    def test_packaged_obj_model_dependencies(self):
        (self.device / "assets/body.obj").write_text("mtllib body.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n")
        (self.device / "assets/body.mtl").write_text("newmtl shell\nmap_Kd skin.png\n")
        self.change("hardware.json", lambda h: h["physical"].update(model="assets/body.obj"))
        with self.assertRaisesRegex(DescriptorError, "missing referenced file"):
            read_descriptor(self.device)
        shutil.copyfile(ROOT / "assets/textures/wood.png", self.device / "assets/skin.png")
        files = read_descriptor(self.device)
        self.assertIn("assets/body.obj", files)
        self.assertIn("assets/body.mtl", files)
        self.assertIn("assets/skin.png", files)
        (self.device / "assets/body.mtl").write_text("newmtl shell\nmap_Kd ../outside.png\n")
        with self.assertRaisesRegex(DescriptorError, "unsafe path"):
            read_descriptor(self.device)

    def test_packaged_glb_model_dependencies(self):
        contents = json.dumps({"asset": {"version": "2.0"}, "images": [{"uri": "skin.png"}]}).encode()
        contents += b" " * (-len(contents) % 4)
        binary = struct.pack("<5I", 0x46546C67, 2, 20 + len(contents), len(contents), 0x4E4F534A) + contents
        (self.device / "assets/body.glb").write_bytes(binary)
        self.change("hardware.json", lambda h: h["physical"].update(model="assets/body.glb"))
        with self.assertRaisesRegex(DescriptorError, "missing referenced file"):
            read_descriptor(self.device)
        shutil.copyfile(ROOT / "assets/textures/wood.png", self.device / "assets/skin.png")
        self.assertEqual(read_descriptor(self.device)["assets/body.glb"], binary)
        (self.device / "assets/body.glb").write_bytes(b"invalid")
        with self.assertRaisesRegex(DescriptorError, "truncated GLB"):
            read_descriptor(self.device)

    def test_packaged_ply_models(self):
        model = self.device / "assets/body.ply"
        contents = (b"ply\nformat ascii 1.0\ncomment TextureFile skin.png\n"
                    b"element vertex 3\nproperty float x\nproperty float y\nproperty float z\n"
                    b"element face 1\nproperty list uchar int vertex_indices\nend_header\n"
                    b"0 0 0\n1 0 0\n0 1 0\n3 0 1 2\n")
        model.write_bytes(contents)
        self.change("hardware.json", lambda h: h["physical"].update(model="assets/body.ply"))
        with self.assertRaisesRegex(DescriptorError, "missing referenced file"):
            read_descriptor(self.device)
        shutil.copyfile(ROOT / "assets/textures/wood.png", self.device / "assets/skin.png")
        self.assertEqual(read_descriptor(self.device)["assets/body.ply"], contents)
        model.write_bytes(contents.replace(b"skin.png", b"../skin.png"))
        with self.assertRaisesRegex(DescriptorError, "unsafe path"):
            read_descriptor(self.device)
        model.write_bytes(b"invalid")
        with self.assertRaises(DescriptorError):
            read_descriptor(self.device)
        for encoding in (b"binary_little_endian", b"binary_big_endian"):
            model.write_bytes(contents.replace(b"ascii", encoding).split(b"end_header\n")[0] + b"end_header\n\x00\xff")
            self.assertIn("assets/body.ply", read_descriptor(self.device))

    def test_duplicate_ports_and_layout_mismatch(self):
        self.change("hardware.json", lambda h: h["ports"].append(h["ports"][0]))
        with self.assertRaisesRegex(DescriptorError, "duplicate port"):
            read_descriptor(self.device)

    def test_unknown_layout_port_and_wrong_panel(self):
        self.change("ui/layout.json", lambda layout: layout["views"][0]["ports"].append("unknown"))
        with self.assertRaisesRegex(DescriptorError, "unknown port"):
            read_descriptor(self.device)
        self.change("ui/layout.json", lambda layout: layout["views"][0].update(ports=["Console"]))
        with self.assertRaisesRegex(DescriptorError, "different panel"):
            read_descriptor(self.device)

    def test_out_of_bounds_geometry(self):
        self.change("hardware.json", lambda h: h["ports"][0]["position"].update(u=1.1))
        with self.assertRaisesRegex(DescriptorError, "position.u"):
            read_descriptor(self.device)

    def test_malformed_and_duplicate_json(self):
        for contents in ('{', '{"format": "ptdev", "format": "ptdev"}', '{"value": NaN}', '{"value": 1e999}'):
            with self.subTest(contents=contents):
                (self.device / "manifest.json").write_text(contents)
                with self.assertRaises(DescriptorError):
                    read_descriptor(self.device)

    def test_symlinks_are_rejected(self):
        for name, target in (("outside.md", ROOT / "README.md"), ("linked-assets", self.device / "assets")):
            with self.subTest(name=name):
                link = self.device / name
                try:
                    link.symlink_to(target, target_is_directory=target.is_dir())
                except OSError:
                    self.skipTest("symlink creation unavailable")
                with self.assertRaisesRegex(DescriptorError, "symlinks"):
                    read_descriptor(self.device)
                link.unlink()

    def test_case_collisions_and_scratch_files(self):
        for name in ("assets/ICON.svg", ".secret", "notes.txt"):
            with self.subTest(name=name):
                path = self.device / name
                # On case-insensitive filesystems the collision cannot be created.
                if path.exists():
                    continue
                path.write_text("scratch")
                with self.assertRaises(DescriptorError):
                    read_descriptor(self.device)
                path.unlink()

    def test_failed_batch_writes_nothing(self):
        shutil.copytree(ROOT / "devices/netgear-cm500", self.source / "netgear-cm500")
        (self.source / "netgear-cm500/device.json").write_text("{}")
        output = self.root / "output"
        result = self.cli("--output", output)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("error:", result.stderr)
        self.assertFalse(output.exists())

    def test_invalid_selection_and_output_inside_source(self):
        for arguments in (("../cisco-1941",), ("missing-device",),
                          ("cisco-1941", "cisco-1941"), ("--output", self.device / "output")):
            with self.subTest(arguments=arguments):
                self.assertNotEqual(self.cli(*arguments).returncode, 0)
        self.assertFalse((self.device / "output").exists())

    def test_ui_action_and_control_bindings(self):
        self.change("ui/layout.json", lambda layout: layout["controls"][1].update(action="undeclared"))
        with self.assertRaisesRegex(DescriptorError, "undeclared UI action"):
            read_descriptor(self.device)
        self.change("ui/layout.json", lambda layout: layout["controls"][1].update(action="power-toggle", type="unknown"))
        with self.assertRaisesRegex(DescriptorError, "unknown UI control"):
            read_descriptor(self.device)

    def test_prune_removes_only_stale_packages_after_success(self):
        output = self.root / "output"
        output.mkdir()
        (output / "old.ptdev").write_bytes(b"old")
        (output / "notes.md").write_text("retain")
        result = self.cli("--output", output, "--prune")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertFalse((output / "old.ptdev").exists())
        self.assertTrue((output / "notes.md").exists())
        (output / "old.ptdev").write_bytes(b"old")
        (self.device / "manifest.json").write_text("{}")
        self.assertNotEqual(self.cli("--output", output, "--prune").returncode, 0)
        self.assertTrue((output / "old.ptdev").exists())

    @unittest.skipUnless(shutil.which("lua"), "Lua interpreter is optional")
    def test_bundled_lua_callbacks_in_restricted_environment(self):
        for folder in sorted(p for p in (ROOT / "devices").iterdir() if p.is_dir()):
            with self.subTest(device=folder.name):
                files = read_descriptor(folder)
                hardware = json.loads(files["hardware.json"])
                device = json.loads(files["device.json"])
                def callback(path):
                    return 'assert(load([====[' + files[path].decode() + ']====], "callback", "t", env))()'
                program = '''local env = {ipairs=ipairs, string={lower=string.lower, trim=function(s) return string.match(s, "^%s*(.-)%s*$") end},
                    table={concat=table.concat}}
                assert(env.io == nil and env.os == nil and env.require == nil)
                '''
                program += 'local device = {id=%s, manufacturer=%s, model=%s}\n' % tuple(
                    json.dumps(device[key]) for key in ("id", "manufacturer", "model"))
                program += 'local hardware = {ports={' + ','.join('{id=%s, medium=%s}' % (
                    json.dumps(p['id']), json.dumps(p['medium'])) for p in hardware['ports']) + '}}\n'
                program += 'local startup = ' + callback('scripts/startup.lua') + '\n'
                program += 'local cli = ' + callback('scripts/cli.lua') + '\n'
                program += 'local interact = ' + callback('ui/interactions.lua') + '\n'
                program += '''local state = startup(device, hardware)
                assert(state.powered and state.hostname == device.id)
                assert(string.find(cli(state, " SHOW VERSION ", device, hardware), device.model, 1, true))
                assert(string.find(cli(state, "show interfaces status", device, hardware), hardware.ports[1].id, 1, true))
                assert(string.find(cli(state, "help", device, hardware), "show version", 1, true))
                assert(cli(state, "invalid", device, hardware) == "Unsupported command. Type help.")
                assert(interact(state, "power-toggle", device, hardware) and not state.powered)
                assert(cli(state, "help", device, hardware) == "Device is powered off.")
                state.ports[hardware.ports[1].id].admin_up = false
                assert(interact(state, "reset", device, hardware))
                assert(state.powered and state.ports[hardware.ports[1].id].admin_up)
                assert(not interact(state, "unknown", device, hardware))
                assert(startup(device, hardware).ports ~= state.ports)
                '''
                result = subprocess.run([shutil.which("lua"), "-"], input=program,
                                        text=True, capture_output=True, timeout=10)
                self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
