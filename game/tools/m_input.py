"""m_input.py SECONDS (runs on the MiSTer beside the game): a virtual keyboard's X key pressed twice a second, and how long each press and
release takes to reach the core's input ring; then the menu: F12, X (must not reach the game), F12, X (must)"""
import fcntl, mmap, os, struct, sys, time
K_X, K_F12 = 45, 88
f = os.open('/dev/uinput', os.O_WRONLY | os.O_NONBLOCK)
fcntl.ioctl(f, 0x40045564, 1)
for k in range(1, 128): fcntl.ioctl(f, 0x40045565, k)
os.write(f, struct.pack('80sHHHHi', b'von test keyboard', 3, 0x1234, 0x5678, 1, 0) + b'\0' * 1024)
fcntl.ioctl(f, 0x5501); time.sleep(4)
m = os.open('/dev/mem', os.O_RDONLY | os.O_SYNC)
r = memoryview(mmap.mmap(m, 0x3000, mmap.MAP_SHARED, mmap.PROT_READ, offset=0x31000000)).cast('I')
os.sched_setaffinity(0, {0, 1}); os.sched_setscheduler(0, os.SCHED_FIFO, os.sched_param(2))
def send(k, v): os.write(f, struct.pack('llHHi', 0, 0, 1, k, v) + struct.pack('llHHi', 0, 0, 0, 0, 0))
def key(k, v, limit=0.6, code=0x22):
    n = r[0x800]; t = time.monotonic(); send(k, v)
    while time.monotonic() - t < limit:
        while n != r[0x800]:
            p = r[0xA00 + 2 * (n & 255)]; h = r[0xA01 + 2 * (n & 255)]; n = (n + 1) & 0xFFFFFFFF
            if h >> 12 & 15 == 1 and p & 0x1FF == code and p >> 9 & 1 == v: return (time.monotonic() - t) * 1000
        time.sleep(0.0005)
    return None
L = []; lost = 0; end = time.monotonic() + float(sys.argv[1])
while time.monotonic() < end:
    for v in (1, 0):
        x = key(K_X, v)
        if x is None: lost += 1
        else: L.append(x)
        time.sleep(0.2)
L.sort()
if L: print('keys: %d events, %d lost; to the core: median %.1f ms, 90 %% under %.1f, 99 %% under %.1f, most %.1f' % (len(L), lost, L[len(L) // 2], L[len(L) * 9 // 10], L[len(L) * 99 // 100], L[-1]))
else: print('keys: none arrived, %d lost' % lost)
def tap():
    a = key(K_X, 1); time.sleep(.05); key(K_X, 0); return a
def f12(): send(K_F12, 1); time.sleep(.08); send(K_F12, 0); time.sleep(.7)
ok = 0
for i in range(5):
    f12(); a = tap(); time.sleep(.2); f12(); b = tap(); time.sleep(.3); ok += a is None and b is not None
print('menu: opened and closed %d of 5 times (closed again: %s)' % (ok, b is not None))
fcntl.ioctl(f, 0x5502)
