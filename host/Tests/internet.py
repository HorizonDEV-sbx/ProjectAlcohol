#!/usr/bin/env python3
"""The real host and the Vita's network core find each other through a small DHT on this Mac, and a pretend router checks
the UPnP requests. Nothing leaves the computer.  internet.py <dgr-host> <interop>"""
import http.server, os, re, signal, socket, subprocess, sys, tempfile, threading, time

host, interop = map(os.path.abspath, sys.argv[1:3])
PORT, failed = 47733, 0


def check(ok, what):
    global failed
    failed += not ok
    print('ok  ' if ok else 'FAIL', what, flush=True)


def dec(b, i=0):
    if b[i:i + 1] == b'i': e = b.index(b'e', i); return int(b[i + 1:e]), e + 1
    if b[i:i + 1] in (b'l', b'd'):
        out, kind, i = [], b[i:i + 1], i + 1
        while b[i:i + 1] != b'e': v, i = dec(b, i); out.append(v)
        return (out if kind == b'l' else dict(zip(out[::2], out[1::2]))), i + 1
    c = b.index(b':', i); n = int(b[i:c]); return b[c + 1:c + 1 + n], c + 1 + n


def enc(v):
    if isinstance(v, int): return b'i%de' % v
    if isinstance(v, bytes): return b'%d:%s' % (len(v), v)
    if isinstance(v, list): return b'l' + b''.join(map(enc, v)) + b'e'
    return b'd' + b''.join(enc(k) + enc(v[k]) for k in sorted(v)) + b'e'


compact = lambda a: socket.inet_aton(a[0]) + a[1].to_bytes(2, 'big')
socks = [socket.socket(socket.AF_INET, socket.SOCK_DGRAM) for _ in range(12)]
for s in socks: s.bind(('127.0.0.1', 0))
ids = [os.urandom(20) for _ in socks]
announced = []


def node(s, me):
    store = {}
    while True:
        try: d, a = s.recvfrom(2048)
        except OSError: return
        q = dec(d)[0]; topic = q[b'a'][b'info_hash']; r = {b'id': me}
        if q[b'q'] == b'announce_peer':
            assert q[b'a'][b'token'] == b'tk' + compact(a)
            port = a[1] if q[b'a'][b'implied_port'] else q[b'a'][b'port']
            store.setdefault(topic, set()).add(compact((a[0], port))); announced.append(port)
        else:
            near = sorted(range(len(ids)), key=lambda i: int.from_bytes(ids[i], 'big') ^ int.from_bytes(topic, 'big'))[:8]
            r |= {b'nodes': b''.join(ids[i] + compact(socks[i].getsockname()) for i in near), b'token': b'tk' + compact(a), b'values': list(store.get(topic, ()))}
        s.sendto(enc({b'ip': compact(a), b'r': r, b't': q[b't'], b'y': b'r'}), a)


for s, i in zip(socks, ids): threading.Thread(target=node, args=(s, i), daemon=True).start()
env = os.environ | {'DGR_ROUTERS': ' '.join('127.0.0.1:%d' % s.getsockname()[1] for s in socks[:2])}

with tempfile.TemporaryDirectory() as tmp:
    run = lambda *a: subprocess.run([host, '--dir', tmp, *a], capture_output=True, text=True)
    first, again, new = run('--code').stdout, run('--code').stdout, run('--new-code').stdout
    check(bool(re.search(r'([0-9A-Z]{4}-){3}[0-9A-Z]{4}\n$', first)) and first == again != new, 'the code stays the same until a new one is asked for')
    check(all(os.stat(f'{tmp}/{f}').st_mode & 0o777 == 0o600 for f in ('pairing.key', 'pairing.code')), 'code and key are readable only by the user')
    log = open(f'{tmp}/log', 'w+')
    h = subprocess.Popen([host, '--dir', tmp, '--synthetic', '--internet', '--port', str(PORT)], env=env, stdout=log, stderr=log)
    wrong = f'{tmp}/wrong.key'; open(wrong, 'wb').write(os.urandom(32))
    time.sleep(2)
    a, b = (subprocess.Popen([interop, k, '1', n], env=env, stdout=subprocess.PIPE, text=True) for k, n in ((f'{tmp}/pairing.key', '8'), (wrong, '5')))
    good, bad = a.communicate()[0], b.communicate()[0]
    print('     ' + good.strip().splitlines()[-1])
    frames = int(re.search(r'frames (\d+)', good)[1])
    check(frames > 300 and 'malformed 0' in good and 'streaming 1' in good, 'the Vita finds the host with the key alone and receives video')
    check('frames 0 ' in bad, 'with another key nothing arrives')
    h.send_signal(signal.SIGTERM); check(h.wait(5) == 0, 'the host stops cleanly')
    log.seek(0); check('internet: ready' in log.read(), 'the host reports that it can be found')

asked = []


class Router(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def reply(self, text): self.send_response(200); self.send_header('Content-Length', str(len(text))); self.end_headers(); self.wfile.write(text)
    def do_GET(self):
        self.reply(b'<root><service><serviceType>urn:schemas-upnp-org:service:Layer3Forwarding:1</serviceType><controlURL>/no</controlURL></service>'
                   b'<service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType><controlURL>/ctl</controlURL></service></root>')
    def do_POST(self): asked.append((self.path, self.headers['SOAPAction'], self.rfile.read(int(self.headers['Content-Length'])).decode())); self.reply(b'<ok/>')


web = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Router); threading.Thread(target=web.serve_forever, daemon=True).start()
ssdp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); ssdp.bind(('127.0.0.1', 0))
def discovery():
    while True:
        a = ssdp.recvfrom(2048)[1]; ssdp.sendto(b'HTTP/1.1 200 OK\r\nLOCATION: http://127.0.0.1:%d/d.xml\r\n\r\n' % web.server_port, a)
threading.Thread(target=discovery, daemon=True).start()
with tempfile.TemporaryDirectory() as tmp:
    announced.clear()
    h = subprocess.Popen([host, '--dir', tmp, '--synthetic', '--internet', '--open-router-port', '--port', str(PORT)],
                         env=env | {'DGR_SSDP': '127.0.0.1:%d' % ssdp.getsockname()[1]}, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(3); h.send_signal(signal.SIGTERM); h.wait(10)
opened = [x for x in asked if 'AddPortMapping' in x[1]]
check(len(opened) == 1 and opened[0][0] == '/ctl' and f'<NewExternalPort>{PORT}<' in opened[0][2] and '<NewLeaseDuration>3600<' in opened[0][2]
      and '<NewInternalClient>127.0.0.1<' in opened[0][2] and '<NewProtocol>UDP<' in opened[0][2], 'the router is asked for one UDP port, for one hour')
check(bool(asked) and 'DeletePortMapping' in asked[-1][1], 'the port is closed when the host stops')
check(PORT in announced, 'the open port is the one announced')
print('FAILED' if failed else 'all internet tests passed')
sys.exit(failed != 0)
