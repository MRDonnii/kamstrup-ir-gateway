#!/usr/bin/env python3
"""Read the WiFi station SSID/password stored by ESP-IDF (namespace nvs.net80211)
from a full ESP32 flash dump. Prints only the SSID and the password LENGTH;
with --secrets FILE it writes the password into wifi_password in that secrets.yaml.

Usage: nvs_wifi.py flash.bin [--secrets secrets.yaml] [--list]
"""
import struct
import sys

ENTRY = 32
PAGE = 4096


def partitions(img):
    table = img[0x8000:0x9000]
    out = []
    for i in range(0, len(table), 32):
        e = table[i:i + 32]
        if e[:2] != b"\xaa\x50":
            continue
        typ, sub, off, size = e[2], e[3], *struct.unpack("<II", e[4:12])
        name = e[12:28].split(b"\0")[0].decode(errors="replace")
        out.append((name, typ, sub, off, size))
    return out


def nvs_entries(part):
    """Yield (ns_index, type, key, data_bytes_including_span) for written entries."""
    for p in range(0, len(part), PAGE):
        page = part[p:p + PAGE]
        state = struct.unpack("<I", page[0:4])[0]
        if state in (0xFFFFFFFF,):
            continue
        bitmap = page[32:64]
        i = 0
        while i < 126:
            bits = (bitmap[i // 4] >> ((i % 4) * 2)) & 3
            if bits != 2:  # 2 = written
                i += 1
                continue
            off = 64 + i * ENTRY
            e = page[off:off + ENTRY]
            ns, typ, span = e[0], e[1], max(e[2], 1)
            key = e[8:24].split(b"\0")[0].decode(errors="replace")
            data = page[off + 24:off + 32 + (span - 1) * ENTRY]
            yield ns, typ, key, data
            i += span


def main():
    args = sys.argv[1:]
    img = open(args[0], "rb").read()
    nvs = [p for p in partitions(img) if p[1] == 1 and p[2] == 2]
    if not nvs:
        sys.exit("no nvs partition found")
    name, _, _, off, size = nvs[0]
    part = img[off:off + size]
    namespaces = {}
    entries = list(nvs_entries(part))
    for ns, typ, key, data in entries:
        if ns == 0 and typ == 0x01:
            namespaces[data[0]] = key
    if "--list" in args:
        for ns, typ, key, data in entries:
            if ns:
                print(f"{namespaces.get(ns, ns)}:{key} type=0x{typ:02x}")
        return
    wifi_ns = [k for k, v in namespaces.items() if v == "nvs.net80211"]
    ssid = pswd = None
    for ns, typ, key, data in entries:
        if ns not in wifi_ns or typ not in (0x41, 0x42):
            continue
        ln = struct.unpack("<H", data[0:2])[0]
        blob = data[8:8 + ln]
        if key == "sta.ssid":
            n = struct.unpack("<I", blob[0:4])[0]
            ssid = blob[4:4 + n].decode(errors="replace")
        elif key == "sta.pswd":
            pswd = blob.split(b"\0")[0].decode(errors="replace")
    print(f"SSID: {ssid}")
    print(f"Password: {'found, ' + str(len(pswd)) + ' characters' if pswd else 'not found'}")
    if "--secrets" in args and pswd:
        path = args[args.index("--secrets") + 1]
        lines = open(path).read().splitlines()
        esc = pswd.replace("\\", "\\\\").replace('"', '\\"')
        lines = [f'wifi_password: "{esc}"' if l.startswith("wifi_password:") else l for l in lines]
        if ssid:
            s = ssid.replace('"', '\\"')
            lines = [f'wifi_ssid: "{s}"' if l.startswith("wifi_ssid:") else l for l in lines]
        open(path, "w").write("\n".join(lines) + "\n")
        print(f"written to {path}")


if __name__ == "__main__":
    main()
