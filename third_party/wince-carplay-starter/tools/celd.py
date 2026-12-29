#!/usr/bin/env python3
"""celd: tiny linker + PE writer for Windows CE 6 on MIPS II.

Takes ELF32 little-endian MIPS relocatable objects (from clang, -mno-abicalls -fno-pic -G0) and
writes a CE PE (EXE or DLL). Imports are bound by ORDINAL, the numbers come from ordinals/<dll>.txt
(tab separated: ordinal name). tools/peinfo.py --ordinals makes such a list from any DLL you have.

  celd.py -o out.exe --entry entry a.o b.o
  celd.py -o out.dll --dll --entry DllEntry --export XYZ_Init --export XYZ_Deinit a.o b.o

The layout is the one Microsoft's linker uses for Windows CE:
  .text  (import thunks first), .rdata (consts, import tables, export table), .data (IAT, data, bss),
  .reloc (DLL only). Header 0x400, section align 0x1000, file align 0x200.
"""
import argparse, os, struct, sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
EXPORT_DIR = os.path.join(ROOT, "ordinals")

R_NONE, R_32, R_26, R_HI16, R_LO16, R_PC16, R_GPREL16, R_JALR = 0, 2, 4, 5, 6, 10, 7, 37
SHN_UNDEF, SHN_ABS, SHN_COMMON = 0, 0xFFF1, 0xFFF2


def align(x, a):
    return (x + a - 1) & ~(a - 1)


def cstr(buf, off):
    e = buf.index(b"\0", off)
    return buf[off:e].decode("latin1")


