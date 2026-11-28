"""Decode the C writer's binary image independently (no firmware CRC or parser)."""
from pathlib import Path
from struct import unpack_from
from zlib import crc32

image = Path("firmware/build/host/journal-30.bin").read_bytes()
assert len(image) == 4096
for index in range(30):
    slot = image[32*index:32*(index+1)]
    signature, identity, a, b, transit = unpack_from("<5I",slot)
    checksum, commit = unpack_from("<II",slot,24)
    assert (signature, identity, commit) == (0x014c4c50,index+1,0x54494d43)
    assert (a,b,transit) == (index*1000,index*1000+420,420)
    assert slot[20:23] == bytes([1,7,1])
    assert crc32(slot[:24]) == checksum
assert image[960:] == b"\xff"*3136
print("Independent CRC32 and little-endian decoder: 30 exact records, 98 erased slots")
