#!/usr/bin/env python3
"""Extract build-time 01.003.001 tables and FSR4 network weights/SPIR-V from an official
GPL-3.0 ps5-vicefx-1.1.2.elf release into local gitignored headers:

  native/one/game_build_0103.h
  native/one/game_patches_0103.h
  native/one/game_vipatch_0103.h
  native/m3b3/fsr4/fsr4_f4_data.h

Usage:
  python3 native/tools/extract_vicefx_assets.py <path/to/ps5-vicefx-1.1.2.elf> [--spv-dir <dir>] [--repo <root>]

When --spv-dir is provided (containing compiled f4_exp.spv, f4_rcas.spv, f4_hist.spv,
f4_grain.spv, f4_hal.spv, f4_pass.spv, f4_dofa.spv, f4_dofp.spv, f4_dofg.spv, f4_dofz.spv),
those SPIR-V binaries are embedded directly into fsr4_f4_data.h. Otherwise, empty stubs are
only allowed when --no-toy-spv is passed (for offline verification).
"""
import argparse
import hashlib
import os
import struct
import sys

EXPECTED_SHA256 = "cf5eff9bae0304ed0cdcc5754f220e74360007a3027e7c26048a41e4bbafe461"
F4K_NAMES = ("F4K_SSBO", "F4K_UBO", "F4K_SIMG", "F4K_TEX", "F4K_SAMP")
F4R_NAMES = (
    "F4R_HIST", "F4R_VEL", "F4R_DEPTH", "F4R_COLOR", "F4R_RECUR", "F4R_EXP",
    "F4R_REPROJ", "F4R_SCRATCH", "F4R_UBO", "F4R_SAMP", "F4R_OUT",
    "F4R_FILM", "F4R_GRAIN", "F4R_HAL", "F4R_HALP", "F4R_METER", "F4R_LENS",
    "F4R_DOFK", "F4R_DOFS", "F4R_UBO2", "F4R_DOFM",
)
TOY_SPVS = ("exp", "rcas", "hist", "grain", "hal", "pass", "dofa", "dofp", "dofg", "dofz")


def die(msg):
    sys.exit("extract_vicefx_assets: " + msg)


def c_hex_bytes(b):
    return ", ".join("0x%02x" % x for x in b)


def c_u32_array(name, words):
    out = [f"static const uint32_t {name}[{len(words)}] = {{"]
    for i in range(0, len(words), 12):
        out.append("    " + ", ".join("0x%08xu" % x for x in words[i:i + 12]) + ",")
    out.append("};")
    return "\n".join(out)


def c_u8_array(name, data):
    out = [f"alignas(16) static const uint8_t {name}[{len(data)}] = {{"]
    for i in range(0, len(data), 24):
        out.append("    " + ",".join("%d" % x for x in data[i:i + 24]) + ",")
    out.append("};")
    return "\n".join(out)


