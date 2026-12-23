import os
import struct


def u32(v):
    return v & 0xFFFFFFFF


def addu(rd, rs, rt):
    return ((rs & 31) << 21) | ((rt & 31) << 16) | ((rd & 31) << 11) | 0x21


def addiu(rt, rs, imm):
    return (0x09 << 26) | ((rs & 31) << 21) | ((rt & 31) << 16) | (imm & 0xFFFF)


def ori(rt, rs, imm):
    return (0x0D << 26) | ((rs & 31) << 21) | ((rt & 31) << 16) | (imm & 0xFFFF)


def lui(rt, imm):
    return (0x0F << 26) | ((rt & 31) << 16) | (imm & 0xFFFF)


def lw(rt, base, imm):
    return (0x23 << 26) | ((base & 31) << 21) | ((rt & 31) << 16) | (imm & 0xFFFF)


def sw(rt, base, imm):
    return (0x2B << 26) | ((base & 31) << 21) | ((rt & 31) << 16) | (imm & 0xFFFF)


def beq(rs, rt, rel):
    return (0x04 << 26) | ((rs & 31) << 21) | ((rt & 31) << 16) | (rel & 0xFFFF)


def bne(rs, rt, rel):
    return (0x05 << 26) | ((rs & 31) << 21) | ((rt & 31) << 16) | (rel & 0xFFFF)


def bltz(rs, rel):
    return (0x01 << 26) | ((rs & 31) << 21) | (0x00 << 16) | (rel & 0xFFFF)


def blez(rs, rel):
    return (0x06 << 26) | ((rs & 31) << 21) | (rel & 0xFFFF)


def bgez(rs, rel):
    return (0x01 << 26) | ((rs & 31) << 21) | (0x01 << 16) | (rel & 0xFFFF)


def bal_next():
    return 0x04110001


def jr(rs):
    return ((rs & 31) << 21) | 0x08


def jalr(rs):
    return ((rs & 31) << 21) | (31 << 11) | 0x09


def nop():
    return 0x00000000


def align4_bytes(b):
    rem = len(b) & 3
    if rem:
        return b + b"\x00" * (4 - rem)
    return b


def align16_bytes(b):
    rem = len(b) & 15
    if rem:
        return b + b"\x00" * (16 - rem)
    return b


R_ZERO = 0
R_V0 = 2
R_V1 = 3
R_A0 = 4
R_A1 = 5
R_A2 = 6
R_A3 = 7
R_T0 = 8
R_T1 = 9
R_T2 = 10
R_T3 = 11
R_S0 = 16
R_S1 = 17
R_S2 = 18
R_S3 = 19
R_S4 = 20
R_S5 = 21
R_K1 = 27
R_SP = 29
R_RA = 31


