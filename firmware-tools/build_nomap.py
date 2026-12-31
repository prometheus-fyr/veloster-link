# -*- coding: utf-8 -*-
"""Build MAP-LESS upgrade package v5.2.09 (~380MB):
   drop all 'Storage Card4/*' (map, 3.36GB), keep everything else + 5 patches.
   With LGU_KEEP_MAP=1 the map stays in (3.7GB package).
   Full rebuild from earliest changed entry. Header 0x260=5.2.09, 0x0c=size, 0x18=bodyCRC.
"""
import sys,os,struct,zlib
HERE=os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0,HERE)
import lgu_repack as R
LGU_IN=os.environ.get("LGU_IN","upgrade.lgu")
RECOVER=os.environ.get("CPVIEW_RECOVER")=="1"   # recovery: keep stock typhon.exe, bump version
LGU_OUT=(os.environ.get("LGU_OUT_RECOVER","upgrade_recover.lgu") if RECOVER
         else os.environ.get("LGU_OUT","upgrade_cpview.lgu"))
EXD=os.environ.get("LGU_EXTRACTED",os.path.abspath(HERE+"/../firmware-extracted"))+"/"
ZB=R.ZB; VSTR=os.environ.get("LGU_VERSION","5.2.22" if RECOVER else "5.2.21")+"(FS-KOR1)"   # must be higher than what is installed
DROP_PREFIX="Storage Card4/"
KEEP_MAP=os.environ.get("LGU_KEEP_MAP")=="1"
BMPS=["Storage Card/skin/type_a/info/datc/datc_full_bg.bmp",
      "Storage Card/skin/type_a/info/datc/datc_full_wind_01.bmp",
      "Storage Card/skin/type_a/info/datc/datc_full_wind_02.bmp"]
# Files the stock package does not have, added after its last entry. The updater makes missing folders, and kronos (which
# keeps the key hook loaded) has ended before anything is unpacked: the package replaces kronos.exe itself, earlier on.
ADD={} if RECOVER else {"Storage Card/ISV/MatMessage.dll":os.path.abspath(HERE+"/../tools/cphook/out/MatMessage.dll")}
ADD_LIKE="Storage Card/System/typhon.exe"   # their zip records are copies of this one's
CPVIEW_TYPHON=os.environ.get("CPVIEW_TYPHON",os.path.abspath(HERE+"/../app/cpview/out/cpview_typhon.exe"))

def add_okbtn_cave(v):
    """Append exec section .patch; trampoline digit-handler entry (Password_KEYPAD_GENERAL_INPUT
    @VA0x22eac) so each keystroke calls MSG_PasswordScreenUnlock(@0x5257c) -> EnableOKBtn +
    clears gate 0x705d4. Dialog ptr self-resolved from global [0x7aea4]. Unicorn-verified."""
    b=bytearray(v)
    u16=lambda o:struct.unpack_from("<H",b,o)[0]; u32=lambda o:struct.unpack_from("<I",b,o)[0]
    pe=u32(0x3c); nsec=u16(pe+6); osz=u16(pe+20); opt=pe+24
    imgbase=u32(opt+28); sectalign=u32(opt+32); filealign=u32(opt+36)
    sizeimg_o=opt+56; sects_o=opt+osz
    secs=[dict(o=sects_o+i*40, vsize=u32(sects_o+i*40+8), rva=u32(sects_o+i*40+12),
               rsz=u32(sects_o+i*40+16), rptr=u32(sects_o+i*40+20)) for i in range(nsec)]
    text=[s for s in secs if b[s['o']:s['o']+8].rstrip(b'\0')==b'.text'][0]
    va2file=lambda va: va-imgbase-text['rva']+text['rptr']
    align=lambda x,a:(x+a-1)//a*a
    DIGIT_VA=0x22eac; fo=va2file(DIGIT_VA)
    assert b[fo:fo+4]==bytes.fromhex("80ffbd27"), b[fo:fo+4].hex()
    cave_rva=align(max(s['rva']+s['vsize'] for s in secs), sectalign)
    cave_va=imgbase+cave_rva; cave_fo=align(len(b),filealign)
    while len(b)<cave_fo: b.append(0)
    I=lambda x:struct.pack("<I",x&0xffffffff)
    lui=lambda rt,im:I((0xf<<26)|(rt<<16)|(im&0xffff))
    lw =lambda rt,bs,of:I((0x23<<26)|(bs<<21)|(rt<<16)|(of&0xffff))
    sw =lambda rt,bs,of:I((0x2b<<26)|(bs<<21)|(rt<<16)|(of&0xffff))
    adi=lambda rt,rs,im:I((9<<26)|(rs<<21)|(rt<<16)|(im&0xffff))
    beq=lambda rs,rt,of:I((4<<26)|(rs<<21)|(rt<<16)|(of&0xffff))
    jal=lambda t:I((3<<26)|((t>>2)&0x3ffffff))
    jj =lambda t:I((2<<26)|((t>>2)&0x3ffffff))
    N=I(0); T0,T1,SP,RA,A0,A1=8,9,29,31,4,5; UNLOCK=0x5257c
    code=b"".join([lui(T0,8),lw(T1,T0,-0x515c),beq(T1,0,11),N,
        adi(SP,SP,-0x10),sw(RA,SP,0),sw(A0,SP,4),sw(A1,SP,8),jal(UNLOCK),N,
        lw(RA,SP,0),lw(A0,SP,4),lw(A1,SP,8),adi(SP,SP,0x10),
        adi(SP,SP,-0x80),jj(DIGIT_VA+8),N])
    b[cave_fo:cave_fo+len(code)]=code
    raw=align(len(code),filealign)
    while len(b)<cave_fo+raw: b.append(0)
    hdr=sects_o+nsec*40
    assert hdr+40<=min(s['rptr'] for s in secs if s['rptr']>0)
    struct.pack_into("<8sIIIIIIHHI",b,hdr,b".patch",len(code),cave_rva,raw,cave_fo,0,0,0,0,0x60000020)
    struct.pack_into("<H",b,pe+6,nsec+1)
    struct.pack_into("<I",b,sizeimg_o,align(cave_rva+len(code),sectalign))
    b[fo:fo+4]=jj(cave_va)
    return bytes(b)

