# Local SNTP responder for testing under Wine: answers like a stratum-1 server whose clock
# is OFFSET seconds ahead of this machine. Usage: python3 tests/fake_ntp.py [port] [offset]
import socket, struct, sys, time
port = int(sys.argv[1]) if len(sys.argv) > 1 else 123
offset = float(sys.argv[2]) if len(sys.argv) > 2 else 1.234
EPOCH = 2208988800  # 1900 -> 1970

def ntp(t):
    t += EPOCH + offset
    return struct.pack("!II", int(t), int((t % 1) * 2**32))

s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("127.0.0.1", port))
while True:
    q, a = s.recvfrom(64)
    rx = time.time()
    if len(q) < 48:
        continue
    p = bytes([0x24, 1, 6, 0xEC]) + b"\0" * 8 + b"FAKE" + ntp(rx) + q[40:48] + ntp(rx) + ntp(time.time())
    s.sendto(p, a)
    print("reply to", a, flush=True)
