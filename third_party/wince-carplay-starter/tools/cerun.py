#!/usr/bin/env python3
"""cerun.py - runs a Windows CE program for MIPS on your computer, to catch the simple mistakes before you walk to the car.

  cerun.py build/hello.exe
  cerun.py build/window.exe --tap 400,200@1000 --tap 400,380@3000 --png build/window.png

  --tap X,Y@MS    a finger on the screen after MS milliseconds (more than one is fine)
  --png FILE      saves what the program drew last
  --screen WxH    size of the screen (default 800x480)
  --seconds N     gives up after N seconds (default 60)
  --quiet         only the program's own output

The processor is real (Unicorn emulator), Windows CE is not: about 100 of its functions are imitated here in Python, just enough for the
samples. Whatever is missing gets named and returns 0; add a method api_Name to teach it more. The program sees its folder as \\USB\\app\\ and
may only read and write there. Timing means nothing in here, and a program that works here can still fail on the real unit. The other way
round it is worth more: what crashes here will crash there."""
import argparse
import os
import struct
import sys
import time

from unicorn import UC_ARCH_MIPS, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED, UC_MODE_LITTLE_ENDIAN, UC_MODE_MIPS32, Uc, UcError
from unicorn.mips_const import UC_MIPS_REG_0, UC_MIPS_REG_HI, UC_MIPS_REG_LO, UC_MIPS_REG_PC

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
R = [UC_MIPS_REG_0 + i for i in range(32)]
SAVED = R[1:] + [UC_MIPS_REG_HI, UC_MIPS_REG_LO]
HEAP, HEAP_SIZE, STACKS, STACK_SIZE, STUBS = 0x04000000, 0x08000000, 0x30000000, 0x40000, 0x7F000000
CALL_BACK, THREAD_END = STUBS + 0xF000, STUBS + 0xF010
GUEST = "\\USB\\app\\"
ERR = 0xFFFFFFFF


class Wait:
    """an API function returns this when its thread has to wait: for a time, for an object, or both"""
    def __init__(self, ms=None, obj=None, value=0):
        self.ms, self.obj, self.value = ms, obj, value


class Call:
    """or this when the program's own code has to run first. value: what the API function returns afterwards (None: what that code returned)"""
    def __init__(self, addr, *args, value=None):
        self.addr, self.args, self.value = addr, args, value


class Thread:
    def __init__(self, n, pc, arg, sp):
        self.n, self.pc, self.regs, self.frames, self.until, self.obj, self.done, self.wait_value = n, pc, [0] * len(SAVED), [], None, None, False, 0
        self.regs[3], self.regs[28], self.regs[30] = arg, sp, THREAD_END              # $a0, $sp, $ra


class Event:
    def __init__(self, manual, state):
        self.manual, self.state = manual, state