def add_explorer_cave(v):
    """BACKUP CE-desktop launcher, independent of Abraham's Loading-Fail combo.
    Repurpose the dead keypad code <explorer-code> ('Explorer Mode', a no-op on this firmware:
    its action @0x224c0 calls an uninitialised .data fnptr) so that entering it instead
    calls CreateProcessW(L"\\Windows\\explorer.exe"). Reachable through the working Test
    Mode keypad. Appends a 2nd exec section .patch2 and redirects <explorer-code>'s action into
    it; the cave returns to the handler's normal tail (0x22b9c). Run add_okbtn_cave first."""
    b=bytearray(v)
    u16=lambda o:struct.unpack_from("<H",b,o)[0]; u32=lambda o:struct.unpack_from("<I",b,o)[0]
    pe=u32(0x3c); nsec=u16(pe+6); osz=u16(pe+20); opt=pe+24
    imgbase=u32(opt+28); sectalign=u32(opt+32); filealign=u32(opt+36)
    sizeimg_o=opt+56; sects_o=opt+osz
    secs=[dict(o=sects_o+i*40, vsize=u32(sects_o+i*40+8), rva=u32(sects_o+i*40+12),
               rsz=u32(sects_o+i*40+16), rptr=u32(sects_o+i*40+20)) for i in range(nsec)]
    text=[s for s in secs if b[s['o']:s['o']+8].rstrip(b'\0')==b'.text'][0]
    va2file=lambda va: va-imgbase-text['rva']+text['rptr']
    align=lambda x,a:(x+a-1)//a*a
    RED_VA=0x224c0; rfo=va2file(RED_VA)
    assert b[rfo:rfo+4]==bytes.fromhex("0700083c"), b[rfo:rfo+4].hex()      # lui t0,0x7
    assert b[rfo+4:rfo+8]==bytes.fromhex("1492088d"), b[rfo+4:rfo+8].hex()  # lw t0,-28140(t0)
    cave_rva=align(max(s['rva']+s['vsize'] for s in secs), sectalign)
    cave_va=imgbase+cave_rva; cave_fo=align(len(b),filealign)
    while len(b)<cave_fo: b.append(0)
    I=lambda x:struct.pack("<I",x&0xffffffff)
    lui=lambda rt,im:I((0xf<<26)|(rt<<16)|(im&0xffff))
    sw =lambda rt,bs,of:I((0x2b<<26)|(bs<<21)|(rt<<16)|(of&0xffff))
    adi=lambda rt,rs,im:I((9<<26)|(rs<<21)|(rt<<16)|(im&0xffff))
    jal=lambda t:I((3<<26)|((t>>2)&0x3ffffff))
    jj =lambda t:I((2<<26)|((t>>2)&0x3ffffff))
    N=I(0); T0,SP,A0,A1,A2,A3=8,29,4,5,6,7; CPW=0x560ac; TAIL=0x22b9c
    STR_OFF=0x58                                   # 22 instructions before the string
    strva=cave_va+STR_OFF; hi=(strva>>16)&0xffff; lo=strva&0xffff
    if lo&0x8000: hi=(hi+1)&0xffff
    code=b"".join([adi(SP,SP,-0x50),
        sw(0,SP,0x30),sw(0,SP,0x34),sw(0,SP,0x38),sw(0,SP,0x3c),           # zero PROCESS_INFORMATION
        sw(0,SP,0x10),sw(0,SP,0x14),sw(0,SP,0x18),sw(0,SP,0x1c),sw(0,SP,0x20), # args5-9 = 0/NULL
        adi(T0,SP,0x30),sw(T0,SP,0x24),                                    # arg10 = &pi
        lui(A0,hi),adi(A0,A0,lo),                                          # a0 = &L"\Windows\explorer.exe"
        adi(A1,0,0),adi(A2,0,0),adi(A3,0,0),                               # a1=cmdline NULL, a2=a3=0
        jal(CPW),N, adi(SP,SP,0x50), jj(TAIL),N])
    assert len(code)==STR_OFF, len(code)
    code+=("\\Windows\\explorer.exe\0").encode("utf-16-le")
    b[cave_fo:cave_fo+len(code)]=code
    raw=align(len(code),filealign)
    while len(b)<cave_fo+raw: b.append(0)
    hdr=sects_o+nsec*40
    assert hdr+40<=min(s['rptr'] for s in secs if s['rptr']>0)
    struct.pack_into("<8sIIIIIIHHI",b,hdr,b".patch2",len(code),cave_rva,raw,cave_fo,0,0,0,0,0x60000020)
    struct.pack_into("<H",b,pe+6,nsec+1)
    struct.pack_into("<I",b,sizeimg_o,align(cave_rva+len(code),sectalign))
    b[rfo:rfo+4]=jj(cave_va)                       # <explorer-code> action -> explorer cave
    b[rfo+4:rfo+8]=N                               # its delay slot -> nop
    return bytes(b)

