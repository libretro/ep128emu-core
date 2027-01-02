#!/usr/bin/env python3
"""Build a Windows version header and verify the actual linked VERSIONINFO."""
import argparse
import re
import struct
from pathlib import Path


def base_version(identity):
    text = identity.read_text(encoding="utf-8")
    versions = re.findall(r'^#define EP128EMU_BASE_VERSION "((?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2})"$',
                          text, re.MULTILINE)
    if len(versions) != 1 or max(map(int, versions[0].split("."))) > 65535:
        raise ValueError(f"{identity}: expected one valid X.Y.Z base version")
    return versions[0]


def generate(identity, output):
    version = base_version(identity)
    number = ", ".join(version.split(".") + ["0"])
    output.write_text(f'#define EP128EMU_WIN_VERSION_NUM {number}\n'
                      f'#define EP128EMU_WIN_VERSION_TEXT "{version}"\n', encoding="ascii")


def require(ok, detail):
    if not ok:
        raise ValueError(detail)


def pe_version(exe, target):
    """Read RT_VERSION from the PE resource directory (no host DLL needed)."""
    u16 = lambda off: struct.unpack_from("<H", exe, off)[0]
    u32 = lambda off: struct.unpack_from("<I", exe, off)[0]
    require(exe[:2] == b"MZ", "MISSING_MZ")
    pe = u32(60)
    require(exe[pe:pe+4] == b"PE\0\0", "MISSING_PE_HEADER")
    expected = {"win32": (0x14C, 0x10B, 96), "win64": (0x8664, 0x20B, 112)}
    machine, magic, dd = expected[target]
    opt = pe + 24
    opts = u16(pe + 20)
    nsects = u16(pe + 6)
    require(u16(pe + 4) == machine and u16(opt) == magic, "PE_ARCH_MISMATCH")
    require(opts >= dd + 24 and u32(opt + dd - 4) >= 3, "NO_RESOURCE_DIRECTORY")
    section_table = opt + opts
    require(0 < nsects <= 96 and section_table + 40*nsects <= len(exe), "PE_SECTION_TABLE")
    sections = [struct.unpack_from("<4I", exe, section_table + 40*i + 8) for i in range(nsects)]

    def read_rva(rva, size):
        for _, va, raw_size, raw_at in sections:
            if va <= rva and rva - va + size <= raw_size:
                off = raw_at + rva - va
                require(off + size <= len(exe), "PE_TRUNCATED_RESOURCE")
                return exe[off:off+size]
        raise ValueError("UNMAPPED_VERSION_RESOURCE")

    directory_rva, directory_size = struct.unpack_from("<2I", exe, opt + dd + 16)
    require(0 < directory_rva and 16 <= directory_size <= len(exe), "NO_RESOURCE_DIRECTORY")
    resource = read_rva(directory_rva, directory_size)

    def entries(at):
        require(at + 16 <= len(resource), "RESOURCE_DIRECTORY_TRUNCATED")
        named, numeric = struct.unpack_from("<HH", resource, at + 12)
        require(at + 16 + 8*(named + numeric) <= len(resource), "RESOURCE_ENTRIES_TRUNCATED")
        return [struct.unpack_from("<II", resource, at + 16 + 8*i) for i in range(named + numeric)]

    rt = [offset for name, offset in entries(0) if name == 16]
    require(len(rt) == 1 and rt[0] & 0x80000000, "MISSING_RT_VERSION")
    ids = entries(rt[0] & 0x7FFFFFFF)
    require(len(ids) == 1 and ids[0][1] & 0x80000000, "UNEXPECTED_VERSION_RESOURCE_ID")
    languages = entries(ids[0][1] & 0x7FFFFFFF)
    require(languages and all(at + 16 <= len(resource) for _, at in languages), "VERSION_LANGUAGE_ENTRY")
    return [_info(read_rva(*struct.unpack_from("<2I", resource, at))) for _, at in languages]


def _info(data):
    align = lambda n: (n + 3) & ~3

    def block(start, limit):
        require(start + 6 <= limit, "VERSION_BLOCK_TRUNCATED")
        length, count, kind = struct.unpack_from("<HHH", data, start)
        end = start + length
        require(8 <= length and end <= limit and kind in (0, 1), "VERSION_BLOCK_RANGE")
        p = start + 6
        while p + 2 <= end and data[p:p+2] != b"\0\0":
            p += 2
        require(p + 2 <= end, "VERSION_KEY_NOT_TERMINATED")
        key = data[start+6:p].decode("utf-16le")
        value_start = align(p + 2)
        value_end = value_start + (count * 2 if kind == 1 else count)
        require(not count or value_end <= end, "VERSION_VALUE_TRUNCATED")
        return key, data[value_start:value_end], align(value_end), end

    def children(start, end):
        while start + 6 <= end:
            child = block(start, end)
            yield child
            start = align(child[3])

    key, fixed, start, end = block(0, len(data))
    require(key == "VS_VERSION_INFO" and len(fixed) == 52, "BAD_VS_FIXEDFILEINFO")
    sig, _, fms, fls, pms, pls = struct.unpack_from("<6I", fixed)
    require(sig == 0xFEEF04BD, "BAD_VS_FIXEDFILEINFO_SIGNATURE")
    parts = lambda ms, ls: (ms >> 16, ms & 65535, ls >> 16, ls & 65535)
    strings = []
    for name, _, at, stop in children(start, end):
        if name != "StringFileInfo":
            continue
        for _, _, begin, limit in children(at, stop):
            fields = {}
            for field, raw, _, _ in children(begin, limit):
                if field in ("FileVersion", "ProductVersion"):
                    require(field not in fields, "DUPLICATE_VERSION_STRING")
                    fields[field] = raw.decode("utf-16le").rstrip("\0")
            strings.append(fields)
    require(strings, "MISSING_STRINGFILEINFO")
    return parts(fms, fls), parts(pms, pls), strings


def check_version(exe, target, version):
    expected = tuple(map(int, version.split("."))) + (0,)
    strings = {"FileVersion": version, "ProductVersion": version}
    for file, product, tables in pe_version(exe, target):
        require(file == product == expected and all(table == strings for table in tables),
                f"{target} VERSION_MISMATCH: expected {expected} and {strings}, got {file}, {product}, {tables}")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("identity", type=Path)
    commands = cli.add_subparsers(dest="command", required=True)
    commands.add_parser("generate").add_argument("header", type=Path)
    parser = commands.add_parser("check")
    parser.add_argument("target", choices=("win32", "win64"))
    parser.add_argument("exe", type=Path, nargs="+")
    args = cli.parse_args()
    if args.command == "generate":
        generate(args.identity, args.header)
    else:
        version = base_version(args.identity)
        for binary in args.exe:
            check_version(binary.read_bytes(), args.target, version)
            print(f"PE_VERSION_PASS {args.target} {binary.name} {version}.0 strings={version}")
