"""HTTP load of the transcode soak and the independent response checks (plan 0027 TC-R02).

Every 200 answer is judged with Python's own byte-level parsing (magic, SOF/IHDR dimensions, trailer) and, for every
`PROBE_EVERY`-th answer, decoded completely by image_probe (libjpeg/libpng only). 503 must carry `Retry-After: 2`;
500 is only acceptable for items flagged `damaged`. Nothing from server/ or transcode/ is used.
"""

import hashlib
import json
import random
import socket
import struct
import subprocess
import tempfile
import threading
import time
from collections import Counter
from pathlib import Path

PROBE_EVERY = 9
BROWSER_ACCEPT = 'image/avif,image/webp,image/apng,image/*;q=0.8,*/*;q=0.5'


def jpeg_dims(data):
    """(w, h) from the first SOF marker; None when the stream is not a complete JPEG."""
    if data[:2] != b'\xff\xd8' or data[-2:] != b'\xff\xd9':
        return None
    i = 2
    while i + 4 <= len(data):
        if data[i] != 0xFF:
            return None
        marker = data[i + 1]
        if marker == 0xFF:
            i += 1
            continue
        if marker in (0x01,) or 0xD0 <= marker <= 0xD8:
            i += 2
            continue
        length = struct.unpack('>H', data[i + 2:i + 4])[0]
        if marker in (0xC0, 0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7, 0xC9, 0xCA, 0xCB, 0xCD, 0xCE, 0xCF):
            h, w = struct.unpack('>HH', data[i + 5:i + 9])
            return w, h
        if marker == 0xDA:
            return None
        i += 2 + length
    return None


def png_dims(data):
    if data[:8] != b'\x89PNG\r\n\x1a\n' or data[12:16] != b'IHDR' or data[-12:] != b'\0\0\0\0IEND\xaeB`\x82':
        return None
    return struct.unpack('>II', data[16:24])


def judge(body, ctype, want_type, want_edge, tol=2):
    """None when `body` is a complete image of the wanted type whose long edge is within `tol` of `want_edge`."""
    if ctype != want_type:
        return f'Content-Type {ctype}, wanted {want_type}'
    dims = jpeg_dims(body) if ctype == 'image/jpeg' else png_dims(body)
    if dims is None:
        return f'truncated or malformed {ctype} ({len(body)} bytes)'
    if want_edge is not None and abs(max(dims) - want_edge) > tol:
        return f'long edge {max(dims)}, wanted {want_edge}'
    return None


