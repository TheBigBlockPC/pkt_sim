"""Small ctypes binding to Libgcrypt's maintained Twofish-EAX implementation.

API reference: https://www.gnupg.org/documentation/manuals/gcrypt/Working-with-cipher-handles.html
No cipher or authentication primitives are implemented here.
"""

import ctypes as C
from ctypes.util import find_library
import os


class CryptoUnavailable(RuntimeError):
    pass


class AuthenticationError(ValueError):
    pass


class TwofishEAX:
    KEY = b"\x89" * 16
    NONCE = b"\x10" * 16

    def __init__(self):
        name = os.environ.get("PKT_LIBGCRYPT") or find_library("gcrypt")
        if not name:
            raise CryptoUnavailable(
                "Modern PKT files require Libgcrypt 1.8+. On Ubuntu/Debian install "
                "libgcrypt20; on macOS install libgcrypt with Homebrew. "
                "PKT_LIBGCRYPT may point to the library."
            )
        try:
            self.lib = C.CDLL(name)
        except OSError as exc:
            raise CryptoUnavailable(f"Cannot load Libgcrypt: {exc}") from exc
        signatures = {
            "gcry_check_version": ([C.c_char_p], C.c_char_p),
            "gcry_strerror": ([C.c_uint], C.c_char_p),
            "gcry_cipher_map_name": ([C.c_char_p], C.c_int),
            "gcry_cipher_open": ([C.POINTER(C.c_void_p), C.c_int, C.c_int, C.c_uint], C.c_uint),
            "gcry_cipher_close": ([C.c_void_p], None),
            "gcry_cipher_setkey": ([C.c_void_p, C.c_void_p, C.c_size_t], C.c_uint),
            "gcry_cipher_setiv": ([C.c_void_p, C.c_void_p, C.c_size_t], C.c_uint),
            "gcry_cipher_decrypt": ([C.c_void_p, C.c_void_p, C.c_size_t, C.c_void_p, C.c_size_t], C.c_uint),
            "gcry_cipher_checktag": ([C.c_void_p, C.c_void_p, C.c_size_t], C.c_uint),
        }
        try:
            for symbol, (args, result) in signatures.items():
                fn = getattr(self.lib, symbol)
                fn.argtypes, fn.restype = args, result
            if not self.lib.gcry_check_version(b"1.8.0"):
                raise CryptoUnavailable("Libgcrypt 1.8 or newer is required for EAX mode.")
        except AttributeError as exc:
            raise CryptoUnavailable("This Libgcrypt does not expose the required EAX API.") from exc

    def _check(self, result):
        if result:
            message = self.lib.gcry_strerror(result).decode("utf-8", "replace")
            raise CryptoUnavailable(f"Libgcrypt: {message}")

    def decrypt(self, envelope: bytes) -> bytes:
        if len(envelope) < 16:
            raise AuthenticationError("Missing EAX authentication tag.")
        ciphertext, tag = envelope[:-16], envelope[-16:]
        handle = C.c_void_p()
        # GCRY_CIPHER_MODE_EAX = 14, from the public Libgcrypt API enum.
        self._check(self.lib.gcry_cipher_open(
            C.byref(handle), self.lib.gcry_cipher_map_name(b"TWOFISH128"), 14, 0
        ))
        try:
            self._check(self.lib.gcry_cipher_setkey(handle, self.KEY, len(self.KEY)))
            self._check(self.lib.gcry_cipher_setiv(handle, self.NONCE, len(self.NONCE)))
            output = C.create_string_buffer(len(ciphertext))
            self._check(self.lib.gcry_cipher_decrypt(
                handle, output, len(ciphertext), ciphertext, len(ciphertext)
            ))
            if self.lib.gcry_cipher_checktag(handle, tag, 16):
                raise AuthenticationError("The modern PKT authentication tag did not verify.")
            return output.raw
        finally:
            self.lib.gcry_cipher_close(handle)
