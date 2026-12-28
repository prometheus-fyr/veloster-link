# -*- coding: utf-8 -*-
"""Veloster LG nav upgrade.lgu repack library.
Two layers: outer XOR-1024 keystream (Abraham.exe@0xbd854) + inner ZipCrypto (pw I_LOVE_LG^^).
Integrity: CRC32 of body(0x400..EOF) at header 0x18. No MD5, no RSA signature."""
import struct,io,zipfile,zlib,os,sys

ABRAHAM = os.environ.get("LGU_ABRAHAM", "Abraham.exe")  # LG updater binary; NOT included - set LGU_ABRAHAM to its path
PW = b"I_LOVE_LG^^"
ZB = 0x400  # body/zip base offset in the .lgu file

def load_keystream(abraham=ABRAHAM):
    (os.path.exists(abraham) or sys.exit("LGU_ABRAHAM: set this env var to the path of Abraham.exe (the LG updater binary; NOT included in this repo)")); b=open(abraham,'rb').read();u32=lambda o:struct.unpack_from("<I",b,o)[0];u16=lambda o:struct.unpack_from("<H",b,o)[0]
    pe=u32(0x3c);opt=pe+24;imgbase=u32(opt+28);nsec=u16(pe+6);osize=u16(pe+20);st=opt+osize
    secs=[(b[st+i*40:st+i*40+8].rstrip(b'\0').decode('latin1'),u32(st+i*40+12),u32(st+i*40+8),u32(st+i*40+20),u32(st+i*40+16)) for i in range(nsec)]
    def v2o(va):
        for nm,rva,vs,ra,rs in secs:
            if imgbase+rva<=va<imgbase+rva+max(vs,rs):return ra+(va-imgbase-rva)
    return b[v2o(0xbd854):v2o(0xbd854)+0x400]
KS = load_keystream()

def xor_body(data, file_off):
    """XOR (en/decrypt, symmetric) `data` that lives at absolute file offset file_off (>=0x400)."""
    base=file_off-ZB
    return bytes(data[i]^KS[(base+i)&0x3ff] for i in range(len(data)))

# ---- ZipCrypto (traditional PKWARE) ----
_CRCTAB=[0]*256
for n in range(256):
    c=n
    for _ in range(8): c=(0xedb88320^(c>>1)) if (c&1) else (c>>1)
    _CRCTAB[n]=c
def _crc32b(crc,ch): return _CRCTAB[(crc^ch)&0xff]^(crc>>8)
class ZipCrypto:
    def __init__(self,pw):
        self.k=[0x12345678,0x23456789,0x34567890]
        for c in pw: self._upd(c)
    def _upd(self,c):
        self.k[0]=_crc32b(self.k[0],c)&0xffffffff
        self.k[1]=(self.k[1]+(self.k[0]&0xff))&0xffffffff
        self.k[1]=(self.k[1]*134775813+1)&0xffffffff
        self.k[2]=_crc32b(self.k[2],(self.k[1]>>24)&0xff)&0xffffffff
    def _db(self):
        t=(self.k[2]|2)&0xffff
        return ((t*(t^1))>>8)&0xff
    def dec(self,data):
        out=bytearray(len(data))
        for i,c in enumerate(data):
            p=c^self._db(); self._upd(p); out[i]=p
        return bytes(out)
    def enc(self,data):
        out=bytearray(len(data))
        for i,p in enumerate(data):
            out[i]=p^self._db(); self._upd(p)
        return bytes(out)

def zc_decrypt_entry(blob, check=None):
    """blob = 12-byte enc header + ciphertext. Returns plaintext (data after header)."""
    z=ZipCrypto(PW); hdr=z.dec(blob[:12]); data=z.dec(blob[12:]); return data,hdr
def zc_encrypt_entry(plain, crc32, flag, dostime):
    """Build 12-byte header (check byte matches new crc/time) + encrypted plaintext."""
    import random
    z=ZipCrypto(PW)
    hdr=bytearray(random.getrandbits(8) for _ in range(12))
    if flag & 0x08: hdr[11]=(dostime>>8)&0xff
    else:           hdr[11]=(crc32>>24)&0xff
    ehdr=z.enc(bytes(hdr)); edata=z.enc(plain)
    return ehdr+edata

# ---- ZIP-level access via outer-decrypt wrapper ----
class XorZip(io.RawIOBase):
    def __init__(s,path): s.f=open(path,'rb'); s.f.seek(0,2); s.size=s.f.tell()-ZB; s.pos=0
    def readable(s):return True
    def seekable(s):return True
    def tell(s):return s.pos
    def seek(s,o,w=0): s.pos=o if w==0 else (s.pos+o if w==1 else s.size+o); return s.pos
    def readinto(s,bb):
        s.f.seek(ZB+s.pos); d=s.f.read(len(bb)); p=s.pos
        bb[:len(d)]=bytes(d[i]^KS[(p+i)&0x3ff] for i in range(len(d))); s.pos+=len(d); return len(d)