class Phase:
    """One load phase: uploads, mixed rendition traffic, a warm-up and a burst, then a stop and a settle."""

    def __init__(self, daemon, items, probe_bin, rng, label):
        self.d = daemon
        self.items = items
        self.probe = probe_bin
        self.rng = rng
        self.label = label
        self.lock = threading.Lock()
        self.pending = []  # cold (item, spec) pairs, shuffled; popped by the clients
        self.done = {}  # (item name, spec) -> (etag, sha256, length) of the first 200
        self.uploaded = []
        self.counts = Counter()
        self.failures = []
        self.latency = []  # (seconds, kind, size) of 200 answers that were not hits on the client side
        self.stop_flag = threading.Event()
        self.upload_queue = []
        self.warm_log = []

    # ---- bookkeeping ---------------------------------------------------------------------------------------------
    def fail(self, message):
        with self.lock:
            if len(self.failures) < 60:
                self.failures.append(f'[{self.label}] {message}')
            self.counts['failures'] += 1

    def count(self, key, n=1):
        with self.lock:
            self.counts[key] += n

    # ---- uploads ---------------------------------------------------------------------------------------------------
    def upload(self, item):
        status, body, _ = self.d.request('PUT', '/items', item.data, {'X-Filename': item.name}, timeout=180)
        if status != 201:
            self.fail(f'upload {item.name} -> {status} {body[:120]!r}')
            return
        got = json.loads(body)['id']
        want = hashlib.sha256(item.data).hexdigest()
        if got != want:
            self.fail(f'upload {item.name}: id {got} != sha256 {want}')
            return
        item.id = got
        with self.lock:
            self.uploaded.append(item)
            specs = [(item, s) for s in item.specs()]
            self.pending.extend(specs)
            self.rng.shuffle(self.pending)
        self.count('uploads')

    def upload_all(self, items, workers):
        queue = list(items)
        lock = threading.Lock()

        def worker():
            while True:
                with lock:
                    if not queue:
                        return
                    item = queue.pop()
                self.upload(item)

        threads = [threading.Thread(target=worker) for _ in range(workers)]
        for t in threads:
            t.start()
        return threads

    # ---- one request ---------------------------------------------------------------------------------------------
    @staticmethod
    def path(item, spec):
        size, fmt, _ = spec
        return f'/items/{item.id}/content?size={size}&format={fmt}'

    def request_spec(self, item, spec, conditional=None, cold=True):
        size, fmt, want_type = spec
        headers = {}
        if fmt == 'auto' and self.rng.random() < 0.5:
            headers['Accept'] = BROWSER_ACCEPT
        if conditional:
            headers['If-None-Match'] = conditional
        t0 = time.monotonic()
        try:
            status, body, hdr = self.d.request('GET', self.path(item, spec), headers=headers, timeout=90)
        except OSError as e:
            self.fail(f'{item.name} {spec}: transport error {e!r}')
            return
        took = time.monotonic() - t0
        key = (item.name, spec)
        if conditional:
            if status != 304:
                self.fail(f'{item.name} {spec}: If-None-Match {conditional} -> {status}, wanted 304')
            elif body:
                self.fail(f'{item.name} {spec}: 304 with a body')
            self.count('304')
            return
        if status == 503:
            if hdr.get('retry-after') != '2':
                self.fail(f'{item.name} {spec}: 503 without Retry-After: 2 ({hdr.get("retry-after")})')
            self.count('503')
            if cold:
                with self.lock:
                    self.pending.append((item, spec))  # retry later
            time.sleep(0.4)
            return
        if status == 500:
            self.count('500')
            if not item.damaged:
                self.fail(f'{item.name} {spec}: 500 on an undamaged item: {body[:200]!r}')
            return
        if status != 200:
            self.fail(f'{item.name} {spec}: status {status} {body[:160]!r}')
            return
        ctype = hdr.get('content-type', '')
        problem = judge(body, ctype, 'image/' + want_type, item.expected_edge(size))
        if problem:
            self.fail(f'{item.name} {spec}: {problem}')
            return
        etag = hdr.get('etag')
        sha = hashlib.sha256(body).hexdigest()
        with self.lock:
            first = self.done.get(key)
            if first is None:
                self.done[key] = (etag, sha, len(body))
            self.counts['200'] += 1
            self.counts['bytes'] += len(body)
            n = self.counts['200']
            if cold:
                self.latency.append((took, item.kind, size))
        if first is not None:
            self.count('200_repeat')
            if first[0] != etag or first[1] != sha:
                self.fail(f'{item.name} {spec}: repeat answer differs (etag {first[0]} -> {etag})')
        if n % PROBE_EVERY == 0:
            self.decode_check(body, ctype, item, spec)

    def decode_check(self, body, ctype, item, spec):
        with tempfile.NamedTemporaryFile(suffix='.img') as f:
            f.write(body)
            f.flush()
            r = subprocess.run([self.probe, 'pixel', f.name, '0.5', '0.5'], capture_output=True, timeout=60)
        self.count('decode_checked')
        if r.returncode != 0:
            self.fail(f'{item.name} {spec}: image_probe cannot decode the answer: {r.stdout[:160]!r}')

    def abort_request(self, item, spec):
        """A client that goes away while the job runs: send the request, close the socket without reading."""
        request = (f'GET {self.path(item, spec)} HTTP/1.1\r\nHost: x\r\nAuthorization: Bearer {self.d.token}\r\n'
                   'Connection: close\r\n\r\n').encode()
        try:
            with socket.create_connection(('127.0.0.1', self.d.port), timeout=10) as s:
                s.sendall(request)
                time.sleep(0.03)
        except OSError as e:
            self.fail(f'abort request to {item.name}: {e!r}')
        self.count('aborted')

    # ---- clients -----------------------------------------------------------------------------------------------------
    def next_cold(self):
        with self.lock:
            return self.pending.pop() if self.pending else None

    def client(self, seed, stop):
        rng = random.Random(seed)
        while not stop.is_set():
            r = rng.random()
            with self.lock:
                done_keys = list(self.done.items()) if self.done and r < 0.30 else []
            if done_keys and r < 0.12:
                (name, spec), (etag, _, _) = rng.choice(done_keys)
                item = next(i for i in self.uploaded if i.name == name)
                self.request_spec(item, spec, conditional=etag, cold=False)
                continue
            if done_keys and r < 0.26:
                (name, spec), _ = rng.choice(done_keys)
                item = next(i for i in self.uploaded if i.name == name)
                self.request_spec(item, spec, cold=False)
                continue
            cold = self.next_cold()
            if cold is None:
                time.sleep(0.2)
                continue
            if r > 0.97:
                self.abort_request(*cold)
                with self.lock:
                    self.pending.insert(0, cold)  # the abandoned key is still cold: ask again later
                continue
            self.request_spec(*cold)

    # ---- warm-up and phase driver ------------------------------------------------------------------------------------
    def warm_start(self, size):
        status, body, _ = self.d.request('POST', f'/derivatives/warm?size={size}')
        self.warm_log.append(('POST', status))
        if status not in (202, 409):
            self.fail(f'warm POST -> {status} {body[:120]!r}')

    def warm_state(self):
        status, body, _ = self.d.request('GET', '/derivatives/warm')
        return json.loads(body) if status == 200 else {'state': f'http {status}'}

    def warm_finish(self, wait_s):
        """Let a run end by itself for `wait_s`, then cancel it; the status after the call must be terminal."""
        deadline = time.monotonic() + wait_s
        while time.monotonic() < deadline and self.warm_state()['state'] == 'running':
            time.sleep(0.5)
        if self.warm_state()['state'] == 'running':
            status, body, _ = self.d.request('DELETE', '/derivatives/warm', timeout=60)
            self.warm_log.append(('DELETE', status))
            if status != 200 or json.loads(body)['state'] != 'cancelled':
                self.fail(f'warm DELETE -> {status} {body[:160]!r}')
        final = self.warm_state()
        if final['state'] not in ('done', 'cancelled'):
            self.fail(f'warm-up ended in state {final["state"]}')
        return final

    def run(self, duration, clients, warm_size, seed):
        """Uploads 40 % of the catalogue, then runs `duration` s of load while uploading the rest."""
        first = int(len(self.items) * 0.4)
        for t in self.upload_all(self.items[:first], 3):
            t.join()
        late = self.upload_all(self.items[first:], 2)
        threads = [threading.Thread(target=self.client, args=(seed + n, self.stop_flag)) for n in range(clients)]
        t0 = time.monotonic()
        for t in threads:
            t.start()
        burst = []
        burst_stop = threading.Event()
        warm_started = False
        while time.monotonic() - t0 < duration:
            el = time.monotonic() - t0
            if not warm_started and el > duration * 0.40:
                warm_started = True
                self.warm_start(warm_size)
            if not burst and el > duration * 0.65:
                # twelve extra clients for 8 s: more waiters than the admission queue holds, so 503 is expected
                burst = [threading.Thread(target=self.client, args=(seed + 100 + n, burst_stop)) for n in range(12)]
                for t in burst:
                    t.start()
            if burst and el > duration * 0.65 + 8:
                burst_stop.set()
            time.sleep(0.25)
        burst_stop.set()
        self.stop_flag.set()
        for t in late + threads + burst:
            t.join(timeout=150)
        return time.monotonic() - t0