def read_spv_words(path):
    raw = open(path, "rb").read()
    if len(raw) % 4 or raw[:4] != b"\x03\x02\x23\x07":
        die(f"invalid SPIR-V file: {path}")
    return list(struct.unpack("<%dI" % (len(raw) // 4), raw))


class SectionElf:
    def __init__(self, data):
        self.d = data
        e_shoff, = struct.unpack_from("<Q", data, 40)
        e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 58)
        self.secs = [
            struct.unpack_from("<IIQQQQIIQQ", data, e_shoff + i * e_shentsize)
            for i in range(e_shnum)
        ]
        self.syms = {}
        for s in self.secs:
            if s[1] == 2:  # SHT_SYMTAB
                st_s = self.secs[s[6]]
                strtab = data[st_s[4]:st_s[4] + st_s[5]]
                for i in range(s[5] // 24):
                    st_name, st_info, st_other, st_shndx, st_value, st_size = struct.unpack_from(
                        "<IBBHQQ", data, s[4] + i * 24
                    )
                    end = strtab.find(b"\0", st_name)
                    nm = strtab[st_name:end].decode("utf-8", "replace")
                    if nm and nm not in self.syms:
                        self.syms[nm] = (st_value, st_size, st_shndx)
        self.relocs = {}
        for s in self.secs:
            if s[1] == 4:  # SHT_RELA
                for i in range(s[5] // 24):
                    r_off, r_info, r_add = struct.unpack_from("<QQq", data, s[4] + i * 24)
                    if (r_info & 0xFFFFFFFF) == 8:  # R_X86_64_RELATIVE
                        self.relocs[r_off] = r_add

    def va_to_off(self, va):
        for s in self.secs:
            if s[1] not in (0, 8) and s[3] <= va < s[3] + s[5]:
                return s[4] + (va - s[3])
        return None

    def read_va(self, va, n):
        o = self.va_to_off(va)
        if o is None or o + n > len(self.d):
            die(f"cannot read {n} bytes at VA {va:#x}")
        return self.d[o:o + n]

    def str_va(self, va):
        o = self.va_to_off(va)
        if o is None:
            die(f"cannot read string at VA {va:#x}")
        e = self.d.find(b"\0", o)
        return self.d[o:e].decode("utf-8", "replace")


class ModuleElf:
    def __init__(self, data):
        self.d = data
        phoff, = struct.unpack_from("<Q", data, 0x20)
        phentsize, phnum = struct.unpack_from("<HH", data, 0x36)
        self.loads = []
        dyn = None
        for i in range(phnum):
            p = struct.unpack_from("<IIQQQQQQ", data, phoff + i * phentsize)
            if p[0] == 1:
                self.loads.append(p)
            elif p[0] == 2:
                dyn = p
        if not dyn:
            die("embedded vk.bin has no PT_DYNAMIC")
        rela_va = rela_sz = 0
        o = dyn[2]
        while o < dyn[2] + dyn[5]:
            tag, val = struct.unpack_from("<qQ", data, o)
            o += 16
            if tag == 0:
                break
            if tag == 7:
                rela_va = val
            elif tag == 8:
                rela_sz = val
        rela_off = self.va_to_off(rela_va)
        if rela_off is None:
            die("cannot map vk.bin DT_RELA")
        self.relocs = {}
        for i in range(rela_sz // 24):
            r_off, r_info, r_add = struct.unpack_from("<QQq", data, rela_off + i * 24)
            if (r_info & 0xFFFFFFFF) == 8:
                self.relocs[r_off] = r_add

    def va_to_off(self, va):
        for p in self.loads:
            if p[3] <= va < p[3] + p[5]:
                return p[2] + (va - p[3])
        return None

    def off_to_va(self, off):
        for p in self.loads:
            if p[2] <= off < p[2] + p[5]:
                return p[3] + (off - p[2])
        return None

    def read_va(self, va, n):
        o = self.va_to_off(va)
        if o is None or o + n > len(self.d):
            die(f"vk.bin: cannot read {n} bytes at VA {va:#x}")
        return self.d[o:o + n]

    def str_va(self, va):
        o = self.va_to_off(va)
        if o is None:
            return None
        e = self.d.find(b"\0", o)
        return self.d[o:e].decode("utf-8", "replace")


def find_embedded_payload(raw):
    # Locate the inner ps5-fg ELF inside ps5-vicefx-1.1.2.elf (has .symtab + GB_0103_MAP)
    pos = 4
    while True:
        idx = raw.find(b"\x7fELF", pos)
        if idx < 0:
            break
        if idx + 64 <= len(raw) and raw[idx + 4] == 2 and raw[idx + 5] == 1:
            e_type, e_mach = struct.unpack_from("<HH", raw, idx + 16)
            e_shoff, = struct.unpack_from("<Q", raw, idx + 40)
            e_shnum, = struct.unpack_from("<H", raw, idx + 60)
            if e_type == 3 and e_mach == 0x3E and e_shoff > 0 and e_shnum > 5:
                return raw[idx:]
        pos = idx + 4
    die("could not find embedded inner payload ELF")


def find_gb_0103_param(vk_raw):
    # Look for gb_in_game pattern: cmp dword [0x400000+0xa3ed980+8], "ORBI" followed by cmp [0x400000+PARAM+8], "ORBI"
    pat_0102 = struct.pack("<I", 0x400000 + 0xA3ED980 + 8) + b"ORBI"
    idx = vk_raw.find(pat_0102)
    if idx < 0:
        die("could not find GB_PARAM_0102 check in vk.bin")
    nxt = vk_raw.find(b"ORBI", idx + len(pat_0102), idx + 64)
    if nxt < 0:
        die("could not find GB_0103_PARAM check next to GB_PARAM_0102")
    abs_addr, = struct.unpack_from("<I", vk_raw, nxt - 4)
    param = abs_addr - 0x400000 - 8
    if not (0x8000000 <= param <= 0x10000000):
        die(f"unexpected GB_0103_PARAM {param:#x}")
    return param


def extract_gb_0103_marks(vk_raw):
    # Locate WLS_MARKS[0] (01.002.001 unwind-table mark bytes) inside vk.bin;
    # GB_0103_MARKS[4] (4 x 20-byte struct gb_mark) sits immediately before it.
    wls0 = bytes([0x90, 0xde, 0x51, 0x00, 0x40, 0x0d, 0x5c, 0xfc, 0x84, 0x21, 0x52, 0x00, 0x50, 0x0e, 0x5c, 0xfc])
    idx = vk_raw.find(wls0)
    if idx < 88:
        return []
    start = idx - 8 - 80
    marks = []
    for i in range(4):
        va, = struct.unpack_from("<I", vk_raw, start + i * 20)
        b = vk_raw[start + i * 20 + 4 : start + i * 20 + 20]
        if not (0x8000000 <= va < 0xb000000):
            return []
        marks.append((va, b))
    return marks


def extract_game_build_0103(elf, param_0103, marks_0103, out_path):
    map_va, map_sz, _ = elf.syms["GB_0103_MAP"]
    rng_va, rng_sz, _ = elf.syms["GB_0103_RANGES"]
    fp_va, fp_sz, _ = elf.syms["GB_0103_FP"]
    fix_va, fix_sz, _ = elf.syms["GB_0103_FIX"]

    pairs = [struct.unpack_from("<II", elf.read_va(map_va + i * 8, 8)) for i in range(map_sz // 8)]
    ranges = [struct.unpack_from("<III", elf.read_va(rng_va + i * 12, 12)) for i in range(rng_sz // 12)]
    fps = [struct.unpack_from("<III4xQ", elf.read_va(fp_va + i * 24, 24)) for i in range(fp_sz // 24)]
    fixes = []
    for i in range(fix_sz // 8):
        raw_f = elf.read_va(fix_va + i * 8, 8)
        was, = struct.unpack_from("<I", raw_f, 0)
        fixes.append((was, raw_f[4:8]))

    lines = [
        "/* Extracted from GPL-3.0 ps5-vicefx-1.1.2.elf by native/tools/extract_vicefx_assets.py.",
        " * Local build header (gitignored). */",
        "#pragma once",
        f"#define GB_0103_PARAM {param_0103:#x}u",
        "static const struct gb_pair GB_0103_MAP[] = {",
    ]
    for was, now in pairs:
        lines.append(f"    {{{was:#x}u, {now:#x}u}},")
    lines.append("};")
    lines.append("static const struct gb_range GB_0103_RANGES[] = {")
    for lo, hi, now in ranges:
        lines.append(f"    {{{lo:#x}u, {hi:#x}u, {now:#x}u}},")
    lines.append("};")
    lines.append("static const struct gb_region GB_0103_FP[] = {")
    for was, now, ln, fnv in fps:
        lines.append(f"    {{{was:#x}u, {now:#x}u, {ln:#x}u, 0x{fnv:016x}ull}},")
    lines.append("};")
    lines.append("static const struct gb_fix GB_0103_FIX[] = {")
    for was, fb in fixes:
        lines.append(f"    {{{was:#x}u, {{{c_hex_bytes(fb)}}}}},")
    lines.append("};")
    lines.append("static const struct gb_mark GB_0103_MARKS[4] = {")
    if marks_0103:
        for va, mb in marks_0103:
            lines.append(f"    {{{va:#x}u, {{{c_hex_bytes(mb)}}}}},")
    else:
        for _ in range(4):
            lines.append("    {0u, {0}},")
    lines.append("};")
    lines.append("static const uint32_t GB_0103_BAD[] = {0};")
    lines.append("")
    open(out_path, "w", encoding="utf-8", newline="\n").write("\n".join(lines))
    return len(pairs), len(ranges), len(fps), len(fixes)


def extract_game_patches_0103(elf, out_path):
    base, sz, _ = elf.syms["GP_PATCHES_0103"]
    count = sz // 32
    lines = [
        "/* Extracted from GPL-3.0 ps5-vicefx-1.1.2.elf by native/tools/extract_vicefx_assets.py.",
        " * Local build header (gitignored). */",
        "#pragma once",
    ]
    seen = {}
    patches = []
    for i in range(count):
        p = base + i * 32
        pid = elf.str_va(elf.relocs[p])
        name = elf.str_va(elf.relocs[p + 8])
        nlines, = struct.unpack_from("<I", elf.read_va(p + 16, 4), 0)
        lines_va = elf.relocs.get(p + 24, 0)
        plines = []
        for k in range(nlines):
            lp = lines_va + k * 24
            addr, ln = struct.unpack_from("<II", elf.read_va(lp, 8), 0)
            orig = elf.read_va(elf.relocs[lp + 8], ln)
            pat = elf.read_va(elf.relocs[lp + 16], ln)
            for tag, blob in (("o", orig), ("n", pat)):
                if blob not in seen:
                    sym = f"gq_{tag}{i}_{k}"
                    seen[blob] = sym
                    lines.append(f"static const uint8_t {sym}[] = {{{c_hex_bytes(blob)}}};")
            plines.append((addr, ln, seen[orig], seen[pat]))
        if plines:
            lines.append(f"static const struct gp_line gq_l{i}[] = {{ /* {name} */")
            for addr, ln, osym, nsym in plines:
                lines.append(f"    {{{addr:#010x}, {ln}, {osym}, {nsym}}},")
            lines.append("};")
        patches.append((pid, name, len(plines), f"gq_l{i}" if plines else "0"))
    lines.append("static const struct gp_patch GP_PATCHES_0103[] = {")
    for pid, name, nlines, lsym in patches:
        lines.append(f'    {{"{pid}", "{name}", {nlines}, {lsym}}},')
    lines.append("};")
    lines.append("")
    open(out_path, "w", encoding="utf-8", newline="\n").write("\n".join(lines))
    return count, sum(p[2] for p in patches)


def extract_game_vipatch_0103(elf, out_path):
    ent_va, ent_sz, _ = elf.syms["VT_ENTRIES"]
    ln_va, ln_sz, _ = elf.syms["VT_LINES"]
    dat_va, dat_sz, _ = elf.syms["VT_DATA"]

    entries = [struct.unpack_from("<QHH", elf.read_va(ent_va + i * 16, 16)) for i in range(ent_sz // 16)]
    vlines = [struct.unpack_from("<IHHH", elf.read_va(ln_va + i * 12, 12)) for i in range(ln_sz // 12)]
    vdata = elf.read_va(dat_va, dat_sz)

    out = [
        "/* Extracted from GPL-3.0 ps5-vicefx-1.1.2.elf by native/tools/extract_vicefx_assets.py.",
        " * Local build header (gitignored). */",
        "#pragma once",
        "static const struct vt_entry VT_ENTRIES[] = {",
    ]
    for key, first, n in entries:
        out.append(f"    {{0x{key:016x}ull, {first}u, {n}u}},")
    out.append("};")
    out.append("static const struct vt_line VT_LINES[] = {")
    for addr, ln, at, nruns in vlines:
        out.append(f"    {{{addr:#010x}u, {ln}u, {at}u, {nruns}u}},")
    out.append("};")
    out.append("static const uint8_t VT_DATA[] = {")
    for i in range(0, len(vdata), 24):
        out.append("    " + ", ".join("0x%02x" % x for x in vdata[i:i + 24]) + ",")
    out.append("};")
    out.append("")
    open(out_path, "w", encoding="utf-8", newline="\n").write("\n".join(out))
    return len(entries), len(vlines), len(vdata)


def extract_fsr4_data(mod, spv_dir, no_toy_spv, out_path):
    # Locate f4_var_tab via "S3_stuq\0"
    s_off = mod.d.find(b"S3_stuq\0")
    if s_off < 0:
        die("vk.bin does not contain S3_stuq")
    s_va = mod.off_to_va(s_off)
    var_refs = [k for k, v in mod.relocs.items() if v == s_va]
    if len(var_refs) != 1:
        die(f"expected 1 reference to S3_stuq, found {len(var_refs)}")
    var_base = var_refs[0]
    stride = 0x490  # sizeof(f4_variant): 16 + 28 + 4(pad) + 14 * 80 = 1168 (0x490)

    variants = []
    spv_by_va = {}
    spv_order = []
    for i in range(32):
        va = var_base + i * stride
        if va not in mod.relocs:
            break
        nm = mod.str_va(mod.relocs[va])
        wh = mod.str_va(mod.relocs.get(va + 8, 0))
        if not nm or not (nm.startswith("S3_") or nm.startswith("P5h_")):
            break
        fam, ow, oh, lw, lh, scr, nk = struct.unpack_from("<iIIIIIi", mod.read_va(va + 16, 28), 0)
        kerns = []
        # struct f4_kern starts at offset 48 (16 + 28 + 4 padding to align 8)
        for k in range(nk):
            kva = va + 48 + k * 80
            knm = mod.str_va(mod.relocs[kva])
            spv_va = mod.relocs[kva + 8]
            words, gx, gy, nb = struct.unpack_from("<IIII", mod.read_va(kva + 16, 16), 0)
            binds = []
            for bi in range(nb):
                bn, bkind, brole = struct.unpack_from("<HBB", mod.read_va(kva + 32 + bi * 4, 4), 0)
                binds.append((bn, bkind, brole))
            if spv_va not in spv_by_va:
                raw_spv = mod.read_va(spv_va, words * 4)
                if raw_spv[:4] != b"\x03\x02\x23\x07":
                    die(f"bad SPIR-V magic for {nm}/{knm} at {spv_va:#x}")
                sym = f"f4_spv_{nm}_{knm}"
                spv_by_va[spv_va] = (sym, list(struct.unpack("<%dI" % words, raw_spv)))
                spv_order.append(spv_va)
            kerns.append((knm, spv_by_va[spv_va][0], words, gx, gy, binds))
        variants.append((nm, wh, fam, ow, oh, lw, lh, scr, kerns))

    # Synthesize S3_stu453 (2048x1152 -> 3840x2160 SOLIZ) reusing S3_stu4's bit-identical SPIR-V,
    # grid (240x135), bindings, weights (w_S3x1_*), and scratch (116121600 B) with zero extra bytes.
    stu4 = next((v for v in variants if v[0] == "S3_stu4"), None)
    if stu4 is None:
        die("vk.bin does not contain S3_stu4 for 1152p -> 4K SOLIZ synthesis")
    variants.append(("S3_stu453", "1152p -> 2160p", 0, 3840, 2160, 2048, 1152, stu4[7], stu4[8]))

    # Locate f4_w_tab via first "w_S3" weight name
    w0_off = mod.d.find(b"w_S3")
    while w0_off > 0 and mod.d[w0_off - 1] != 0:
        w0_off -= 1
    w0_va = mod.off_to_va(w0_off)
    w_refs = [k for k, v in mod.relocs.items() if v == w0_va]
    if len(w_refs) != 1:
        die(f"expected 1 reference to first weight name, found {len(w_refs)}")
    wstart = w_refs[0]
    while (wstart - 24) in mod.relocs:
        sn = mod.str_va(mod.relocs[wstart - 24])
        if sn and sn.endswith(".bin"):
            wstart -= 24
        else:
            break
    weights = []
    idx = 0
    while (wstart + idx * 24) in mod.relocs:
        va = wstart + idx * 24
        wnm = mod.str_va(mod.relocs[va])
        if not wnm or not wnm.endswith(".bin"):
            break
        dva = mod.relocs[va + 8]
        sz, = struct.unpack_from("<I", mod.read_va(va + 16, 4), 0)
        weights.append((wnm, mod.read_va(dva, sz)))
        idx += 1

    # Emit header matching gen_f4_h.py's exact ABI
    out = [
        "/* Extracted from GPL-3.0 ps5-vicefx-1.1.2.elf by native/tools/extract_vicefx_assets.py.",
        " * Local build header (gitignored). */",
        "#pragma once",
        "",
    ]
    for tk in TOY_SPVS:
        if spv_dir:
            w = read_spv_words(os.path.join(spv_dir, f"f4_{tk}.spv"))
        elif no_toy_spv:
            w = [0x07230203]
        else:
            die(f"--spv-dir is required to embed compiled f4_{tk}.spv")
        out.append(c_u32_array(f"f4_spv_{tk}", w))

    for spv_va in spv_order:
        sym, words = spv_by_va[spv_va]
        out.append(c_u32_array(sym, words))

    for i, (wnm, data) in enumerate(weights):
        out.append(c_u8_array(f"f4_w_{i}", data))

    out.append("")
    out.append('#define F4_WEIGHTS "extracted from ViceFX 1.1.2 (FSR4-SOLIZ + Native AA)"')
    out.append('#define F4_TEACHER "extracted from ViceFX 1.1.2 (FSR 4.1.2 FP16 + Native AA + Ultra Perf)"')
    out.append("#define F4_TEACHER_NATIVE_N 1")
    out.append("#define F4_TEACHER_ULTRA_4U 1")
    out.append("#define F4_STU_NATIVE 1")
    out.append(f"#define F4_NW {len(weights)}")
    out.append(f"#define F4_MAXK {max(len(v[8]) for v in variants)}")
    out.append(f"#define F4_NVAR {len(variants)}")
    out.append("static const f4_blob f4_w_tab[F4_NW] = {")
    for i, (wnm, _) in enumerate(weights):
        out.append(f'    {{"{wnm}", f4_w_{i}, (uint32_t)sizeof(f4_w_{i})}},')
    out.append("};")
    out.append("static const f4_variant f4_var_tab[F4_NVAR] = {")
    for nm, wh, fam, ow, oh, lw, lh, scr, kerns in variants:
        out.append(f'    {{"{nm}", "{wh}", {fam}, {ow}u, {oh}u, {lw}u, {lh}u, {scr}u, {len(kerns)}, {{')
        for knm, sym, words, gx, gy, binds in kerns:
            bstrs = []
            for bn, bkind, brole in binds:
                kname = F4K_NAMES[bkind] if bkind < len(F4K_NAMES) else str(bkind)
                if brole < len(F4R_NAMES):
                    rname = F4R_NAMES[brole]
                else:
                    rname = f"F4R_W + {brole - len(F4R_NAMES)}"
                bstrs.append(f"{{{bn}, {kname}, {rname}}}")
            out.append(f'        {{"{knm}", {sym}, {words}u, {gx}u, {gy}u, {len(binds)}u, {{{", ".join(bstrs)}}}}},')
        out.append("    }},")
    out.append("};")
    out.append("")
    open(out_path, "w", encoding="utf-8", newline="\n").write("\n".join(out))
    return len(variants), len(spv_order), len(weights), sum(len(w[1]) for w in weights)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("elf", help="Path to ps5-vicefx-1.1.2.elf")
    ap.add_argument("--spv-dir", default="", help="Directory with compiled f4_*.spv shaders")
    ap.add_argument("--no-toy-spv", action="store_true", help="Allow stub f4_*.spv for dry-run checks")
    ap.add_argument("--skip-fsr4", action="store_true", help="Only extract 01.003.001 loader headers")
    ap.add_argument("--repo", default=os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..")))
    ap.add_argument("--no-sha-check", action="store_true", help="Skip SHA-256 verification")
    args = ap.parse_args()

    raw = open(args.elf, "rb").read()
    sha = hashlib.sha256(raw).hexdigest()
    if not args.no_sha_check and sha != EXPECTED_SHA256:
        die(f"SHA-256 mismatch: got {sha}, expected {EXPECTED_SHA256}")

    inner_raw = find_embedded_payload(raw)
    elf = SectionElf(inner_raw)
    vs, ve = elf.syms["_binary_vk_bin_start"][0], elf.syms["_binary_vk_bin_end"][0]
    vk_raw = elf.read_va(vs, ve - vs)
    param_0103 = find_gb_0103_param(vk_raw)

    marks_0103 = extract_gb_0103_marks(vk_raw)
    one_dir = os.path.join(args.repo, "native", "one")
    npairs, nrng, nfp, nfix = extract_game_build_0103(
        elf, param_0103, marks_0103, os.path.join(one_dir, "game_build_0103.h")
    )
    npat, nplines = extract_game_patches_0103(
        elf, os.path.join(one_dir, "game_patches_0103.h")
    )
    nve, nvl, nvd = extract_game_vipatch_0103(
        elf, os.path.join(one_dir, "game_vipatch_0103.h")
    )
    print(f"game_build_0103.h:   param={param_0103:#x}, {npairs} pairs, {nrng} ranges, {nfp} fp, {nfix} fixes")
    print(f"game_patches_0103.h: {npat} patches, {nplines} lines")
    print(f"game_vipatch_0103.h: {nve} entries, {nvl} lines, {nvd} bytes")

    if not args.skip_fsr4:
        mod = ModuleElf(vk_raw)
        nvar, nspv, nw, wbytes = extract_fsr4_data(
            mod, args.spv_dir, args.no_toy_spv,
            os.path.join(args.repo, "native", "m3b3", "fsr4", "fsr4_f4_data.h"),
        )
        print(f"fsr4_f4_data.h:      {nvar} chains, {nspv} distinct SPIR-V, {nw} weights ({wbytes} bytes)")


if __name__ == "__main__":
    main()