def build_new_raw(z):
    out={}
    # ---- vulcan.exe: (1) password/display gate flag -> 0  (2) splash "OKAY!" check -> nop (tap->keypad) ----
    v=bytearray(z.read("Storage Card/System/vulcan.exe"))
    assert v[0x5efd4:0x5efd4+4]==b'\xff\xff\xff\xff', v[0x5efd4:0x5efd4+4].hex()
    v[0x5efd4:0x5efd4+4]=b'\x00\x00\x00\x00'                       # DAT_000705d4 unlock
    assert v[0x2ee90:0x2ee94]==bytes.fromhex("e4ff4014"), v[0x2ee90:0x2ee94].hex()
    v[0x2ee90:0x2ee94]=b'\x00\x00\x00\x00'                         # OKAY check nop: tap -> keypad
    vv=add_okbtn_cave(bytes(v))                                      # +OK-enable cave (5.2.11)
    out["Storage Card/System/vulcan.exe"]=add_explorer_cave(vv)      # +Explorer-launch cave on code <explorer-code> (5.2.12)
    # ---- kronos.exe: left STOCK. The old long-INFO "engineer flag" shim was REMOVED (2026-12-28):
    #      it was built off a stale 2015 kronos.map and actually overwrote LIVE OnKeyDisplay code
    #      (breaks the Display hard key) and set the XM option flag (0xa9c8c), not an engineer flag.
    #      Test Mode (<engineering-code>) + Explorer (<explorer-code>) are 100% vulcan-local (OK-enable via vulcan
    #      MSG_PasswordScreenUnlock -> EnableOKBtn; no kronos flag read) -> no kronos patch needed.
    #      Verified: re_work/kronos_re/testmode_shim_verdict.py (stock kronos has no shim; vulcan
    #      caves byte-match) + prior on-unit 5.2.11/5.2.12 entry. [CONFIRMED static+EMU]
    # ---- CmnVersion.dll version + DATC skin BMPs ----
    c=bytearray(z.read("Storage Card/System/CmnVersion.dll"))
    old="5.2.22(FS-KOR1)".encode('utf-16le'); new=VSTR.encode('utf-16le')
    i=bytes(c).find(old); assert i>=0 and bytes(c).find(old,i+1)==-1; c[i:i+len(old)]=new
    out["Storage Card/System/CmnVersion.dll"]=bytes(c)
    for n in BMPS: out[n]=open(EXD+n,'rb').read()
    # ---- typhon.exe: replace the DMB source app with cpview (kronos slot citizen "typhon"/idx5) ----
    #      KOR trim has DMB but the user doesn't use it (service EOL); taking slot 0x05 inherits its
    #      full source / SHOW-HIDE / AV-order wiring -> the "DMB" source entry becomes the CarPlay viewer.
    if not RECOVER:
        cp=open(CPVIEW_TYPHON,'rb').read()
        for n,f in (('cpdec.dll','../app/cpdec/out/cpdec.dll'),('cpusbd.dll','../app/cpusbd/out/cpusbd.dll'),('MatMessage.dll','../tools/cphook/out/MatMessage.dll')):
            assert open(os.path.join(HERE,f),'rb').read() in cp, n+' is not inside cpview: build cpdec first, then run build.bat again'
        out["Storage Card/System/typhon.exe"]=cp
    else:
        print("  RECOVER: keeping STOCK typhon.exe (no cpview), version",VSTR)
    return out