def open_zip(lgu): 
    z=zipfile.ZipFile(XorZip(lgu)); z.setpassword(PW); return z

# ---- central directory mapping ----
def _find_eocd(f, fsz):
    tail=max(ZB, fsz-65536); f.seek(tail); raw=f.read(fsz-tail)
    dec=xor_body(raw,tail); i=dec.rfind(b"PK\x05\x06")
    if i<0: raise RuntimeError("EOCD not found")
    eo=dec[i:]; nent=struct.unpack_from("<H",eo,10)[0]; cdsz=struct.unpack_from("<I",eo,12)[0]; cdoff=struct.unpack_from("<I",eo,16)[0]
    return nent,cdsz,cdoff
def central_offsets(lgu):
    """Return {name: (central_file_offset, local_header_offset, csize, method, flag)} ."""
    f=open(lgu,'rb'); fsz=os.path.getsize(lgu)
    nent,cdsz,cdoff=_find_eocd(f,fsz)
    f.seek(ZB+cdoff); cd=xor_body(f.read(cdsz),ZB+cdoff)
    out={}; i=0
    while i+46<=len(cd) and cd[i:i+4]==b"PK\x01\x02":
        flag=struct.unpack_from("<H",cd,i+8)[0]; method=struct.unpack_from("<H",cd,i+10)[0]
        csize=struct.unpack_from("<I",cd,i+20)[0]
        nlen=struct.unpack_from("<H",cd,i+28)[0]; elen=struct.unpack_from("<H",cd,i+30)[0]; clen=struct.unpack_from("<H",cd,i+32)[0]
        lho=struct.unpack_from("<I",cd,i+42)[0]
        name=cd[i+46:i+46+nlen].decode('latin1')
        out[name]=(ZB+cdoff+i, lho, csize, method, flag)
        i+=46+nlen+elen+clen
    return out

def patch_region(fh, file_off, plain_bytes):
    """Write plain_bytes (ZIP-level) at absolute file_off, applying outer XOR."""
    fh.seek(file_off); fh.write(xor_body(plain_bytes, file_off))

def repack(lgu_in, lgu_out, mods, bump_version=None, progress=print):
    """mods = {entry_name: new_bytes}. new_bytes length MUST equal original uncompressed size
    for STORE entries (keeps csize/offsets). Rebuilds CRC32 header."""
    import shutil
    progress("copying %s -> %s ..."%(lgu_in,lgu_out))
    shutil.copyfile(lgu_in,lgu_out)
    cmap=central_offsets(lgu_in)
    fh=open(lgu_out,'r+b')
    for name,new in mods.items():
        key=name.replace('/', '\\') if name.replace('/','\\') in cmap else name
        if key not in cmap: key=name
        cdoff,lho,csize,method,flag=cmap[key]
        if method!=0: raise RuntimeError("entry %s is not STORE (method %d); deflate repack not yet supported"%(name,method))
        # read local header to find data offset
        fh.seek(ZB+lho); lh=xor_body(fh.read(30),ZB+lho)
        nlen=struct.unpack_from("<H",lh,26)[0]; elen=struct.unpack_from("<H",lh,28)[0]
        data_off=ZB+lho+30+nlen+elen; dostime=struct.unpack_from("<H",lh,10)[0]
        usize=struct.unpack_from("<I",lh,22)[0]
        if len(new)!=usize: raise RuntimeError("%s: new len %d != orig usize %d (must match for in-place)"%(name,len(new),usize))
        crc=zlib.crc32(new)&0xffffffff
        blob=zc_encrypt_entry(new,crc,flag,dostime)
        assert len(blob)==csize,(len(blob),csize)
        patch_region(fh,data_off,blob)                    # entry data
        patch_region(fh,ZB+lho+14,struct.pack("<I",crc))  # local header CRC
        patch_region(fh,cdoff+16,struct.pack("<I",crc))   # central dir CRC
        progress("  patched %s  newCRC=%#x"%(name,crc))
    if bump_version:
        # version string at header 0x260 (UTF-16LE) e.g. "5.2.99(FS-KOR1)"
        v=bump_version.encode('utf-16-le')
        fh.seek(0x260); cur=fh.read(0x40)
        fh.seek(0x260); fh.write(v+b"\x00\x00"); fh.seek(0x260+len(v)+2); fh.write(b"\x00"*(0x40-len(v)-2))
        progress("  bumped version @0x260 -> %r"%bump_version)
    fh.flush()
    # recompute body CRC32 over 0x400..EOF and write at 0x18
    progress("recomputing body CRC32 ...")
    fh.seek(ZB); c=0
    while True:
        chunk=fh.read(1<<22)
        if not chunk: break
        c=zlib.crc32(chunk,c)
    c&=0xffffffff
    fh.seek(0x18); fh.write(struct.pack("<I",c))
    fh.close()
    progress("DONE. new body CRC32=%#x written at header 0x18"%c)
    return c
