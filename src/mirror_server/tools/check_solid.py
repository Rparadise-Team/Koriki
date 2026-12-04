# every frame of the pattern must be one solid colour: report frames with more than one
import socket, sys, subprocess, numpy as np
N = int(sys.argv[1])
s = socket.create_connection(('192.168.1.63', 8080)); s.settimeout(5)
s.sendall(b"GET /stream HTTP/1.1\r\n\r\n")
buf = b''
def need(k):
    global buf
    while len(buf) < k: buf += s.recv(65536)
while b'\r\n\r\n' not in buf: need(len(buf) + 1)
buf = buf.split(b'\r\n\r\n', 1)[1]
fr = []
while len(fr) < N:
    while b'\r\n\r\n' not in buf: need(len(buf) + 1)
    h, buf = buf.split(b'\r\n\r\n', 1)
    L = int(h.split(b'Content-Length:')[1].split()[0]); need(L + 2)
    fr.append(buf[:L]); buf = buf[L + 2:]
s.close()
names = {(255,0,0):'red',(0,255,0):'green',(0,0,255):'blue',(255,255,0):'yellow',(0,255,255):'cyan',(255,0,255):'magenta'}
bad = 0; seen = {}; worst = (0, None)
for j in fr:
    a = np.frombuffer(subprocess.run(['convert','jpg:-','-depth','8','rgb:-'],input=j,capture_output=True).stdout,np.uint8).reshape(-1,3).astype(int)
    med = np.median(a, 0)
    off = (np.abs(a - med).sum(1) > 40).mean()
    near = min(names, key=lambda c: np.abs(np.array(c) - med).sum())
    err = int(np.abs(np.array(near) - med).sum())
    seen[names[near]] = seen.get(names[near], 0) + 1
    if off > 0.001 or err > 30: bad += 1
    if off > worst[0]: worst = (off, j)
print('frames', len(fr), 'not solid / wrong colour:', bad, '| colours seen', seen, '| worst off-pixel share %.3f' % worst[0])
if worst[1]: open(sys.argv[2], 'wb').write(worst[1])
