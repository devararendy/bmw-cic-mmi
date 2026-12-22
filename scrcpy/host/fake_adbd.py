#!/usr/bin/env python3
"""The phone's side of ADB over USB for mirror_bench, in front of a real phone: it does the connection and the RSA
check itself and passes every stream on through the Mac's own adb server, so that one keeps the phone.
  fake_adbd.py <port> <phone's serial> [mode]
     new: the key is not known yet, as at the first connection     deny: nobody taps Allow     mute: no ADB answer
     drop: the cable is pulled 4 s after the connection
One USB transfer is a frame: u32 length (little endian), bytes."""
import base64, os, socket, struct, sys, threading, time

PORT, SERIAL, MODE = int(sys.argv[1]), sys.argv[2], (sys.argv[3:] or [''])[0]
MAX = 256 * 1024                       # a recent phone's own limit
cid = lambda s: struct.unpack('<I', s)[0]
CNXN, AUTH, OPEN, OKAY, CLSE, WRTE = map(cid, (b'CNXN', b'AUTH', b'OPEN', b'OKAY', b'CLSE', b'WRTE'))

def exact(s, n):
    b = b''
    while len(b) < n:
        d = s.recv(n - len(b))
        if not d: raise EOFError
        b += d
    return b

def key_check(blob, token, sig):
    raw = base64.b64decode(blob.split(b' ')[0]); assert len(raw) == 524, len(raw)
    words, n0inv = struct.unpack('<II', raw[:8]); n = int.from_bytes(raw[8:264], 'little')
    rr = int.from_bytes(raw[264:520], 'little'); e = struct.unpack('<I', raw[520:])[0]
    assert words == 64 and e == 65537 and n.bit_length() == 2048
    assert (n * n0inv + 1) % 2**32 == 0, 'n0inv'
    assert rr == pow(2, 4096, n), 'rr'
    want = b'\0\1' + b'\xff' * (256 - 38) + b'\0' + bytes.fromhex('3021300906052b0e03021a05000414') + token
    assert pow(int.from_bytes(sig, 'big'), e, n) == int.from_bytes(want, 'big'), 'signature'
    print('key and signature are right', flush=True)

class Phone:
    def __init__(self, c):
        self.c, self.lock, self.s, self.next, self.ack = c, threading.Lock(), {}, 100, {}
    def frame(self):
        return exact(self.c, struct.unpack('<I', exact(self.c, 4))[0])
    def msg(self):
        h = self.frame(); assert len(h) == 24, len(h)
        cmd, a, b, n, crc, magic = struct.unpack('<6I', h); assert cmd ^ magic == 0xffffffff
        d = b''
        while len(d) < n: d += self.frame()
        assert len(d) == n and sum(d) & 0xffffffff == crc, 'length or checksum'
        if n and n % 512 == 0: assert self.frame() == b'', 'no zero-length packet' # it has to end with an empty one
        return cmd, a, b, d
    def send(self, cmd, a, b, d=b''):
        h = struct.pack('<6I', cmd, a, b, len(d), sum(d) & 0xffffffff, cmd ^ 0xffffffff)
        with self.lock:
            self.c.sendall(struct.pack('<I', 24) + h + (struct.pack('<I', len(d)) + d if d else b''))
    def serve(self):
        cmd, ver, mx, d = self.msg(); assert cmd == CNXN; self.max = min(mx, MAX); print('host', hex(ver), mx, d, flush=True)
        if MODE == 'mute': self.c.recv(1); return
        token = os.urandom(20); self.send(AUTH, 1, 0, token)
        cmd, a, _, sig = self.msg(); assert (cmd, a, len(sig)) == (AUTH, 2, 256)
        if MODE in ('new', 'deny'):
            self.send(AUTH, 1, 0, os.urandom(20)); cmd, a, _, pub = self.msg(); assert (cmd, a) == (AUTH, 3) and pub[-1] == 0
            key_check(pub[:-1], token, sig)
            if MODE == 'deny': self.c.recv(1); return
            time.sleep(1.5)
        self.send(CNXN, 0x01000001, MAX, b'device::ro.product.name=test;features=shell_v2')
        if MODE == 'drop': threading.Timer(4, lambda: (print('cable pulled', flush=True), os._exit(0))).start()
        while True:
            cmd, a, b, d = self.msg()
            if cmd == OPEN: threading.Thread(target=self.stream, args=(a, d[:-1]), daemon=True).start()
            elif b not in self.s: 
                if cmd != CLSE: self.send(CLSE, 0, a)
            elif cmd == WRTE:
                self.s[b].sendall(d); self.send(OKAY, b, a)
            elif cmd == OKAY: self.ack[b].release()
            elif cmd == CLSE:
                try: self.s[b].shutdown(2)
                except OSError: pass
    def stream(self, remote, service):
        s = socket.create_connection(('127.0.0.1', 5037)); s.setsockopt(6, 1, 1)
        for r in (b'host:transport:' + SERIAL.encode(), service):
            s.sendall(b'%04x' % len(r) + r)
            if exact(s, 4) != b'OKAY': self.send(CLSE, 0, remote); s.close(); return
        with self.lock: self.next += 1; me = self.next
        self.s[me] = s; self.ack[me] = threading.Semaphore(0); self.send(OKAY, me, remote)
        try:
            while True:
                d = s.recv(self.max)
                if not d: break
                self.send(WRTE, me, remote, d)
                if not self.ack[me].acquire(timeout=5): print('NO OKAY in 5 s', service[:30], flush=True); break
        except OSError: pass
        self.s.pop(me, None); s.close()
        try: self.send(CLSE, me, remote)
        except OSError: pass

l = socket.socket(); l.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); l.bind(('127.0.0.1', PORT)); l.listen(1)
l.settimeout(20); c, _ = l.accept(); c.settimeout(None); c.setsockopt(6, 1, 1)
try: Phone(c).serve()
except (EOFError, ConnectionError): print('host left', flush=True)