def main(write=False):
    fsz=os.path.getsize(LGU_IN)
    cmap=R.central_offsets(LGU_IN)
    ents=sorted(((n,)+cmap[n] for n in cmap),key=lambda t:t[2])  # (name,cdoff,lho,csize,method,flag)
    n2i={t[0]:i for i,t in enumerate(ents)}; lhos=[t[2] for t in ents]
    fh=open(LGU_IN,'rb'); nent,cdsz,cdoff=R._find_eocd(fh,fsz)
    def rp(off,n): fh.seek(off); return R.xor_body(fh.read(n),off)
    cd=rp(ZB+cdoff,cdsz)
    eraw=rp(ZB+cdoff+cdsz,fsz-(ZB+cdoff+cdsz)); eocd=bytearray(eraw[eraw.find(b"PK\x05\x06"):])
    z=R.open_zip(LGU_IN); new_raw=build_new_raw(z); PATCH=set(new_raw)
    DROP=set() if KEEP_MAP else set(n for n in cmap if n.startswith(DROP_PREFIX))
    print(f"drop {len(DROP)} map entries; patch {len(PATCH)}; keep {len(cmap)-len(DROP)}")
    for n in PATCH:  # full rebuild writes correct usize/csize/crc -> growth allowed
        _,lho,csize,method,flag=cmap[n]; lh=rp(ZB+lho,30); usize=struct.unpack_from("<I",lh,22)[0]
        d=len(new_raw[n])-usize
        if d: print(f"  resize {n}: {usize} -> {len(new_raw[n])} ({d:+d})")

    # patched local records
    patched={}
    for n in PATCH:
        idx=n2i[n]; lho=ents[idx][2]; method=ents[idx][4]; flag=ents[idx][5]
        lh=rp(ZB+lho,30); nlen=struct.unpack_from("<H",lh,26)[0]; elen=struct.unpack_from("<H",lh,28)[0]
        dostime=struct.unpack_from("<H",lh,10)[0]; full_lh=bytearray(rp(ZB+lho,30+nlen+elen))
        raw=new_raw[n]; crc=zlib.crc32(raw)&0xffffffff
        if method==8:
            co=zlib.compressobj(9,zlib.DEFLATED,-15); comp=co.compress(raw)+co.flush()
        elif method==0:
            comp=raw
        else:
            raise SystemExit(f"{n}: method {method} unsupported")
        blob=R.zc_encrypt_entry(comp,crc,flag,dostime); ncs=len(blob)
        struct.pack_into("<I",full_lh,14,crc); struct.pack_into("<I",full_lh,18,ncs)
        struct.pack_into("<I",full_lh,22,len(raw))          # uncompressed size (allow growth)
        patched[n]=(bytes(full_lh)+blob,crc,ncs,len(raw))

    split_idx=min([n2i[n] for n in PATCH]+[n2i[n] for n in DROP])  # earliest changed
    split_lho=lhos[split_idx]; split_fileoff=ZB+split_lho
    print(f"verbatim head: entries #0..#{split_idx-1}  [0x400,{split_fileoff:#x})")

    new_lho={}
    # head entries keep original offsets
    for i in range(0,split_idx):
        new_lho[ents[i][0]]=lhos[i]
    tail=bytearray(); cur=split_lho
    for i in range(split_idx,len(ents)):
        name=ents[i][0]; lho=lhos[i]; end=lhos[i+1] if i+1<len(ents) else cdoff
        if name in DROP: continue
        rec=patched[name][0] if name in patched else rp(ZB+lho,end-lho)
        new_lho[name]=cur; tail+=rec; cur+=len(rec)
    added=bytearray()                        # CD records of the added files
    rec0=next(bytes(cd[o:o+46]) for o in [cmap[ADD_LIKE][0]-(ZB+cdoff)])
    for name,path in ADD.items():
        assert name.lower() not in (n.lower() for n in cmap), name
        raw=open(path,'rb').read(); crc=zlib.crc32(raw)&0xffffffff; nm=name.encode('latin1')
        lh=bytearray(rp(ZB+cmap[ADD_LIKE][1],30)); flag,method,dostime=struct.unpack_from("<HHH",lh,6)
        assert method==8 and flag==1,(method,flag)
        co=zlib.compressobj(9,zlib.DEFLATED,-15); blob=R.zc_encrypt_entry(co.compress(raw)+co.flush(),crc,flag,dostime)
        struct.pack_into("<IIIHH",lh,14,crc,len(blob),len(raw),len(nm),0)
        c=bytearray(rec0); struct.pack_into("<IIIHHH",c,16,crc,len(blob),len(raw),len(nm),0,0); struct.pack_into("<I",c,42,cur)
        rec=bytes(lh)+nm+blob; tail+=rec; cur+=len(rec); added+=c+nm
        print(f"  add {name}: {len(raw)} bytes, last in the package")
    new_cdoff=cur
    # rebuild CD (drop map records)
    ncd=bytearray(); i=0; kept=0
    while i+46<=len(cd) and cd[i:i+4]==b"PK\x01\x02":
        nlen=struct.unpack_from("<H",cd,i+28)[0]; elen=struct.unpack_from("<H",cd,i+30)[0]; clen=struct.unpack_from("<H",cd,i+32)[0]
        rec=bytearray(cd[i:i+46+nlen+elen+clen]); nm=bytes(cd[i+46:i+46+nlen]).decode('latin1')
        i+=46+nlen+elen+clen
        if nm in DROP: continue
        struct.pack_into("<I",rec,42,new_lho[nm])
        if nm in patched:
            _,crc,ncs,us=patched[nm]; struct.pack_into("<I",rec,16,crc); struct.pack_into("<I",rec,20,ncs)
            struct.pack_into("<I",rec,24,us)                # CD uncompressed size (allow growth)
        ncd+=rec; kept+=1
    ncd+=added; kept+=len(ADD)
    tail+=ncd
    struct.pack_into("<H",eocd,8,kept); struct.pack_into("<H",eocd,10,kept)
    struct.pack_into("<I",eocd,12,len(ncd)); struct.pack_into("<I",eocd,16,new_cdoff)
    tail+=eocd
    new_fsz=split_fileoff+len(tail)
    assert new_fsz<1<<32, 'too big for the header and for a FAT32 stick'
    print(f"kept CD records={kept} new_cdoff={new_cdoff:#x} new filesize={new_fsz} (~{new_fsz/1e6:.1f} MB)")

    if not write:
        for n,(rec,crc,ncs,us) in patched.items():
            lh=rec[:30]; nlen=struct.unpack_from("<H",lh,26)[0]; elen=struct.unpack_from("<H",lh,28)[0]
            method=struct.unpack_from("<H",lh,8)[0]; blob=rec[30+nlen+elen:30+nlen+elen+ncs]
            data,_=R.zc_decrypt_entry(blob); raw=zlib.decompress(data,-15) if method==8 else data
            assert (zlib.crc32(raw)&0xffffffff)==crc and raw==new_raw[n], n
        print("DRY OK. add --write to produce",LGU_OUT); return

    with open(LGU_IN,'rb') as fi, open(LGU_OUT,'wb') as fo:
        rem=split_fileoff
        while rem>0:
            ch=fi.read(min(1<<24,rem))
            if not ch:break
            fo.write(ch); rem-=len(ch)
        fo.write(R.xor_body(bytes(tail),split_fileoff))
    with open(LGU_OUT,'r+b') as fo:
        v=VSTR.encode('utf-16le'); fo.seek(0x260); fo.write(v+b"\x00\x00"); fo.write(b"\x00"*(0x40-len(v)-2))
        fo.seek(0,2); real=fo.tell(); fo.seek(0x0c); fo.write(struct.pack("<I",real))
        fo.seek(ZB); c=0
        while True:
            ch=fo.read(1<<24)
            if not ch:break
            c=zlib.crc32(ch,c)
        c&=0xffffffff; fo.seek(0x18); fo.write(struct.pack("<I",c))
    print(f"WROTE {LGU_OUT} size={real} bodyCRC={c:#010x}")

if __name__=="__main__":
    main(write=("--write" in sys.argv))