def build_prx():
    modules = [
        (
            "SystemCtrlForKernel",
            0x00090000,
            [
                ("sctrlKernelLoadExecVSHWithApitype", 0x2D10FB28),
                ("sctrlSEMountUmdFromFile", 0x85B520C6),
                ("SetUmdFile", 0xB64186D0),
                ("sctrlSESetBootConfFileIndex", 0x5CB025F0),
                ("sctrlHENFindFunction", 0x159AF5CC),
            ],
        ),
        (
            "SysMemForKernel",
            0x00010011,
            [
                ("sceKernelSetParamSfo", 0xF91FE6AA),
            ],
        ),
        (
            "IoFileMgrForKernel",
            0x00010000,
            [
                ("sceIoOpen", 0x109F50BC),
                ("sceIoRead", 0x6A638D83),
                ("sceIoClose", 0x810C4BC3),
                ("sceIoGetstat", 0xACE946E8),
            ],
        ),
        (
            "ThreadManForKernel",
            0x00010000,
            [
                ("sceKernelCreateThread", 0x446D8DE6),
                ("sceKernelStartThread", 0xF475845D),
                ("sceKernelDelayThread", 0xCEADEB47),
                ("sceKernelExitDeleteThread", 0x809CE29B),
            ],
        ),
        (
            "SysclibForKernel",
            0x00010000,
            [
                ("strlen", 0x52DF196C),
                ("memset", 0x10F3BB61),
            ],
        ),
    ]

    stub_va_by_name = {}
    nid_list = []
    stub_offset = 0
    for _, _, funcs in modules:
        for fname, nid in funcs:
            stub_va_by_name[fname] = stub_offset
            nid_list.append(nid)
            stub_offset += 8

    str_blobs = [
        ("THRD", b"BblxBoot\x00"),
        ("BOOTBIN", b"ms0:/__BUBBLIX_BOOT__.bin\x00"),
        ("PSPBTNNF", b"flash0:/kd/pspbtnnf.bin\x00"),
        ("SYSCTRL_MOD", b"SystemControl\x00"),
        ("SYSCTRL_LIB", b"SystemCtrlForKernel\x00"),
        ("EMPTY", b"\x00"),
        ("VER00", b"00.00\x00"),
        ("VER660", b"6.60\x00"),
    ]
    str_blob = b""
    str_rel = {}
    for k, s in str_blobs:
        str_rel[k] = len(str_blob)
        str_blob += s
    str_blob = align4_bytes(str_blob)

    insns = []
    labels = {}
    fixups_branch = []
    fixups_jal = []
    fixups_pic_off = []

    def cur_idx():
        return len(insns)

    def emit(w):
        insns.append(u32(w))

    def mark(name):
        labels[name] = len(insns)

    def emit_j_call(fname):
        fixups_jal.append((len(insns), fname))
        emit(0x0C000000)
        emit(nop())

    def emit_branch(op_fn, rs, rt, target):
        idx = len(insns)
        fixups_branch.append((idx, op_fn, rs, rt, target))
        emit(0)
        emit(nop())

    def emit_branch1(op_fn, rs, target):
        idx = len(insns)
        fixups_branch.append((idx, op_fn, rs, None, target))
        emit(0)
        emit(nop())

    def emit_pic_addr(rt, base_label, target_label, extra_byte_off=0):
        idx = len(insns)
        fixups_pic_off.append((idx, R_S0, rt, base_label, target_label, extra_byte_off))
        emit(0)

    mark("module_start")
    emit(addiu(R_SP, R_SP, -32))
    emit(sw(R_RA, R_SP, 28))
    emit(sw(R_S0, R_SP, 24))
    emit(bal_next())
    emit(nop())
    mark("ms_base")
    emit(addu(R_S0, R_RA, R_ZERO))
    emit_pic_addr(R_A0, "ms_base", "str_area", str_rel["THRD"])
    emit_pic_addr(R_A1, "ms_base", "booter_thread", 0)
    emit(addiu(R_A2, R_ZERO, 0x10))
    emit(addiu(R_A3, R_ZERO, 0x1000))
    emit(sw(R_ZERO, R_SP, 16))
    emit(sw(R_ZERO, R_SP, 20))
    emit_j_call("sceKernelCreateThread")
    emit_branch1(bltz, R_V0, "ms_done")
    emit(addu(R_A0, R_V0, R_ZERO))
    emit(addu(R_A1, R_ZERO, R_ZERO))
    emit(addu(R_A2, R_ZERO, R_ZERO))
    emit_j_call("sceKernelStartThread")
    mark("ms_done")
    emit(addu(R_V0, R_ZERO, R_ZERO))
    emit(lw(R_S0, R_SP, 24))
    emit(lw(R_RA, R_SP, 28))
    emit(addiu(R_SP, R_SP, 32))
    emit(jr(R_RA))
    emit(nop())

    mark("booter_thread")
    emit(addiu(R_SP, R_SP, -0x300))
    emit(sw(R_RA, R_SP, 0x2FC))
    emit(sw(R_S0, R_SP, 0x2E0))
    emit(sw(R_S1, R_SP, 0x2E4))
    emit(sw(R_S2, R_SP, 0x2E8))
    emit(sw(R_S3, R_SP, 0x2EC))
    emit(sw(R_S4, R_SP, 0x2F0))
    emit(sw(R_S5, R_SP, 0x2F4))
    emit(bal_next())
    emit(nop())
    mark("bt_base")
    emit(addu(R_S0, R_RA, R_ZERO))
    emit(addu(R_S3, R_K1, R_ZERO))
    emit(addu(R_K1, R_ZERO, R_ZERO))

    emit(lui(R_A0, 0x0004))
    emit(ori(R_A0, R_A0, 0x93E0))
    emit_j_call("sceKernelDelayThread")

    emit(addiu(R_S1, R_SP, 0xD0))
    emit(addiu(R_S2, R_SP, 0x20))

    emit_pic_addr(R_A0, "bt_base", "str_area", str_rel["BOOTBIN"])
    emit(addiu(R_A1, R_ZERO, 1))
    emit(addu(R_A2, R_ZERO, R_ZERO))
    emit_j_call("sceIoOpen")
    emit_branch1(bltz, R_V0, "bt_exit")
    emit(addu(R_S4, R_V0, R_ZERO))

    emit(addu(R_A0, R_S1, R_ZERO))
    emit(addu(R_A1, R_ZERO, R_ZERO))
    emit(addiu(R_A2, R_ZERO, 0x210))
    emit_j_call("memset")

    emit(addu(R_A0, R_S4, R_ZERO))
    emit(addu(R_A1, R_S1, R_ZERO))
    emit(addiu(R_A2, R_ZERO, 0x210))
    emit_j_call("sceIoRead")
    emit(addu(R_S5, R_V0, R_ZERO))

    emit(addu(R_A0, R_S4, R_ZERO))
    emit_j_call("sceIoClose")

    emit(addiu(R_T0, R_ZERO, 0x210))
    emit_branch(bne, R_S5, R_T0, "bt_exit")

    emit(lw(R_T0, R_S1, 0))
    emit(lui(R_T1, 0x4242))
    emit(ori(R_T1, R_T1, 0x4C58))
    emit_branch(bne, R_T0, R_T1, "bt_exit")

    emit(lw(R_T0, R_S1, 8))
    emit(addiu(R_T1, R_ZERO, 1))
    emit_branch(beq, R_T0, R_T1, "bt_iso")

    emit(addiu(R_T1, R_ZERO, 2))
    emit_branch(beq, R_T0, R_T1, "bt_npdrm")

    emit(addiu(R_T1, R_ZERO, 3))
    emit_branch(beq, R_T0, R_T1, "bt_ps1")

    emit_branch(beq, R_ZERO, R_ZERO, "bt_exec")

    mark("bt_iso")
    emit(addiu(R_A0, R_SP, 0x60))
    emit(addu(R_A1, R_ZERO, R_ZERO))
    emit(addiu(R_A2, R_ZERO, 112))
    emit_j_call("memset")

    emit_pic_addr(R_A0, "bt_base", "str_area", str_rel["PSPBTNNF"])
    emit(addiu(R_A1, R_SP, 0x60))
    emit_j_call("sceIoGetstat")
    emit(addiu(R_S5, R_ZERO, 1))
    emit_branch1(bltz, R_V0, "bt_iso_drv_check")
    emit(addiu(R_S5, R_ZERO, 4))

    mark("bt_iso_drv_check")
    emit(lw(R_T0, R_S1, 12))
    emit(addiu(R_T1, R_ZERO, 2))
    emit_branch(bne, R_T0, R_T1, "bt_iso_chk_np")
    emit(addiu(R_S5, R_ZERO, 2))
    emit_branch(beq, R_ZERO, R_ZERO, "bt_iso_apply")

    mark("bt_iso_chk_np")
    emit(addiu(R_T1, R_ZERO, 3))
    emit_branch(bne, R_T0, R_T1, "bt_iso_apply")
    emit(addiu(R_S5, R_ZERO, 3))

    mark("bt_iso_apply")
    emit(addiu(R_A0, R_S1, 0x90))
    emit_j_call("SetUmdFile")

    emit(addu(R_A0, R_S5, R_ZERO))
    emit_j_call("sctrlSESetBootConfFileIndex")

    emit_pic_addr(R_A0, "bt_base", "str_area", str_rel["SYSCTRL_MOD"])
    emit_pic_addr(R_A1, "bt_base", "str_area", str_rel["SYSCTRL_LIB"])
    emit(lui(R_A2, 0x31C6))
    emit(ori(R_A2, R_A2, 0x160D))
    emit_j_call("sctrlHENFindFunction")
    emit_branch(beq, R_V0, R_ZERO, "bt_iso_mount")
    emit(addiu(R_A0, R_ZERO, 0x10))
    emit(jalr(R_V0))
    emit(nop())

    mark("bt_iso_mount")
    emit(addiu(R_A0, R_S1, 0x90))
    emit(addiu(R_A1, R_ZERO, 1))
    emit(addiu(R_A2, R_ZERO, 1))
    emit_j_call("sctrlSEMountUmdFromFile")
    emit_branch(beq, R_ZERO, R_ZERO, "bt_exec")

    mark("bt_npdrm")
    emit_pic_addr(R_A0, "bt_base", "str_area", str_rel["EMPTY"])
    emit_j_call("SetUmdFile")
    emit(addiu(R_A0, R_ZERO, 3))
    emit_j_call("sctrlSESetBootConfFileIndex")
    emit_branch(beq, R_ZERO, R_ZERO, "bt_exec")

    mark("bt_ps1")
    emit(addiu(R_A0, R_S1, 0x1A0))
    emit(addiu(R_A1, R_ZERO, 1))
    emit(addu(R_A2, R_ZERO, R_ZERO))
    emit_pic_addr(R_A3, "bt_base", "str_area", str_rel["VER00"])
    emit(addiu(R_T0, R_ZERO, 1))
    emit(sw(R_T0, R_SP, 16))
    emit(sw(R_ZERO, R_SP, 20))
    emit_pic_addr(R_T1, "bt_base", "str_area", str_rel["VER660"])
    emit(sw(R_T1, R_SP, 24))
    emit_j_call("sceKernelSetParamSfo")

    mark("bt_exec")
    emit(addu(R_A0, R_S2, R_ZERO))
    emit(addu(R_A1, R_ZERO, R_ZERO))
    emit(addiu(R_A2, R_ZERO, 36))
    emit_j_call("memset")

    emit(addiu(R_A0, R_S1, 0x110))
    emit_j_call("strlen")
    emit(addiu(R_V0, R_V0, 1))

    emit(addiu(R_T0, R_ZERO, 36))
    emit(sw(R_T0, R_S2, 0))
    emit(sw(R_V0, R_S2, 4))
    emit(addiu(R_T1, R_S1, 0x110))
    emit(sw(R_T1, R_S2, 8))
    emit(addiu(R_T2, R_S1, 0x190))
    emit(sw(R_T2, R_S2, 12))

    emit(addiu(R_S4, R_ZERO, 20))

    mark("bt_exec_retry")
    emit(addu(R_K1, R_ZERO, R_ZERO))
    emit(lw(R_A0, R_S1, 4))
    emit(addiu(R_A1, R_S1, 0x10))
    emit(addu(R_A2, R_S2, R_ZERO))
    emit_j_call("sctrlKernelLoadExecVSHWithApitype")
    emit_branch1(bgez, R_V0, "bt_exit")
    emit(addiu(R_S4, R_S4, -1))
    emit_branch1(blez, R_S4, "bt_exit")
    emit(lui(R_A0, 0x0001))
    emit(ori(R_A0, R_A0, 0x86A0))
    emit_j_call("sceKernelDelayThread")
    emit_branch(beq, R_ZERO, R_ZERO, "bt_exec_retry")

    mark("bt_exit")
    emit(addu(R_K1, R_S3, R_ZERO))
    emit(addu(R_A0, R_ZERO, R_ZERO))
    emit_j_call("sceKernelExitDeleteThread")

    emit(lw(R_RA, R_SP, 0x2FC))
    emit(lw(R_S0, R_SP, 0x2E0))
    emit(lw(R_S1, R_SP, 0x2E4))
    emit(lw(R_S2, R_SP, 0x2E8))
    emit(lw(R_S3, R_SP, 0x2EC))
    emit(lw(R_S4, R_SP, 0x2F0))
    emit(lw(R_S5, R_SP, 0x2F4))
    emit(addiu(R_SP, R_SP, 0x300))
    emit(jr(R_RA))
    emit(nop())

    mark("str_area")
    text_bytes = b"".join(struct.pack("<I", w) for w in insns) + str_blob
    text_size = len(text_bytes)

    stubs_va = text_size
    stub_bytes = b"".join(struct.pack("<II", 0x03E00008, 0) for _ in range(len(nid_list)))
    stubs_size = len(stub_bytes)

    for idx, op_fn, rs, rt, tgt in fixups_branch:
        rel = labels[tgt] - (idx + 1)
        insns[idx] = op_fn(rs, rel) if rt is None else op_fn(rs, rt, rel)

    for idx, base_r, rt, base_lbl, tgt_lbl, extra in fixups_pic_off:
        base_byte = labels[base_lbl] * 4
        tgt_byte = (labels[tgt_lbl] * 4 if tgt_lbl != "str_area" else len(insns) * 4) + extra
        diff = tgt_byte - base_byte
        if diff < -32768 or diff > 32767:
            raise ValueError("PIC offset out of 16-bit range")
        insns[idx] = addiu(rt, base_r, diff)

    rel_text_entries = []
    for idx, fname in fixups_jal:
        va_tgt = stubs_va + stub_va_by_name[fname]
        insns[idx] = 0x0C000000 | ((va_tgt >> 2) & 0x03FFFFFF)
        rel_text_entries.append((idx * 4, 4))

    text_bytes = b"".join(struct.pack("<I", w) for w in insns) + str_blob

    ent_top_va = stubs_va + stubs_size
    ent_va = ent_top_va + 4
    ent_size = 16
    ent_btm_va = ent_va + ent_size

    stub_top_va = ent_btm_va + 4
    lib_stub_va = stub_top_va + 4
    lib_stub_size = len(modules) * 20
    stub_btm_va = lib_stub_va + lib_stub_size

    pad_after_stub_btm = (16 - ((stub_btm_va + 4) & 15)) & 15
    modinfo_va = stub_btm_va + 4 + pad_after_stub_btm
    modinfo_size = 64

    resident_va = modinfo_va + modinfo_size
    rel_resident_entries = []
    rel_ent_entries = []
    rel_stub_entries = []
    rel_modinfo_entries = []

    res_ent_table_va = resident_va
    resident_bytes = struct.pack(
        "<IIII",
        0xD632ACDB,
        0xF01D73A7,
        labels["module_start"] * 4,
        modinfo_va,
    )
    rel_resident_entries.append((resident_va + 8, 2))
    rel_resident_entries.append((resident_va + 12, 2))

    lib_ent_bytes = struct.pack("<IIII", 0, 0x80000000, 0x00010104, res_ent_table_va)
    rel_ent_entries.append((ent_va + 12, 2))

    mod_name_vas = []
    for mname, _, _ in modules:
        mod_name_vas.append(resident_va + len(resident_bytes))
        resident_bytes += align4_bytes(mname.encode("ascii") + b"\x00")

    nid_va = resident_va + len(resident_bytes)
    nid_bytes = b"".join(struct.pack("<I", n) for n in nid_list)

    lib_stub_bytes = b""
    nid_idx = 0
    stub_off_cur = 0
    for i, (_, flags_ver, funcs) in enumerate(modules):
        fcount = len(funcs)
        entry_off = lib_stub_va + len(lib_stub_bytes)
        lib_stub_bytes += struct.pack(
            "<IIIII",
            mod_name_vas[i],
            flags_ver,
            (fcount << 16) | 5,
            nid_va + nid_idx * 4,
            stubs_va + stub_off_cur,
        )
        rel_stub_entries.append((entry_off + 0, 2))
        rel_stub_entries.append((entry_off + 12, 2))
        rel_stub_entries.append((entry_off + 16, 2))
        nid_idx += fcount
        stub_off_cur += fcount * 8

    modname_raw = b"BubblixBooter".ljust(28, b"\x00")
    modinfo_bytes = struct.pack(
        "<HBB28sIIIIIIII",
        0x1000,
        0,
        1,
        modname_raw,
        0,
        ent_va,
        ent_btm_va,
        lib_stub_va,
        stub_btm_va,
        0,
        0,
        0,
    )
    rel_modinfo_entries.append((modinfo_va + 0x24, 2))
    rel_modinfo_entries.append((modinfo_va + 0x28, 2))
    rel_modinfo_entries.append((modinfo_va + 0x2C, 2))
    rel_modinfo_entries.append((modinfo_va + 0x30, 2))

    ph_off = 0x34
    seg_file_off = 0x60
    prog_bytes = (
        text_bytes
        + stub_bytes
        + struct.pack("<I", 0)
        + lib_ent_bytes
        + struct.pack("<I", 0)
        + struct.pack("<I", 0)
        + lib_stub_bytes
        + struct.pack("<I", 0)
        + (b"\x00" * pad_after_stub_btm)
        + modinfo_bytes
        + resident_bytes
        + nid_bytes
    )

    rel_text_bytes = b"".join(struct.pack("<II", o, t) for o, t in rel_text_entries)
    rel_ent_bytes = b"".join(struct.pack("<II", o, t) for o, t in rel_ent_entries)
    rel_stub_bytes = b"".join(struct.pack("<II", o, t) for o, t in rel_stub_entries)
    rel_modinfo_bytes = b"".join(struct.pack("<II", o, t) for o, t in rel_modinfo_entries)
    rel_resident_bytes = b"".join(struct.pack("<II", o, t) for o, t in rel_resident_entries)

    sec_names = [
        "",
        ".text",
        ".rel.text",
        ".sceStub.text",
        ".lib.ent.top",
        ".lib.ent",
        ".rel.lib.ent",
        ".lib.ent.btm",
        ".lib.stub.top",
        ".lib.stub",
        ".rel.lib.stub",
        ".lib.stub.btm",
        ".rodata.sceModuleInfo",
        ".rel.rodata.sceModuleInfo",
        ".rodata.sceResident",
        ".rel.rodata.sceResident",
        ".rodata.sceNid",
        ".bss",
        ".shstrtab",
    ]
    shstrtab = b"\x00"
    sec_name_off = { "": 0 }
    for n in sec_names[1:]:
        sec_name_off[n] = len(shstrtab)
        shstrtab += n.encode("ascii") + b"\x00"

    sh_off = seg_file_off + len(prog_bytes)
    sh_off = (sh_off + 3) & ~3
    rel_base_off = sh_off + len(sec_names) * 40

    off_rel_text = rel_base_off
    off_rel_ent = off_rel_text + len(rel_text_bytes)
    off_rel_stub = off_rel_ent + len(rel_ent_bytes)
    off_rel_modinfo = off_rel_stub + len(rel_stub_bytes)
    off_rel_resident = off_rel_modinfo + len(rel_modinfo_bytes)
    off_shstrtab = off_rel_resident + len(rel_resident_bytes)

    sh_table = [
        (0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
        (sec_name_off[".text"], 1, 6, 0, seg_file_off, text_size, 0, 0, 4, 0),
        (sec_name_off[".rel.text"], 0x700000A0, 0, 0, off_rel_text, len(rel_text_bytes), 0, 1, 4, 8),
        (sec_name_off[".sceStub.text"], 1, 6, stubs_va, seg_file_off + stubs_va, stubs_size, 0, 0, 4, 0),
        (sec_name_off[".lib.ent.top"], 1, 2, ent_top_va, seg_file_off + ent_top_va, 4, 0, 0, 4, 0),
        (sec_name_off[".lib.ent"], 1, 2, ent_va, seg_file_off + ent_va, ent_size, 0, 0, 4, 0),
        (sec_name_off[".rel.lib.ent"], 0x700000A0, 0, 0, off_rel_ent, len(rel_ent_bytes), 0, 5, 4, 8),
        (sec_name_off[".lib.ent.btm"], 1, 2, ent_btm_va, seg_file_off + ent_btm_va, 4, 0, 0, 4, 0),
        (sec_name_off[".lib.stub.top"], 1, 2, stub_top_va, seg_file_off + stub_top_va, 4, 0, 0, 4, 0),
        (sec_name_off[".lib.stub"], 1, 2, lib_stub_va, seg_file_off + lib_stub_va, lib_stub_size, 0, 0, 4, 0),
        (sec_name_off[".rel.lib.stub"], 0x700000A0, 0, 0, off_rel_stub, len(rel_stub_bytes), 0, 9, 4, 8),
        (sec_name_off[".lib.stub.btm"], 1, 2, stub_btm_va, seg_file_off + stub_btm_va, 4, 0, 0, 4, 0),
        (sec_name_off[".rodata.sceModuleInfo"], 1, 2, modinfo_va, seg_file_off + modinfo_va, modinfo_size, 0, 0, 16, 0),
        (sec_name_off[".rel.rodata.sceModuleInfo"], 0x700000A0, 0, 0, off_rel_modinfo, len(rel_modinfo_bytes), 0, 12, 4, 8),
        (sec_name_off[".rodata.sceResident"], 1, 2, resident_va, seg_file_off + resident_va, len(resident_bytes), 0, 0, 4, 0),
        (sec_name_off[".rel.rodata.sceResident"], 0x700000A0, 0, 0, off_rel_resident, len(rel_resident_bytes), 0, 14, 4, 8),
        (sec_name_off[".rodata.sceNid"], 1, 2, nid_va, seg_file_off + nid_va, len(nid_bytes), 0, 0, 4, 0),
        (sec_name_off[".bss"], 8, 3, len(prog_bytes), sh_off, 0x40, 0, 0, 16, 0),
        (sec_name_off[".shstrtab"], 3, 0, 0, off_shstrtab, len(shstrtab), 0, 0, 1, 0),
    ]

    ehdr = struct.pack(
        "<16sHHIIIIIHHHHHH",
        b"\x7fELF\x01\x01\x01" + b"\x00" * 9,
        0xFFA0,
        8,
        1,
        labels["module_start"] * 4,
        ph_off,
        sh_off,
        0x10A23001,
        52,
        32,
        1,
        40,
        len(sh_table),
        len(sh_table) - 1,
    )
    phdr = struct.pack(
        "<IIIIIIII",
        1,
        seg_file_off,
        0,
        0x80000000 | (seg_file_off + modinfo_va),
        len(prog_bytes),
        len(prog_bytes) + 0x40,
        5,
        16,
    )

    out = bytearray()
    out += ehdr
    out += phdr
    out += b"\x00" * (seg_file_off - len(out))
    out += prog_bytes
    out += b"\x00" * (sh_off - len(out))
    for s in sh_table:
        out += struct.pack("<IIIIIIIIII", *s)
    out += rel_text_bytes
    out += rel_ent_bytes
    out += rel_stub_bytes
    out += rel_modinfo_bytes
    out += rel_resident_bytes
    out += shstrtab
    return bytes(out)


def main():
    out_dir = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets")
    os.makedirs(out_dir, exist_ok=True)
    prx = build_prx()
    out_path = os.path.join(out_dir, "bubblix_psp.prx")
    with open(out_path, "wb") as f:
        f.write(prx)
    print("Generated", out_path, len(prx), "bytes")


if __name__ == "__main__":
    main()
