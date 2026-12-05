# tpcr_blob.py - the byte buffer the character blobs are written into.
#
# Pointers inside a blob are written as OFFSETS from its start; the position of every
# pointer is remembered (relocs) and stored in the file, and the plugin adds the load
# address to each one after copying the blob into the game's memory (docs/FORMATS.md).
import struct


class Blob:
    def __init__(self):
        self.data = bytearray()
        self.relocs = []

    def here(self):
        return len(self.data)

    def word(self, v):
        self.data.extend(struct.pack('<I', v & 0xFFFFFFFF))

    def ptr(self, off):
        """a pointer to offset `off`, relocated at load"""
        self.relocs.append(self.here())
        self.word(off)

    def set_ptr(self, at, off):
        """fill in a pointer reserved earlier at `at`"""
        struct.pack_into('<I', self.data, at, off)
        self.relocs.append(at)

    def raw(self, b):
        self.data.extend(b)

    def zeros(self, n):
        self.data.extend(b'\0' * n)

    def align(self, n=4):
        while len(self.data) % n: self.data.append(0)
