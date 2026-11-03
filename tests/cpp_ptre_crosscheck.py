"""Exercise C++ PTRE packages against Python's independent ZIP/JSON readers."""
import io
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import warnings
import zipfile


class Streaming(io.BytesIO):
    def seekable(self):
        return False

    def seek(self, *args):
        raise io.UnsupportedOperation("streaming archive")


def main():
    executable, root = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    network = (root / "samples/basic-lan.netsim").read_bytes()
    metadata = {"format": "ptre", "version": 1, "network": "network.netsim",
                "name": "Python 🚀", "vendor": {"options": [None, True, 1.25]}}
    contents = {"manifest.json": json.dumps(metadata).encode(),
                "network.netsim": network,
                "assets/images/unused.bin": bytes(range(256)),
                "machines/未来/disk.bin": b"\x00VM" * 100,
                "extensions/vendor/settings.json": b'{"future":true}'}

    def archive(entries, compression=zipfile.ZIP_DEFLATED, streaming=False):
        buffer = Streaming() if streaming else io.BytesIO()
        with zipfile.ZipFile(buffer, "w", compression=compression) as z:
            z.comment = b"PTRE interoperability test"
            for name, data in entries.items():
                entry = zipfile.ZipInfo(name)
                # ZipInfo replaces the host separator on Windows. Preserve the
                # exact entry so malformed backslash paths reach the C++ reader.
                entry.filename = name
                z.writestr(entry, data, compress_type=compression)
        return buffer.getvalue()

    with tempfile.TemporaryDirectory(prefix="ptre-crosscheck-") as temp:
        directory = Path(temp)
        source, target = directory / "input.ptre", directory / "output.ptre"

        def convert(data, valid=True):
            source.write_bytes(data)
            if target.exists():
                target.unlink()
            result = subprocess.run([str(executable), "--roundtrip", str(source), str(target)],
                                    capture_output=True, text=True)
            assert (result.returncode == 0) == valid, result.stderr or "invalid archive accepted"
            if not valid:
                assert not target.exists(), "failed open wrote output"

        for compression in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
            for streaming in (False, True):
                convert(archive(contents, compression, streaming))
                with zipfile.ZipFile(target) as z:
                    assert z.testzip() is None
                    manifest = json.loads(z.read("manifest.json"))
                    assert manifest["vendor"] == metadata["vendor"]
                    assert manifest["format"] == "ptre" and manifest["version"] == 1
                    for name, data in contents.items():
                        if name not in ("network.netsim", "manifest.json"):
                            assert z.read(name) == data, name
                    assert z.read("network.netsim").startswith(b"<NETSIM")

        # C++ bundles real external image files into assets and restores those
        # bytes when exporting the package back to standalone NETSIM.
        icon = (root / "assets/icons/router.png").read_bytes()
        external = directory / "icon.png"
        external.write_bytes(icon)
        xml = network.replace(b"<logical_background></logical_background>",
                              b"<logical_background>" + str(external).encode() + b"</logical_background>")
        assert xml != network, "fixture background field changed"
        source_xml = directory / "external.netsim"
        source_xml.write_bytes(xml)
        subprocess.run([str(executable), "--roundtrip", str(source_xml), str(target)], check=True)
        external.unlink()
        with zipfile.ZipFile(target) as z:
            images = [name for name in z.namelist() if name.startswith("assets/backgrounds/") and not name.endswith("/")]
            assert len(images) == 1 and z.read(images[0]) == icon
            assert b"iVBOR" not in z.read("network.netsim"), "image was duplicated as base64"
        subprocess.run([str(executable), "--roundtrip", str(target), str(directory / "export.netsim")], check=True)
        assert b"iVBOR" in (directory / "export.netsim").read_bytes()

        for path in ("../escape", "/absolute", "assets/../../escape", "assets\\escape", "C:/escape"):
            convert(archive(dict(contents, **{path: b"unsafe"})), False)
        for key in ("manifest.json", "network.netsim"):
            convert(archive({k: v for k, v in contents.items() if k != key}), False)
        for manifest in (b"{}", b"{bad", b"[]", b"{\"format\":\"ptre\",\"version\":99,\"network\":\"network.netsim\"}"):
            convert(archive(dict(contents, **{"manifest.json": manifest})), False)
        buffer = io.BytesIO()
        with zipfile.ZipFile(buffer, "w") as z:
            for name, data in contents.items():
                z.writestr(name, data)
            with warnings.catch_warnings():
                warnings.simplefilter("ignore")
                z.writestr("network.netsim", network)
        convert(buffer.getvalue(), False)
        symlink = zipfile.ZipInfo("assets/link")
        symlink.create_system = 3
        symlink.external_attr = 0o120777 << 16
        buffer = io.BytesIO()
        with zipfile.ZipFile(buffer, "w") as z:
            for name, data in contents.items():
                z.writestr(name, data)
            z.writestr(symlink, b"/tmp/target")
        convert(buffer.getvalue(), False)
        good = archive(contents)
        for offset, value, width in ((8, 1, 2), (10, 99, 2), (24, 0xffffffff, 4)):
            broken = bytearray(good)
            central = broken.index(b"PK\x01\x02")
            struct.pack_into("<H" if width == 2 else "<I", broken, central + offset, value)
            convert(broken, False)
        convert(good[:-1], False)
    print("PASS Python/C++ ZIP compatibility: stored/deflate, descriptors, Unicode, assets, metadata, malformed archives")


if __name__ == "__main__":
    main()
