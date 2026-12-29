"""Puts bootloader, partition table and sketch into the one file that the page writes over USB.

pack.py <folder arduino-cli compiled into> <where the bootloader starts, hex> <file to write>

The first byte of the file belongs at that place of the flash, so it also works by hand:
esptool write-flash <place> <file>. The page leaves out 0x9000 to 0xe000, where a board keeps the Wi-Fi it knows, and
puts 16 bytes of chance at 0x8f00, behind the partition table (see savedAddress in the sketch).
"""
import pathlib
import sys

folder, at, out = pathlib.Path(sys.argv[1]), int(sys.argv[2], 16), pathlib.Path(sys.argv[3])
whole = bytearray(b"\xff" * 0x10000)


def put(place, data, end):
    assert data and place + len(data) <= end, (hex(place), len(data))
    whole[place:place + len(data)] = data


boot = (folder / "starter.ino.bootloader.bin").read_bytes()
app = (folder / "starter.ino.bin").read_bytes()
put(at, boot, 0x8000)
put(0x8000, (folder / "starter.ino.partitions.bin").read_bytes(), 0x9000)
put(0xE000, (folder / "boot_app0.bin").read_bytes(), 0x10000)
assert boot[0] == app[0] == 0xE9 and boot[12] == app[12] and len(app) <= 0x1E0000, (boot[12], app[12], len(app))
out.write_bytes(bytes(whole[at:]) + app)
print(out.name, len(app), "bytes of sketch, chip", app[12], "flash mode", boot[2], "size and speed", hex(boot[3]))