class Module:
    """a PE file in memory, moved to where there is room"""
    def __init__(self, emu, path, base=None):
        d = open(path, "rb").read()
        pe = struct.unpack_from("<I", d, 0x3C)[0]
        if d[pe:pe + 4] != b"PE\0\0" or struct.unpack_from("<H", d, pe + 4)[0] != 0x166:
            raise SystemExit("%s is not a program for MIPS (tools/peinfo.py says what it is)" % path)
        nsec, opt = struct.unpack_from("<H", d, pe + 6)[0], pe + 24
        want, size = struct.unpack_from("<I", d, opt + 28)[0], struct.unpack_from("<I", d, opt + 56)[0]
        dirs = [struct.unpack_from("<II", d, opt + 96 + 8 * i) for i in range(16)]
        f, so = bytearray(size), opt + struct.unpack_from("<H", d, pe + 20)[0]
        for i in range(nsec):
            _n, vs, va, rs, ro = struct.unpack_from("<8sIIII", d, so + 40 * i)
            f[va:va + min(rs, vs)] = d[ro:ro + min(rs, vs)]
        self.path, self.base, self.entry, self.exports = path, base or want, struct.unpack_from("<I", d, opt + 16)[0], {}
        if self.base != want:
            self.move(f, dirs[5], self.base - want)
        at = dirs[1][0]
        while at:                                                                   # imports
            names, _t, _c, dll, iat = struct.unpack_from("<IIIII", f, at)
            if not dll:
                break
            dll, k = f[dll:f.index(b"\0", dll)].decode().lower(), 0
            while (v := struct.unpack_from("<I", f, (names or iat) + 4 * k)[0]) != 0:
                name = emu.ordinals(dll).get(v & 0xFFFF, "%s number %d" % (dll, v & 0xFFFF)) if v >> 31 else f[v + 2:f.index(b"\0", v + 2)].decode()
                struct.pack_into("<I", f, iat + 4 * k, emu.stub(name))
                k += 1
            at += 20
        if dirs[0][0]:                                                              # exports
            _b, _f, n, af, an, ao = struct.unpack_from("<IIIIII", f, dirs[0][0] + 16)
            for i in range(n):
                p = struct.unpack_from("<I", f, an + 4 * i)[0]
                o = struct.unpack_from("<H", f, ao + 2 * i)[0]
                self.exports[f[p:f.index(b"\0", p)].decode()] = self.base + struct.unpack_from("<I", f, af + 4 * o)[0]
        emu.mu.mem_map(self.base, (size + 0xFFF) & ~0xFFF)
        emu.mu.mem_write(self.base, bytes(f))

    @staticmethod
    def move(f, table, d):
        at, end = table[0], table[0] + table[1]
        while at < end:
            page, blk = struct.unpack_from("<II", f, at)
            if not blk:
                break
            e, i = struct.unpack_from("<%dH" % ((blk - 8) // 2), f, at + 8), 0
            while i < len(e):
                ty, o = e[i] >> 12, page + (e[i] & 0xFFF)
                w = struct.unpack_from("<I", f, o)[0] if ty else 0
                if ty == 3:
                    w += d
                elif ty == 2:
                    w = w & 0xFFFF0000 | (w + d) & 0xFFFF
                elif ty == 4:                                                       # upper half, the next entry holds the lower one
                    i += 1
                    lo = e[i] - 0x10000 if e[i] & 0x8000 else e[i]
                    w = w & 0xFFFF0000 | (((w & 0xFFFF) << 16) + lo + d + 0x8000 & ERR) >> 16
                elif ty == 5:
                    w = w & 0xFC000000 | (((w & 0x3FFFFFF) << 2) + d) >> 2 & 0x3FFFFFF
                if ty:
                    struct.pack_into("<I", f, o, w & ERR)
                i += 1
            at += blk


class Emu:
    def __init__(self, exe, screen=(800, 480), taps=(), quiet=False):
        self.mu = Uc(UC_ARCH_MIPS, UC_MODE_MIPS32 + UC_MODE_LITTLE_ENDIAN)
        self.quiet, self.folder, self.exe = quiet, os.path.dirname(os.path.abspath(exe)), os.path.basename(exe)
        self.stubs, self.stub_at, self.lists, self.missing = {}, {}, {}, set()
        self.mu.mem_map(STUBS, 0x10000)
        self.mu.mem_map(HEAP, HEAP_SIZE)
        for a in (CALL_BACK, THREAD_END):
            self.mu.mem_write(a, struct.pack("<II", 0x03E00008, 0))
        self.heap, self.skipped, self.t0, self.exit_code, self.error = HEAP, 0.0, time.monotonic(), None, 0
        self.threads, self.cur, self.action, self.bad = [], None, None, None
        self.handles, self.next_handle, self.modules = {}, 0x1000, {}
        self.classes, self.windows, self.posted, self.taps = {}, {}, [], sorted(taps)
        self.size, self.screen, self.shot = screen, None, None
        self.mu.hook_add(UC_HOOK_CODE, self.on_stub, begin=STUBS, end=STUBS + 0xFFFF)
        self.mu.hook_add(UC_HOOK_MEM_UNMAPPED, self.on_bad)
        self.main = Module(self, exe)
        cmd = self.alloc(4)
        t = self.thread(self.main.base + self.main.entry, self.main.base)
        t.regs[4], t.regs[5], t.regs[6] = 0, cmd, 5

    # ---------------------------------------------------------------- memory and helpers
    def rd(self, a, n): return bytes(self.mu.mem_read(a, n)) if n else b""
    def wr(self, a, b): self.mu.mem_write(a, bytes(b))
    def r32(self, a): return struct.unpack("<I", self.mu.mem_read(a, 4))[0]
    def w32(self, a, *v): self.mu.mem_write(a, struct.pack("<%dI" % len(v), *[x & ERR for x in v]))
    def say(self, *s): None if self.quiet else print("  ", *s)
    def now(self): return (time.monotonic() - self.t0) * 1000 + self.skipped                  # ms: real time plus everything we did not wait for

    def alloc(self, n):
        a, self.heap = self.heap, (self.heap + max(n, 1) + 0xFFF & ~0xFFF if n >= 0x1000 else self.heap + max(n, 1) + 31 & ~31)
        if self.heap > HEAP + HEAP_SIZE:
            raise SystemExit("the program asked for more than %d MB" % (HEAP_SIZE >> 20))
        return a

    def wstr(self, p):
        b = bytearray()
        while p and (c := self.rd(p, 2)) != b"\0\0":
            b += c
            p += 2
        return b.decode("utf-16-le", "replace")

    def put(self, p, s): self.wr(p, s.encode("utf-16-le") + b"\0\0")

    def handle(self, x):
        self.next_handle += 4
        self.handles[self.next_handle] = x
        return self.next_handle

    def ordinals(self, dll):
        if dll not in self.lists:
            p = os.path.join(ROOT, "ordinals", dll + ".txt")
            self.lists[dll] = {int(x[0]): x[1].strip() for x in (l.split("\t") for l in open(p) if l[:1].isdigit())} if os.path.exists(p) else {}
        return self.lists[dll]

    def stub(self, name):
        if name not in self.stub_at:
            a = self.stub_at[name] = STUBS + 8 * (len(self.stub_at) + 1)
            self.stubs[a] = name
            self.mu.mem_write(a, struct.pack("<II", 0x03E00008, 0))                 # jr $ra
        return self.stub_at[name]

    def thread(self, pc, arg):
        n = len(self.threads)
        self.mu.mem_map(STACKS + n * STACK_SIZE * 2, STACK_SIZE)
        t = Thread(n, pc, arg, STACKS + n * STACK_SIZE * 2 + STACK_SIZE - 0x100)
        self.threads.append(t)
        return t

    # ---------------------------------------------------------------- running
    def on_bad(self, mu, kind, addr, size, value, _u):
        self.bad = addr
        return False

    def on_stub(self, mu, addr, size, _u):
        if addr in (CALL_BACK, THREAD_END):
            self.action = addr
            mu.emu_stop()
            return
        name = self.stubs.get(addr)
        if not name:
            return
        f = getattr(self, "api_" + name, None)
        if not f:
            if name not in self.missing:
                self.missing.add(name)
                print("   not imitated here, returns 0:", name)
            r = 0
        else:
            r = f(lambda i: mu.reg_read(R[4 + i]) if i < 4 else self.r32(mu.reg_read(R[29]) + 4 * i))
        if isinstance(r, (Wait, Call)) or self.exit_code is not None:
            self.action = r
            mu.emu_stop()
        else:
            mu.reg_write(R[2], (r or 0) & ERR)

    def ready(self, t):
        if t.done:
            return False
        if t.obj is None and t.until is None:
            return True
        o = t.obj
        if isinstance(o, Event) and o.state:
            o.state = o.manual
            t.wait_value = 0
        elif isinstance(o, Thread) and o.done:
            t.wait_value = 0
        elif t.until is not None and self.now() >= t.until:
            t.wait_value = 0x102 if o else t.wait_value                             # WAIT_TIMEOUT
        else:
            return False
        t.obj = t.until = None
        t.regs[1] = t.wait_value                                                    # $v0
        return True

    def run(self, seconds):
        mu, stop = self.mu, time.monotonic() + seconds
        while self.exit_code is None:
            if time.monotonic() > stop:
                print("   still running after %d seconds, stopped" % seconds)
                return 124
            t = next((t for t in self.threads if self.ready(t)), None)
            if t is None:
                alive = [t.until for t in self.threads if not t.done]
                if not [u for u in alive if u is not None]:
                    print("   every thread is over or waits for ever")
                    return 125
                self.skipped += max(0.0, min(u for u in alive if u is not None) - self.now()) + 0.01      # nobody has to wait for a Sleep in here
                continue
            self.threads.remove(t)
            self.threads.append(t)                                                  # taking turns
            self.cur, self.action = t, None
            for r, v in zip(SAVED, t.regs):
                mu.reg_write(r, v)
            try:
                mu.emu_start(t.pc, STUBS + 0xFFF0, timeout=int(max(0.1, stop - time.monotonic()) * 1e6))
            except UcError as e:
                return self.crash(e)
            pc, ra = mu.reg_read(UC_MIPS_REG_PC), mu.reg_read(R[31])
            t.regs, a = [mu.reg_read(r) for r in SAVED], self.action
            if a == THREAD_END:
                t.done = True
                if t.n == 0:
                    self.exit_code = t.regs[1]
            elif a == CALL_BACK:
                t.pc, value = t.frames.pop()
                t.regs[30] = t.pc
                t.regs[28] += 32
                if value is not None:
                    t.regs[1] = value & ERR
            elif isinstance(a, Call):
                t.frames.append((ra, a.value))
                t.regs[28] -= 32                                                    # room for the arguments
                t.regs[30], t.pc = CALL_BACK, a.addr
                for i, v in enumerate(a.args):
                    t.regs[3 + i] = v & ERR
                t.regs[24] = a.addr
            elif isinstance(a, Wait):
                t.pc, t.obj, t.wait_value = ra, a.obj, a.value
                t.until = None if a.ms is None else self.now() + a.ms
            else:
                t.pc = pc                                                           # time is up, the loop above says so
        return self.exit_code

    def crash(self, e):
        mu = self.mu
        pc, ra = mu.reg_read(UC_MIPS_REG_PC), mu.reg_read(R[31])
        print("\n   CRASH: %s%s" % (e, " at address 0x%08x" % self.bad if self.bad is not None else ""))
        print("   program counter 0x%08x%s, called from 0x%08x%s" % (pc, self.where(pc), ra, self.where(ra)))
        names = "zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp fp ra".split()
        for i in range(0, 32, 8):
            print("   " + " ".join("%4s %08x" % (names[k], mu.reg_read(R[k])) for k in range(i, i + 8)))
        return 139

    def where(self, a):
        n = os.path.splitext(self.exe)[0]
        p, best = os.path.join(self.folder, "obj", n, n + ".map"), None
        for l in open(p) if os.path.exists(p) else ():
            v, name = l.split(None, 1)
            if int(v, 16) <= a and (best is None or int(v, 16) >= best[0]) and a < self.main.base + 0x1000000:
                best = int(v, 16), name.strip()
        return " (%s + 0x%x)" % (best[1], a - best[0]) if best else ""

    # ---------------------------------------------------------------- processes, threads, time
    def api_TerminateProcess(self, a): self.exit_code = a(1)
    def api_GetTickCount(self, a): return int(self.now()) + 100000
    def api_Sleep(self, a): return Wait(ms=None if a(0) == ERR else a(0))
    def api_GetLastError(self, a): return self.error
    def api_SetLastError(self, a): self.error = a(0)
    def api_OutputDebugStringW(self, a): print("   debug:", self.wstr(a(0)).rstrip())
    def api_CloseHandle(self, a): return self.close(a(0))
    def api_CeSetThreadPriority(self, a): return 1

    def close(self, h):
        f = self.handles.pop(h, None)
        if hasattr(f, "close"):
            f.close()
        return int(f is not None)

    def api_QueryPerformanceFrequency(self, a):
        self.w32(a(0), 1000000, 0)
        return 1

    def api_QueryPerformanceCounter(self, a):
        v = int(self.now() * 1000)
        self.w32(a(0), v, v >> 32)
        return 1

    def api_CreateThread(self, a):
        t = self.thread(a(2), a(3))
        if a(5):
            self.w32(a(5), t.n + 1)
        return self.handle(t)

    def api_WaitForSingleObject(self, a):
        o, ms = self.handles.get(a(0)), a(1)
        if o is None:
            return ERR
        return Wait(ms=None if ms == ERR else ms, obj=o)

    def api_CreateEventW(self, a): return self.handle(Event(a(1), a(2)))

    def api_EventModify(self, a):
        o = self.handles.get(a(0))
        if isinstance(o, Event):
            o.state = 1 if a(1) == 3 else 0
        return int(isinstance(o, Event))

    def add(self, p, d):
        v = self.r32(p) + d
        self.w32(p, v)
        return v

    def api_InterlockedIncrement(self, a): return self.add(a(0), 1)
    def api_InterlockedDecrement(self, a): return self.add(a(0), -1)

    def api_InterlockedExchange(self, a):
        v = self.r32(a(0))
        self.w32(a(0), a(1))
        return v

    def api_InitializeCriticalSection(self, a): return 0                            # threads only change when one waits, so there is nothing to guard
    api_EnterCriticalSection = api_LeaveCriticalSection = api_InitializeCriticalSection

    # ---------------------------------------------------------------- memory and system
    def api_VirtualAlloc(self, a): return self.alloc(a(1))
    def api_LocalAlloc(self, a): return self.alloc(a(1))
    def api_VirtualFree(self, a): return 1
    def api_LocalFree(self, a): return 0

    def api_memcpy(self, a):
        if a(2):
            self.wr(a(0), self.rd(a(1), a(2)))
        return a(0)

    def api_memset(self, a):
        if a(2):
            self.wr(a(0), bytes([a(1) & 255]) * a(2))
        return a(0)

    def api_GetVersionExW(self, a):
        self.w32(a(0) + 4, 6, 0, 0, 3)
        return 1

    def api_GetSystemInfo(self, a): self.wr(a(0), struct.pack("<HHIIIIIIIHH", 1, 0, 4096, 0x10000, 0x7FFFFFFF, 1, 1, 4000, 65536, 0, 0))

    def api_GlobalMemoryStatus(self, a): self.w32(a(0) + 4, 50, 256 << 20, 128 << 20, 0, 0, 1 << 30, 1 << 29)
    def api_GetSystemMetrics(self, a): return self.size[a(0)] if a(0) < 2 else 0

    def api_MessageBoxW(self, a):
        print("   message box: %s | %s" % (self.wstr(a(2)), self.wstr(a(1))))
        return Wait(ms=500, value=6 if a(3) & 15 == 4 else 1)

    # ---------------------------------------------------------------- libraries
    def api_GetModuleFileNameW(self, a):
        self.put(a(1), GUEST + self.exe)
        return len(GUEST + self.exe)

    def api_LoadLibraryW(self, a):
        n = self.wstr(a(0))
        p = self.host(n)
        if n.lower() in ("coredll.dll", "coredll"):
            return self.handle("coredll.dll")
        if not p or not os.path.exists(p):
            self.error = 126
            return 0
        m = Module(self, p, 0x40000000 + 0x100000 * len(self.modules))              # never where it wants to be: that tests its relocation table
        h = self.handle(m)
        self.modules[h] = m
        self.say("loaded %s at 0x%08x" % (n, m.base))
        return Call(m.base + m.entry, h, 1, 0, value=h) if m.entry else h

    def api_FreeLibrary(self, a): return 1

    def api_GetProcAddressW(self, a):
        m, p = self.handles.get(a(0)), a(1)
        n = p if p < 0x10000 else self.wstr(p)
        if m == "coredll.dll":
            n = self.ordinals(m).get(n) if isinstance(n, int) else n
            return self.stub(n) if n in self.ordinals(m).values() else 0
        return m.exports.get(n, 0) if isinstance(m, Module) else 0

    # ---------------------------------------------------------------- files: only the program's own folder
    def host(self, guest):
        g = guest.replace("/", "\\")
        if not g.lower().startswith(GUEST.lower()):
            return None
        p = os.path.realpath(os.path.join(self.folder, g[len(GUEST):].replace("\\", os.sep)))
        return p if p.startswith(os.path.realpath(self.folder) + os.sep) else None

    def api_CreateFileW(self, a):
        n, p, new = self.wstr(a(0)), self.host(self.wstr(a(0))), a(4) in (1, 2, 4)
        if not p or (not new and not os.path.isfile(p)):
            self.error = 2 if p else 3
            return ERR
        self.say("%s %s" % ("writes" if a(1) & 0x40000000 else "reads", n))
        return self.handle(open(p, "wb+" if a(4) in (1, 2) else "ab+" if new else "rb+" if a(1) & 0x40000000 else "rb"))

    def api_ReadFile(self, a):
        d = self.handles[a(0)].read(a(2))
        if d:
            self.wr(a(1), d)
        if a(3):
            self.w32(a(3), len(d))
        return 1

    def api_WriteFile(self, a):
        self.handles[a(0)].write(self.rd(a(1), a(2)))
        if a(3):
            self.w32(a(3), a(2))
        return 1

    def api_GetFileSize(self, a): return os.fstat(self.handles[a(0)].fileno()).st_size
    def api_FlushFileBuffers(self, a): return self.handles[a(0)].flush() or 1

    def api_GetFileAttributesW(self, a):
        p = self.host(self.wstr(a(0)))
        return ERR if not p or not os.path.exists(p) else 0x10 if os.path.isdir(p) else 0x80

    def api_CreateDirectoryW(self, a):
        p = self.host(self.wstr(a(0)))
        if p:
            os.makedirs(p, exist_ok=True)
        return int(bool(p))

    def api_GetDiskFreeSpaceExW(self, a):
        for i, mb in ((1, 500), (2, 1000), (3, 500)):
            if a(i):
                self.w32(a(i), mb << 20, 0)
        return 1

    def api_FindFirstFileW(self, a):
        n = self.wstr(a(0))
        p = self.host(n[:-1] + ".") if n.endswith("*") and n.lower().startswith(GUEST.lower()) else None
        l = [("Windows", 0x10), ("USB", 0x10)] if n == "\\*" else [(f, 0x10 if os.path.isdir(os.path.join(self.folder, f)) else 0x80) for f in sorted(os.listdir(self.folder))] if p or n.lower() == GUEST.lower() + "*" else []
        if not l:
            self.error = 18
            return ERR
        h = self.handle(l)
        self.api_FindNextFileW(lambda i: (h, a(1))[i])
        return h

    def api_FindNextFileW(self, a):
        l = self.handles.get(a(0))
        if not l:
            self.error = 18
            return 0
        n, at = l.pop(0)
        self.w32(a(1), at, *[0] * 9)
        self.put(a(1) + 40, n)
        return 1

    def api_FindClose(self, a): return self.close(a(0))

    # ---------------------------------------------------------------- registry (empty), programs, sound (accepted, not played)
    def api_RegOpenKeyExW(self, a): return 2
    def api_CreateToolhelp32Snapshot(self, a): return self.handle([("NK.EXE", 1), (self.exe, 2)])

    def api_Process32Next(self, a):
        l = self.handles.get(a(0))
        if not l:
            return 0
        n, pid = l.pop(0)
        self.w32(a(1) + 4, 1, pid, 0, 0, 1, 0, 3, 0)
        self.put(a(1) + 36, n)
        return 1

    api_Process32First = api_Process32Next
    def api_CloseToolhelp32Snapshot(self, a): return self.close(a(0))
    def api_waveOutGetNumDevs(self, a): return 1

    def api_waveOutGetDevCaps(self, a):
        self.wr(a(1), bytes(a(2)))
        self.put(a(1) + 8, "Emulated sound")
        return 0

    def api_waveOutGetVolume(self, a): return self.w32(a(1), ERR) or 0

    def api_waveOutOpen(self, a):
        if a(0) and not a(5) & 1:
            self.w32(a(0), self.handle("sound"))
        return 0

    def api_waveOutPrepareHeader(self, a): return 0
    api_waveOutUnprepareHeader = api_waveOutReset = api_waveOutPrepareHeader
    def api_waveOutWrite(self, a): return self.w32(a(1) + 16, self.r32(a(1) + 16) | 1) or 0
    def api_waveOutClose(self, a): return self.close(a(0)) and 0

    # ---------------------------------------------------------------- windows
    def api_RegisterClassW(self, a):
        self.classes[self.wstr(self.r32(a(0) + 36))] = self.r32(a(0) + 4)
        return len(self.classes)

    def api_CreateWindowExW(self, a):
        n = self.wstr(a(1))
        if n not in self.classes:
            self.error = 1407
            return 0
        h = self.handle(n)
        self.windows[h] = dict(proc=self.classes[n], w=a(6), h=a(7), dirty=True)
        self.say("window '%s', %d x %d" % (self.wstr(a(2)), a(6), a(7)))
        return Call(self.classes[n], h, 1, 0, 0, value=h)                           # WM_CREATE

    def api_DestroyWindow(self, a): return int(self.windows.pop(a(0), None) is not None)
    def api_DefWindowProcW(self, a): return 0
    def api_ShowWindow(self, a): return 1
    api_SetForegroundWindow = api_TranslateMessage = api_ShowWindow

    def api_InvalidateRect(self, a):
        if a(0) in self.windows:
            self.windows[a(0)]["dirty"] = True
        return 1

    def api_GetClientRect(self, a):
        w = self.windows.get(a(0)) or dict(w=self.size[0], h=self.size[1])
        self.w32(a(1), 0, 0, w["w"], w["h"])
        return 1

    def api_UpdateWindow(self, a):
        w = self.windows.get(a(0))
        return Call(w["proc"], a(0), 0xF, 0, 0, value=1) if w and w["dirty"] else 1

    def api_PeekMessageW(self, a):
        w = next(reversed(self.windows), None)
        while self.taps and w and self.now() >= self.taps[0][0]:
            _t, x, y = self.taps.pop(0)
            self.say("tap at %d, %d" % (x, y))
            self.posted += [(w, 0x201, 1, x | y << 16), (w, 0x202, 0, x | y << 16)]
        m = self.posted[0] if self.posted else next(((h, 0xF, 0, 0) for h, x in self.windows.items() if x["dirty"]), None)
        if not m:
            return 0
        if self.posted and a(4) & 1:
            self.posted.pop(0)
        self.w32(a(0), *m, int(self.now()), 0, 0)
        return 1

    def api_DispatchMessageW(self, a):
        h, m, wp, lp = struct.unpack("<4I", self.rd(a(0), 16))
        w = self.windows.get(h)
        return Call(w["proc"], h, m, wp, lp) if w else 0

    # ---------------------------------------------------------------- drawing
    def canvas(self):
        if self.screen is None:
            from PIL import Image
            self.screen = Image.new("RGB", self.size)
        return self.screen

    def dc(self, h): return self.handles.setdefault(h, dict(kind="dc", screen=True, bitmap=None, font=16, color=(0, 0, 0)))
    def api_GetDC(self, a): return self.handle(dict(kind="dc", screen=True, bitmap=None, font=16, color=(0, 0, 0)))
    def api_CreateCompatibleDC(self, a): return self.handle(dict(kind="dc", screen=False, bitmap=None, font=16, color=(0, 0, 0)))
    def api_ReleaseDC(self, a): return self.close(a(1))
    def api_DeleteDC(self, a): return self.close(a(0))
    def api_DeleteObject(self, a): return self.close(a(0))

    def api_BeginPaint(self, a):
        w = self.windows.get(a(0))
        if w:
            w["dirty"] = False
        h = self.api_GetDC(a)
        self.w32(a(1), h, 0, 0, 0, *self.size)
        return h

    def api_EndPaint(self, a): return self.close(self.r32(a(1)))
    def api_CreateSolidBrush(self, a): return self.handle(dict(kind="brush", color=self.rgb(a(0))))
    def api_CreateFontIndirectW(self, a): return self.handle(dict(kind="font", size=abs(struct.unpack("<i", self.rd(a(0), 4))[0]) or 16))
    def api_SetBkMode(self, a): return 1
    @staticmethod
    def rgb(v): return v & 255, v >> 8 & 255, v >> 16 & 255

    def api_SetTextColor(self, a): self.dc(a(0))["color"] = self.rgb(a(1))

    def api_SelectObject(self, a):
        d, o = self.dc(a(0)), self.handles.get(a(1))
        k = o and o.get("kind")
        if k == "font":
            old, d["font"] = d.get("font_h", 0), o["size"]
            d["font_h"] = a(1)
            return old
        if k == "bitmap":
            d["bitmap"] = o
        return 0

    def api_CreateDIBSection(self, a):
        _s, w, h, _p, bpp, comp = struct.unpack("<IiiHHI", self.rd(a(1), 20))
        mode = {16: "BGR;16" if comp == 3 and self.r32(a(1) + 40) == 0xF800 else "BGR;15", 24: "BGR", 32: "BGRX"}.get(bpp)
        if not mode:
            return 0
        stride = (w * bpp + 31) // 32 * 4
        bits = self.alloc(stride * abs(h))
        self.w32(a(3), bits)
        return self.handle(dict(kind="bitmap", w=w, h=abs(h), up=h > 0, stride=stride, bits=bits, mode=mode))

    def api_BitBlt(self, a):
        from PIL import Image
        x, y, w, h, s, sx, sy = (a(i) for i in range(1, 8))
        b = self.dc(s)["bitmap"]
        if not self.dc(a(0))["screen"] or not b:
            return 1
        im = Image.frombytes("RGB", (b["w"], b["h"]), self.rd(b["bits"], b["stride"] * b["h"]), "raw", b["mode"], b["stride"], -1 if b["up"] else 1)
        self.canvas().paste(im.crop((sx, sy, sx + w, sy + h)), (x, y))
        return 1

    def rect(self, p): return struct.unpack("<4i", self.rd(p, 16))

    def api_FillRect(self, a):
        from PIL import ImageDraw
        l, t, r, b = self.rect(a(1))
        o = self.handles.get(a(2))
        if self.dc(a(0))["screen"] and o and r > l and b > t:
            ImageDraw.Draw(self.canvas()).rectangle((l, t, r - 1, b - 1), fill=o["color"])
        return 1

    def api_DrawTextW(self, a):
        from PIL import ImageDraw, ImageFont
        d, s, (l, t, r, b), f = self.dc(a(0)), self.wstr(a(1)), self.rect(a(3)), a(4)
        if not d["screen"]:
            return d["font"]
        g, font, lines = ImageDraw.Draw(self.canvas()), ImageFont.load_default(d["font"]), [""]
        for word in s.split(" "):
            n = (lines[-1] + " " + word).strip()
            if f & 0x10 and lines[-1] and g.textlength(n, font=font) > r - l:
                lines.append(word)
            else:
                lines[-1] = n
        lh = d["font"] * 5 // 4
        y = t + (b - t - lh * len(lines)) // 2 if f & 4 else t
        for i, n in enumerate(lines):
            x = l + (r - l - g.textlength(n, font=font)) / 2 if f & 1 else l
            g.text((x, y + i * lh), n, font=font, fill=d["color"])
        return lh * len(lines)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("exe")
    p.add_argument("--tap", action="append", default=[])
    p.add_argument("--png")
    p.add_argument("--screen", default="800x480")
    p.add_argument("--seconds", type=int, default=60)
    p.add_argument("--quiet", action="store_true")
    a = p.parse_args()
    taps = [(int(ms), *map(int, xy.split(","))) for xy, ms in (t.split("@") for t in a.tap)]
    e = Emu(a.exe, tuple(map(int, a.screen.split("x"))), taps, a.quiet)
    print("%s starts" % e.exe)
    code = e.run(a.seconds)
    if a.png and e.screen is not None:
        e.screen.save(a.png)
        print("   picture saved: %s" % a.png)
    print("%s ends, code %d" % (e.exe, code))
    sys.exit(code if code < 256 else 1)


if __name__ == "__main__":
    main()
