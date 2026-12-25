"""Checks a packed program against the PS5's loading rules. Stops the build if one is broken."""
import struct
import sys

data = open(sys.argv[1], "rb").read()
start, = struct.unpack_from("<Q", data, 32)
count, = struct.unpack_from("<H", data, 56)
heads = [struct.unpack_from("<IIQQQQQQ", data, start + i * 56) for i in range(count)]
loads = [h for h in heads if h[0] == 1]
problems = []
for kind, flags, offset, address, _, stored, memory, align in heads:
    if offset + stored > len(data):
        problems.append(f"part {kind:#x} runs past the end of the file")
    if kind == 1 and offset % 0x4000 != address % 0x4000:
        problems.append(f"part at {address:#x} is at {offset:#x} in the file, which doesn't line up")
    if stored > memory and kind != 0x6FFFFF00 and memory:
        problems.append(f"part {kind:#x} stores more than it uses")


def at(address, size):
    for h in loads:
        if h[3] <= address and address + size <= h[3] + h[5]:
            return h[2] + address - h[3]
    return None


for kind, flags, offset, address, _, stored, *_ in heads:
    if kind in (2, 0x61000001) and at(address, stored) != offset:
        problems.append(f"part {kind:#x} isn't where its address says")
dynamic = next(h for h in heads if h[0] == 2)
tags = {}
for i in range(dynamic[5] // 16):
    tag, value = struct.unpack_from("<QQ", data, dynamic[2] + i * 16)
    tags[tag] = value
checked = 0
for i in range(tags[8] // 24):
    where, info, _ = struct.unpack_from("<QQq", data, at(tags[7], tags[8]) + i * 24)
    checked += 1
    if at(where, 8) is None:
        problems.append(f"fix-up {i} points outside the stored data")
        break
if at(tags[0x19], tags[0x1B]) is None:
    problems.append("the start-up list is missing")
for p in problems:
    print("PROBLEM:", p)
print(f"Checked {count} parts and {checked} fix-ups:", "bad" if problems else "all line up")
sys.exit(bool(problems))
