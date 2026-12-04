"""Daemon control, HTTP helpers and /proc sampling of the transcode soak (plan 0027 TC-R02).

Only the public interface is used: the config file, HTTP, signals and /proc/<pid>. Nothing from server/ or
transcode/ is imported.
"""

import http.client
import json
import os
import subprocess
import threading
import time
from pathlib import Path

PASSWORD = 'SoakPass123'
SECRET = 'transcode-soak-secret-with-at-least-32-bytes'
MIB = 1024 * 1024


class Daemon:
    def __init__(self, daemon_bin, admin_bin, work, port, threads=12, cache_max_mb=150):
        self.bin = daemon_bin
        self.admin = admin_bin
        self.work = Path(work)
        self.port = port
        self.threads = threads
        self.cache_max_mb = cache_max_mb
        self.process = None
        self.token = None
        self.config = self.work / 'config.toml'
        self.cache = self.work / 'cache'
        self.root = self.work / 'root'

    def write_config(self):
        for d in (self.cache, self.root, self.work / 'spool'):
            d.mkdir(exist_ok=True)
        # [transcode] keeps its documented defaults except cache_max_mb (small, so eviction runs): max_concurrent=2,
        # max_waiting=4, max_memory_mb=1024, eager_thumbnails=true, job_timeout_ms=30000, wait_timeout_ms=10000.
        self.config.write_text(f'''[[targets]]
root = "{self.root}"
database = "{self.work}/imager.db"

[server]
bind = "127.0.0.1"
port = {self.port}
threads = {self.threads}
max_upload_mb = 128
access_log = false
drain_timeout_s = 30

[auth]
database = "{self.work}/auth.db"
jwt_secret = "{SECRET}"
pbkdf2_iterations = 1000

[transcode]
enabled = true
cache_dir = "{self.cache}"
cache_max_mb = {self.cache_max_mb}
''')
        result = subprocess.run(
            [self.admin, str(self.config), 'user', 'add', 'root', 'Root', '--admin', '--password-stdin'],
            input=PASSWORD.encode(), capture_output=True, timeout=20)
        assert result.returncode == 0, 'bootstrap admin: ' + result.stderr.decode(errors='replace')

    def start(self):
        env = dict(os.environ)
        env.pop('MALLOC_ARENA_MAX', None)  # the daemon's own cap applies, as in a default install
        env['OMP_NUM_THREADS'] = '2'  # the documented systemd setting (DEPLOYMENT.md "Threads and the OpenMP setting")
        env['TMPDIR'] = str(self.work / 'spool')
        self.log = open(self.work / 'daemon.log', 'ab')
        self.process = subprocess.Popen([self.bin, str(self.config)], stdout=self.log, stderr=self.log, env=env)
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            assert self.process.poll() is None, 'daemon exited at startup'
            try:
                if self.request('GET', '/health', auth=False)[0] == 200:
                    break
            except OSError:
                pass
            time.sleep(0.05)
        else:
            raise AssertionError('daemon readiness timeout')
        status, body, _ = self.request('POST', '/auth/login', {'login': 'root', 'password': PASSWORD}, auth=False)
        assert status == 200, 'login'
        self.token = json.loads(body)['token']

    def request(self, method, path, body=None, headers=None, auth=True, timeout=120):
        """(status, body, headers); a fresh connection per request."""
        conn = http.client.HTTPConnection('127.0.0.1', self.port, timeout=timeout)
        hdr = dict(headers or {})
        if auth and self.token:
            hdr['Authorization'] = 'Bearer ' + self.token
        if isinstance(body, dict):
            body = json.dumps(body).encode()
            hdr['Content-Type'] = 'application/json'
        try:
            conn.request(method, path, body, hdr)
            r = conn.getresponse()
            data = r.read()
            return r.status, data, dict((k.lower(), v) for k, v in r.getheaders())
        finally:
            conn.close()

    def stats(self):
        status, body, _ = self.request('GET', '/stats')
        assert status == 200, f'/stats {status}'
        return json.loads(body)['transcode']

    def resources(self):
        fields = {}
        for line in Path(f'/proc/{self.process.pid}/status').read_text().splitlines():
            if line.startswith(('VmRSS:', 'VmHWM:', 'Threads:')):
                name, value, *_ = line.split()
                fields[name.rstrip(':')] = int(value)
        fields['fds'] = len(list(Path(f'/proc/{self.process.pid}/fd').iterdir()))
        return {'rss_kib': fields['VmRSS'], 'hwm_kib': fields['VmHWM'], 'threads': fields['Threads'],
                'fds': fields['fds']}

    def terminate(self, timeout=45):
        """SIGTERM and the exit code (None when it did not exit within `timeout`)."""
        self.process.terminate()
        try:
            return self.process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            return None

    def kill(self):
        if self.process and self.process.poll() is None:
            self.process.kill()
            self.process.wait(timeout=10)
        if getattr(self, 'log', None) and not self.log.closed:
            self.log.close()


class Sampler(threading.Thread):
    """Samples /proc (every `period` s) and /stats (every 4th sample) until stopped; keeps the full series."""

    def __init__(self, daemon, period=0.25):
        super().__init__(daemon=True)
        self.d = daemon
        self.period = period
        self.series = []  # (t, rss_kib, hwm_kib, threads, fds)
        self.reserved_max = 0
        self.running_max = 0
        self.waiting_max = 0
        self.cache_bytes_max = 0
        self.stop_flag = threading.Event()
        self.errors = []

    def run(self):
        n = 0
        t0 = time.monotonic()
        while not self.stop_flag.is_set():
            try:
                r = self.d.resources()
                self.series.append((time.monotonic() - t0, r['rss_kib'], r['hwm_kib'], r['threads'], r['fds']))
                if n % 4 == 0:
                    s = self.d.stats()
                    self.reserved_max = max(self.reserved_max, s['reserved_bytes'])
                    self.running_max = max(self.running_max, s['running'])
                    self.waiting_max = max(self.waiting_max, s['waiting'])
                    self.cache_bytes_max = max(self.cache_bytes_max, s['cache_bytes'])
            except (OSError, AssertionError, KeyError, ValueError) as e:  # a stats poll can fail while draining
                self.errors.append(repr(e))
            n += 1
            self.stop_flag.wait(self.period)

    def stop(self):
        self.stop_flag.set()
        self.join(timeout=10)

    def peak(self, column, since=0):
        values = [row[column] for row in self.series if row[0] >= since]
        return max(values) if values else 0