class Obj:
    def __init__(self, path):
        d = open(path, "rb").read()
        if d[:4] != b"\x7fELF" or d[4] != 1 or d[5] != 1:
            raise SystemExit("%s: not ELF32 little endian" % path)
        (e_type, e_machine, _v, _entry, _phoff, shoff, _fl, _eh, _phes, _phn, shes, shnum, shstrndx) = struct.unpack_from("<HHIIIIIHHHHHH", d, 16)
        if e_machine != 8:
            raise SystemExit("%s: not MIPS" % path)
        self.path, self.data = path, d
        secs = []
        for i in range(shnum):
            n, t, f, a, o, sz, lk, inf, al, es = struct.unpack_from("<IIIIIIIIII", d, shoff + i * shes)
            secs.append(dict(i=i, nameoff=n, type=t, flags=f, off=o, size=sz, link=lk, info=inf, align=max(al, 1), entsize=es))
        shs = secs[shstrndx]
        shstr = d[shs["off"]:shs["off"] + shs["size"]]
        for s in secs:
            s["name"] = cstr(shstr, s["nameoff"])
        self.secs = secs
        self.syms = []
        for s in secs:
            if s["type"] == 2:  # SYMTAB
                strs = secs[s["link"]]
                sb = d[strs["off"]:strs["off"] + strs["size"]]
                for k in range(s["size"] // 16):
                    nm, val, sz, info, oth, shndx = struct.unpack_from("<IIIBBH", d, s["off"] + k * 16)
                    self.syms.append(dict(name=cstr(sb, nm), value=val, size=sz, bind=info >> 4, type=info & 15, shndx=shndx))
        self.rels = {}  # target sec index -> [(offset, type, symidx)]
        for s in secs:
            if s["type"] == 9:  # REL
                lst = []
                for k in range(s["size"] // 8):
                    off, info = struct.unpack_from("<II", d, s["off"] + k * 8)
                    lst.append((off, info & 0xFF, info >> 8))
                self.rels.setdefault(s["info"], []).extend(lst)


def klass(s):
    if not (s["flags"] & 2) or s["type"] not in (1, 8):
        return None
    if s["flags"] & 4:
        return "text"
    if s["type"] == 8:
        return "bss"
    if s["flags"] & 1:
        return "data"
    return "rdata"


def load_exports(dll):
    p = os.path.join(EXPORT_DIR, dll.lower() + ".txt")
    out = {}
    if not os.path.exists(p):
        raise SystemExit("no export list for %s (%s)" % (dll, p))
    for line in open(p, encoding="utf-8", errors="replace"):
        if line.startswith("#"):
            continue
        f = line.rstrip("\n").split("\t")
        if len(f) >= 2 and f[0].isdigit():
            out.setdefault(f[1], int(f[0]))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("objs", nargs="+")
    ap.add_argument("-o", required=True)
    ap.add_argument("--entry", required=True)
    ap.add_argument("--dll", action="store_true")
    ap.add_argument("--export", action="append", default=[])
    ap.add_argument("--base", type=lambda x: int(x, 0))
    ap.add_argument("--subsystem", type=int, default=9)
    ap.add_argument("--osver", default="4.0")
    ap.add_argument("--subver", default="6.0")
    ap.add_argument("--import-dll", action="append", default=["coredll.dll"], help="DLLs to search for imports (in order)")
    ap.add_argument("--map", help="write a symbol map")
    ap.add_argument("--resident", action="store_true", help="mark every section 'never paged out' (0x08000000): the loader then reads all of it at once and keeps it, so the stick may be pulled")
    ap.add_argument("--ramrun", action="store_true", help="keep the relocation table of an EXE in memory, so that it can move itself (src/common/ramrun.c)")
    ap.add_argument("--order", help="file with function names: their code goes first, in this order, starting on a cache line (needs -ffunction-sections)")
    a = ap.parse_args()

    objs = [Obj(p) for p in a.objs]
    isdll = a.dll
    relocs = isdll or a.ramrun
    base = a.base if a.base is not None else (0x10000000 if isdll else 0x10000)

    # ---- place input sections into classes
    cls_size = {"text": 0, "rdata": 0, "data": 0, "bss": 0}
    cls_align = {"text": 16, "rdata": 16, "data": 16, "bss": 16}
    placed = {}  # (objidx, secidx) -> (cls, offset)
    if a.order:
        first = {}
        for oi, o in enumerate(objs):
            for s in o.secs:
                if klass(s) == "text" and s["name"].startswith(".text."):
                    first.setdefault(s["name"][6:], (oi, s))
        cls_align["text"] = 32
        for nm in open(a.order).read().split():
            if nm in first:                                       # a name that is gone (inlined meanwhile) does no harm
                oi, s = first.pop(nm)
                off = align(cls_size["text"], s["align"])
                placed[(oi, s["i"])] = ("text", off)
                cls_size["text"] = off + s["size"]
    for oi, o in enumerate(objs):
        for s in o.secs:
            c = klass(s)
            if c is None or (oi, s["i"]) in placed:
                continue
            off = align(cls_size[c], s["align"])
            placed[(oi, s["i"])] = (c, off)
            cls_size[c] = off + s["size"]
            cls_align[c] = max(cls_align[c], s["align"])
    # COMMON symbols -> bss
    common = {}
    for oi, o in enumerate(objs):
        for k, sy in enumerate(o.syms):
            if sy["shndx"] == SHN_COMMON:
                key = sy["name"]
                if key not in common:
                    off = align(cls_size["bss"], max(sy["value"], 4))
                    common[key] = off
                    cls_size["bss"] = off + sy["size"]

    # ---- global symbol table (class-relative)
    gdef = {}
    for oi, o in enumerate(objs):
        for sy in o.syms:
            if sy["bind"] in (1, 2) and sy["shndx"] not in (SHN_UNDEF, SHN_ABS, SHN_COMMON):
                pl = placed.get((oi, sy["shndx"]))
                if pl:
                    if sy["name"] in gdef and sy["bind"] == 1 and gdef[sy["name"]][2] == 1:
                        raise SystemExit("duplicate symbol %s" % sy["name"])
                    gdef[sy["name"]] = (pl[0], pl[1] + sy["value"], sy["bind"])
    for nm, off in common.items():
        gdef[nm] = ("bss", off, 1)

    # ---- imports
    libs = [(d, load_exports(d)) for d in a.import_dll]
    imports = []  # list of (dll, name, ordinal)
    imp_index = {}
    for oi, o in enumerate(objs):
        for sy in o.syms:
            if sy["shndx"] == SHN_UNDEF and sy["name"] and sy["name"] not in gdef and sy["name"] not in imp_index:
                if sy["name"].startswith(".") or sy["name"] in ("__image_start", "__image_end", "__reloc_table"):
                    continue
                for dll, ex in libs:
                    if sy["name"] in ex:
                        imp_index[sy["name"]] = len(imports)
                        imports.append((dll, sy["name"], ex[sy["name"]]))
                        break
    if a.entry not in gdef:
        raise SystemExit("entry symbol %s not defined" % a.entry)
    exports = sorted(a.export)
    for e in exports:
        if e not in gdef:
            raise SystemExit("export %s not defined" % e)

    # ---- sizes and VAs
    THUNK = 16
    text_prefix = align(len(imports) * THUNK, 32)
    text_size = text_prefix + cls_size["text"]
    text_va = 0x1000
    rdata_va = align(text_va + text_size, 0x1000)

    # import directory pieces (in rdata, after the rdata blob)
    by_dll = {}
    for idx, (dll, nm, ordn) in enumerate(imports):
        by_dll.setdefault(dll, []).append(idx)
    dll_order = list(by_dll.keys())
    rd_blob = align(cls_size["rdata"], 4)
    idt_off = rd_blob
    idt_size = 20 * (len(dll_order) + 1) if imports else 0
    ilt_off = idt_off + idt_size
    ilt_entries = sum(len(by_dll[d]) + 1 for d in dll_order)
    ilt_size = 4 * ilt_entries
    dname_off = ilt_off + ilt_size
    dnames = {}
    cur = dname_off
    for d in dll_order:
        dnames[d] = cur
        cur += len(d) + 1
    cur = align(cur, 4)
    exp_off = cur
    exp_size = 0
    exp_name_off = {}
    if isdll and exports:
        exp_size = 40 + 4 * len(exports) * 3
        cur = exp_off + exp_size
        dllname = os.path.basename(a.o).encode()
        exp_dllname_off = cur
        cur += len(dllname) + 1
        for e in exports:
            exp_name_off[e] = cur
            cur += len(e) + 1
        exp_total = cur - exp_off
    else:
        exp_total = 0
    rdata_size = align(cur, 4)
    data_va = align(rdata_va + rdata_size, 0x1000)
    iat_size = 4 * ilt_entries
    data_blob_off = align(iat_size, 16)
    data_size = data_blob_off + cls_size["data"]
    bss_off = align(data_size, 16)
    data_vsize = bss_off + cls_size["bss"]
    # where the image starts and ends in memory (without the relocation table), for programs that need to know
    linker_syms = {"__image_start": base + text_va, "__image_end": base + align(data_va + data_vsize, 0x1000)}
    linker_syms["__reloc_table"] = linker_syms["__image_end"]

    def cls_va(c, off):
        if c == "text":
            return base + text_va + text_prefix + off
        if c == "rdata":
            return base + rdata_va + off
        if c == "data":
            return base + data_va + data_blob_off + off
        if c == "bss":
            return base + data_va + bss_off + off
        raise AssertionError

    # IAT slot index for each import
    iat_slot = {}
    k = 0
    for d in dll_order:
        for idx in by_dll[d]:
            iat_slot[idx] = k
            k += 1
        k += 1  # terminator
    thunk_va = {imports[i][1]: base + text_va + i * THUNK for i in range(len(imports))}
    iat_va = lambda idx: base + data_va + 4 * iat_slot[idx]

    # ---- build section images
    text = bytearray(text_size)
    rdata = bytearray(rdata_size)
    data = bytearray(data_size)
    images = {"text": (text, text_prefix), "rdata": (rdata, 0), "data": (data, data_blob_off)}
    for (oi, si), (c, off) in placed.items():
        s = objs[oi].secs[si]
        if c in images and s["type"] == 1:
            img, pre = images[c]
            img[pre + off:pre + off + s["size"]] = objs[oi].data[s["off"]:s["off"] + s["size"]]

    breloc = []  # (rva, type, param)

    def sym_addr(oi, symidx):
        sy = objs[oi].syms[symidx]
        if sy["shndx"] == SHN_UNDEF:
            nm = sy["name"]
            if nm in gdef:
                c, off, _ = gdef[nm]
                return cls_va(c, off)
            if nm in thunk_va:
                return thunk_va[nm]
            if nm in linker_syms:
                return linker_syms[nm]
            if sy["bind"] == 2:
                return 0
            raise SystemExit("undefined symbol: %s (referenced from %s)" % (nm, objs[oi].path))
        if sy["shndx"] == SHN_ABS:
            return sy["value"]
        if sy["shndx"] == SHN_COMMON:
            return cls_va("bss", common[sy["name"]])
        pl = placed.get((oi, sy["shndx"]))
        if pl is None:
            raise SystemExit("symbol %s in discarded section (%s)" % (sy["name"], objs[oi].path))
        return cls_va(pl[0], pl[1] + sy["value"])

    def place_info(c, off):
        img, pre = images[c]
        return img, pre + off

    def u32at(img, o):
        return struct.unpack_from("<I", img, o)[0]

    def put32(img, o, v):
        struct.pack_into("<I", img, o, v & 0xFFFFFFFF)

    # ---- thunks
    for i, (dll, nm, ordn) in enumerate(imports):
        va_slot = iat_va(i)
        hi = ((va_slot + 0x8000) >> 16) & 0xFFFF
        lo = va_slot & 0xFFFF
        t = i * THUNK
        struct.pack_into("<IIII", text, t, 0x3C190000 | hi, 0x8F390000 | lo, 0x03200008, 0)
        if relocs:
            rva = text_va + t
            breloc.append((rva, 4, lo))
            breloc.append((rva + 4, 2, 0))

    # ---- apply relocations
    for oi, o in enumerate(objs):
        for si, rl in o.rels.items():
            pl = placed.get((oi, si))
            if pl is None:
                continue
            c, off = pl
            img, base_off = place_info(c, off)
            pending_hi = []  # (img offset, symidx, rva)
            for (roff, rtype, symidx) in rl:
                p = base_off + roff
                P = cls_va(c, off + roff)
                rva = P - base
                S = sym_addr(oi, symidx)
                w = u32at(img, p)
                if rtype in (R_NONE, R_JALR):
                    continue
                elif rtype == R_32:
                    put32(img, p, w + S)
                    if relocs:
                        breloc.append((rva, 3, 0))
                elif rtype == R_26:
                    A = (w & 0x03FFFFFF) << 2
                    full = (A + S) & 0xFFFFFFFF   # S is the final absolute address; A is the in-object offset (top bits are 0)
                    if (full & 0xF0000000) != ((P + 4) & 0xF0000000):
                        raise SystemExit("jal/j out of 256MB region at %#x -> %#x" % (P, full))
                    put32(img, p, (w & 0xFC000000) | ((full >> 2) & 0x03FFFFFF))
                    if relocs:
                        breloc.append((rva, 5, 0))
                elif rtype == R_HI16:
                    pending_hi.append((p, w, S, rva, symidx))
                elif rtype == R_LO16:
                    alo = w & 0xFFFF
                    alo_s = alo - 0x10000 if alo & 0x8000 else alo
                    V = (S + alo_s) & 0xFFFFFFFF
                    still = []
                    for (hp, hw, hS, hrva, hsym) in pending_hi:
                        if hsym != symidx:
                            still.append((hp, hw, hS, hrva, hsym))
                            continue
                        ahl = ((hw & 0xFFFF) << 16) + alo_s
                        Vh = (hS + ahl) & 0xFFFFFFFF
                        hi = ((Vh + 0x8000) >> 16) & 0xFFFF
                        put32(img, hp, (hw & 0xFFFF0000) | hi)
                        if relocs:
                            breloc.append((hrva, 4, Vh & 0xFFFF))
                    pending_hi = still
                    put32(img, p, (w & 0xFFFF0000) | (V & 0xFFFF))
                    if relocs:
                        breloc.append((rva, 2, 0))
                elif rtype == R_PC16:
                    imm = w & 0xFFFF
                    A = (imm - 0x10000 if imm & 0x8000 else imm) << 2
                    off16 = (A + S - P) >> 2
                    if not -0x8000 <= off16 < 0x8000:
                        raise SystemExit("branch out of range at %#x" % P)
                    put32(img, p, (w & 0xFFFF0000) | (off16 & 0xFFFF))
                else:
                    raise SystemExit("unsupported relocation type %d in %s (%s)" % (rtype, o.path, o.secs[si]["name"]))
            if pending_hi:
                raise SystemExit("HI16 without LO16 in %s" % o.path)

    # ---- import tables
    iat = bytearray(iat_size)
    if imports:
        k = 0
        for di, d in enumerate(dll_order):
            start_k = k
            ilt_start = ilt_off + 4 * k
            for idx in by_dll[d]:
                v = 0x80000000 | imports[idx][2]
                struct.pack_into("<I", rdata, ilt_off + 4 * k, v)
                struct.pack_into("<I", iat, 4 * k, v)
                k += 1
            k += 1
            struct.pack_into("<IIIII", rdata, idt_off + 20 * di, rdata_va + ilt_start, 0, 0, rdata_va + dnames[d], data_va + 4 * start_k)
            disp = {"coredll.dll": "COREDLL.dll"}.get(d.lower(), d)
            rdata[dnames[d]:dnames[d] + len(disp) + 1] = disp.encode() + b"\0"
    data[0:iat_size] = iat

    # ---- export table
    if isdll and exports:
        eo = exp_off
        nfun = len(exports)
        struct.pack_into("<IIHHIIIIIII", rdata, eo, 0, 0, 0, 0, rdata_va + exp_dllname_off, 1, nfun, nfun,
                         rdata_va + eo + 40, rdata_va + eo + 40 + 4 * nfun, rdata_va + eo + 40 + 8 * nfun)
        rdata[exp_dllname_off:exp_dllname_off + len(dllname) + 1] = dllname + b"\0"
        for i, e in enumerate(exports):
            c, off, _ = gdef[e]
            struct.pack_into("<I", rdata, eo + 40 + 4 * i, cls_va(c, off) - base)
            struct.pack_into("<I", rdata, eo + 40 + 4 * nfun + 4 * i, rdata_va + exp_name_off[e])
            struct.pack_into("<H", rdata, eo + 40 + 8 * nfun + 2 * i, i)
            rdata[exp_name_off[e]:exp_name_off[e] + len(e) + 1] = e.encode() + b"\0"

    # ---- base relocations (DLL, or an EXE that moves itself)
    reloc = bytearray()
    if relocs:
        by_page = {}
        for rva, t, param in breloc:
            by_page.setdefault(rva & ~0xFFF, []).append((rva & 0xFFF, t, param))
        for page in sorted(by_page):
            ents = []
            for off, t, param in sorted(by_page[page]):
                ents.append((t << 12) | off)
                if t == 4:
                    ents.append(param & 0xFFFF)
            if len(ents) % 2:
                ents.append(0)
            reloc += struct.pack("<II", page, 8 + 2 * len(ents)) + struct.pack("<%dH" % len(ents), *ents)

    # ---- assemble PE
    sections = []  # name, va, vsize, data, flags
    sections.append((b".text", text_va, text_size, bytes(text), 0x60000020))
    sections.append((b".rdata", rdata_va, rdata_size, bytes(rdata), 0x40000040))
    sections.append((b".data", data_va, data_vsize, bytes(data), 0xC0000040))
    reloc_va = align(data_va + data_vsize, 0x1000)
    if isdll and reloc:
        sections.append((b".reloc", reloc_va, len(reloc), bytes(reloc), 0x42000040))
    elif a.ramrun:                                        # an empty page entry ends the table. Not marked discardable: the program reads it
        reloc += bytes(8)
        sections.append((b".selfrel", reloc_va, len(reloc), bytes(reloc), 0x40000040))
    HDR = 0x400
    raw_off = HDR
    sec_hdrs = b""
    body = b""
    size_code = size_idata = 0
    for name, va, vs, dat, fl in sections:
        rs = align(len(dat), 0x200)
        fl |= 0x08000000 if a.resident else 0
        sec_hdrs += struct.pack("<8sIIIIIIHHI", name, vs, va, rs, raw_off + len(body), 0, 0, 0, 0, fl)
        body += dat.ljust(rs, b"\0")
        if fl & 0x20:
            size_code += rs
        else:
            size_idata += rs
    last = sections[-1]
    size_image = align(last[1] + last[2], 0x1000)
    dd = [(0, 0)] * 16
    if imports:
        dd[1] = (rdata_va + idt_off, idt_size)
        dd[12] = (data_va, iat_size)
    if isdll and exports:
        dd[0] = (rdata_va + exp_off, exp_total)
    if isdll and reloc:
        dd[5] = (reloc_va, len(reloc))
    entry_c, entry_off, _ = gdef[a.entry]
    entry_rva = cls_va(entry_c, entry_off) - base
    osv = [int(x) for x in a.osver.split(".")]
    ssv = [int(x) for x in a.subver.split(".")]
    chars = 0x2102 if isdll else 0x0103
    coff = struct.pack("<HHIIIHH", 0x0166, len(sections), 0x4BC82F4F, 0, 0, 0xE0, chars)
    opt = struct.pack("<HBBIII", 0x10B, 8, 0, size_code, size_idata, 0)
    opt += struct.pack("<IIII", entry_rva, text_va, rdata_va, base)
    opt += struct.pack("<II", 0x1000, 0x200)
    opt += struct.pack("<HHHHHH", osv[0], osv[1], 0, 0, ssv[0], ssv[1])
    opt += struct.pack("<IIII", 0, size_image, HDR, 0)
    opt += struct.pack("<HH", a.subsystem, 0)
    opt += struct.pack("<IIII", 0x10000, 0x1000, 0x100000, 0x1000)
    opt += struct.pack("<II", 0, 16)
    for rva, sz in dd:
        opt += struct.pack("<II", rva, sz)
    assert len(opt) == 0xE0, len(opt)
    dos = bytearray(0x80)
    dos[0:2] = b"MZ"
    struct.pack_into("<HHHHHHHHHHHHH", dos, 2, 0x90, 3, 0, 4, 0, 0xFFFF, 0, 0xB8, 0, 0, 0, 0x40, 0)
    struct.pack_into("<I", dos, 0x3C, 0x80)
    dos[0x40:0x40 + 14] = bytes.fromhex("0e1fba0e00b409cd21b8014ccd21")
    dos[0x4E:0x4E + 39] = b"This program cannot be run in DOS mode."[:39]
    hdr = bytes(dos) + b"PE\0\0" + coff + opt + sec_hdrs
    hdr = hdr.ljust(HDR, b"\0")
    open(a.o, "wb").write(hdr + body)
    if a.map:
        with open(a.map, "w") as f:
            for nm, (c, off, _) in sorted(gdef.items(), key=lambda kv: cls_va(kv[1][0], kv[1][1])):
                f.write("%08x %s\n" % (cls_va(c, off), nm))
            for nm, va in thunk_va.items():
                f.write("%08x import:%s\n" % (va, nm))
            for oi, o in enumerate(objs):                         # functions that are not visible outside their file, for the profiling tools
                for sy in o.syms:
                    pl = placed.get((oi, sy["shndx"]))
                    if sy["type"] == 2 and sy["bind"] == 0 and pl:
                        f.write("%08x %s\n" % (cls_va(pl[0], pl[1] + sy["value"]), sy["name"]))
    print("%s: %d bytes, %d sections, %d imports, entry rva %#x, base %#x%s" % (
        a.o, len(hdr) + len(body), len(sections), len(imports), entry_rva, base, ", %d base relocs" % len(breloc) if relocs else ""))


if __name__ == "__main__":
    main()
