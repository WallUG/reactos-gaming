#!/usr/bin/env python3
"""check.py <image> [offset]: look for damage in a FAT32 partition, read only.

Prints the clusters that belong to two files, the files whose cluster chain is
shorter or longer than their size, and whether both copies of the FAT match.
The offset of the partition is 1 MiB unless told otherwise. Exits with 1 if
there is something wrong. fsck.fat -n on a copy says the same in more detail.
"""
import struct
import sys


def main():
    image = open(sys.argv[1], "rb")
    base = int(sys.argv[2], 0) if len(sys.argv) > 2 else 1 << 20

    def read(offset, size):
        image.seek(base + offset)
        return image.read(size)

    boot = read(0, 512)
    sector, per_cluster, reserved, copies = struct.unpack_from("<HBHB", boot, 11)
    fat_size = struct.unpack_from("<I", boot, 36)[0] * sector
    root = struct.unpack_from("<I", boot, 44)[0]
    if boot[82:87] != b"FAT32":
        sys.exit("not a FAT32 partition")
    cluster_size = sector * per_cluster
    data = reserved * sector + copies * fat_size
    fats = [read(reserved * sector + i * fat_size, fat_size) for i in range(copies)]
    fat = struct.unpack("<%dI" % (fat_size // 4), fats[0])
    problems = 0
    owners = {}

    if any(copy != fats[0] for copy in fats):
        print("the copies of the FAT are different")
        problems += 1

    def chain(cluster):
        found = []
        while 2 <= cluster < 0x0FFFFFF8 and len(found) <= len(fat):
            found.append(cluster)
            cluster = fat[cluster] & 0x0FFFFFFF
        return found

    files = 0
    pending = [(root, "")]
    while pending:
        cluster, path = pending.pop()
        content = b"".join(read(data + (c - 2) * cluster_size, cluster_size) for c in chain(cluster))
        long_name = ""
        for at in range(0, len(content), 32):
            entry = content[at:at + 32]
            if entry[0] == 0:
                break
            if entry[0] == 0xE5:
                long_name = ""
                continue
            if entry[11] == 0x0F:
                part = (entry[1:11] + entry[14:26] + entry[28:32]).decode("utf-16le", "replace")
                long_name = part.split("\0")[0] + long_name
                continue
            short = entry[:8].decode("latin-1").strip() + "." + entry[8:11].decode("latin-1").strip()
            name, long_name = path + "/" + (long_name or short.rstrip(".")), ""
            if entry[11] & 8 or not short.strip("."):
                continue
            first = struct.unpack_from("<H", entry, 20)[0] << 16 | struct.unpack_from("<H", entry, 26)[0]
            size = struct.unpack_from("<I", entry, 28)[0]
            files += 1
            clusters = chain(first)
            for c in clusters:
                if c in owners:
                    print("%s and %s share cluster %d" % (owners[c], name, c))
                    problems += 1
                    break
                owners[c] = name
            if entry[11] & 16:
                pending.append((first, name))
            elif len(clusters) != -(-size // cluster_size):
                print("%s: %d bytes, %d clusters" % (name, size, len(clusters)))
                problems += 1

    print("%d files, %d problems" % (files, problems))
    return problems != 0


if __name__ == "__main__":
    sys.exit(main())
