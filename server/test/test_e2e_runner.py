#!/usr/bin/env python3
"""RUN-01: exercise the actual CLI with a controlled external CTest process."""
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(sys.argv.pop(1)).resolve()
RUNNER = ROOT / 'tools/run-e2e.py'

FAKE_CTEST = r'''
import json,os,subprocess,sys,time
from pathlib import Path
mode=os.environ['E2E_RUNNER_CASE']
names=json.loads(os.environ['E2E_RUNNER_NAMES'])
if '--show-only=json-v1' in sys.argv:
 if mode=='empty': names=[]
 if mode=='duplicate_selection': names=names+names[:1]
 if mode=='absent_required': names=names[:-1]
 print(json.dumps({'tests':[{'name':name} for name in names]}));sys.exit(0)
if mode in ('interrupt','ignore_term'):
 child_code='import time; time.sleep(120)'
 if mode=='ignore_term':
  child_code='import os,signal,time; from pathlib import Path; signal.signal(signal.SIGTERM,signal.SIG_IGN); Path(os.environ["E2E_RUNNER_READY"]).touch(); time.sleep(120)'
 child=subprocess.Popen([sys.executable,'-c',child_code])
 if mode=='ignore_term':
  while not Path(os.environ['E2E_RUNNER_READY']).exists():time.sleep(.01)
 Path(os.environ['E2E_RUNNER_CHILD']).write_text(str(child.pid))
 time.sleep(120);sys.exit(0)
report=Path(sys.argv[sys.argv.index('--output-junit')+1])
if mode=='no_report':sys.exit(0)
if mode=='truncated':report.write_text('<testsuite><testcase');sys.exit(0)
reported=list(names)
if mode=='omitted':reported=reported[:-1]
if mode=='extra':reported.append('unknown-journey')
if mode=='duplicate_report':reported.append(reported[0])
inner={'skip':'<skipped/>','failure':'<failure/>','error':'<error/>'}.get(mode,'')
status='notrun' if mode=='notrun' else 'run'
report.write_text('<testsuite>'+''.join('<testcase name="'+name+'" status="'+status+'">'+inner+'</testcase>' for name in reported)+'</testsuite>')
sys.exit(8 if mode=='nonzero' else 0)
'''


class RunnerTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='phto-runner-')
        self.root = Path(self.temp.name)
        self.bin = self.root / 'bin'
        self.bin.mkdir()
        self.build = self.root / 'build'
        for binary in ('server/imagerd', 'imageradmin/imageradmin', 'imagestore/imagestore'):
            path = self.build / binary
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
        for tool in ('bash', 'python3', 'curl', 'openssl'):
            source = shutil.which(tool)
            self.assertIsNotNone(source, 'runner preflight tool required: ' + tool)
            (self.bin / tool).symlink_to(source)
        ctest = self.bin / 'ctest'
        ctest.write_text('#!' + sys.executable + '\n' + FAKE_CTEST)
        ctest.chmod(0o755)
        manifest = ROOT / 'tools/e2e-required-tests.json'
        self.names = json.loads(manifest.read_text())['smoke'] if manifest.exists() else ['journey-one', 'journey-two']
        self.env = dict(os.environ, PATH=str(self.bin), E2E_RUNNER_NAMES=json.dumps(self.names),
                        E2E_RUNNER_CHILD=str(self.root / 'child.pid'), E2E_RUNNER_READY=str(self.root / 'child.ready'))
        self.command = [sys.executable, str(RUNNER), '--build-dir', str(self.build), '--lane', 'smoke']

    def tearDown(self):
        self.temp.cleanup()

    def run_case(self, mode):
        return subprocess.run(self.command, env=dict(self.env, E2E_RUNNER_CASE=mode),
                              capture_output=True, text=True, timeout=15)

    def test_complete_success(self):
        result = self.run_case('success')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_invalid_success_reports_fail_closed(self):
        for mode in ('empty', 'duplicate_selection', 'absent_required', 'no_report', 'truncated',
                     'omitted', 'extra', 'duplicate_report', 'skip', 'failure', 'error', 'notrun', 'nonzero'):
            with self.subTest(mode=mode):
                result = self.run_case(mode)
                self.assertNotEqual(result.returncode, 0, mode + ': ' + result.stdout)

    def test_stale_report_is_never_success(self):
        report = self.build / 'Testing/e2e-smoke.xml'
        report.parent.mkdir()
        report.write_text('<testsuite><testcase name="stale"/></testsuite>')
        result = self.run_case('no_report')
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(report.exists())

    def test_interrupt_terminates_owned_children(self):
        self.interrupt_case('interrupt')

    def test_interrupt_terminates_term_ignoring_descendant(self):
        self.interrupt_case('ignore_term')

    def interrupt_case(self, mode):
        child = None
        process = subprocess.Popen(self.command, env=dict(self.env, E2E_RUNNER_CASE=mode),
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        try:
            deadline = time.monotonic() + 5
            path = self.root / 'child.pid'
            while not path.exists() and time.monotonic() < deadline:
                self.assertIsNone(process.poll())
                time.sleep(.02)
            self.assertTrue(path.exists(), 'fake CTest child startup barrier')
            child = int(path.read_text())
            process.send_signal(signal.SIGTERM)
            stdout, stderr = process.communicate(timeout=12)
            self.assertNotEqual(process.returncode, 0, stdout + stderr)
            deadline = time.monotonic() + 3
            while time.monotonic() < deadline:
                state = Path(f'/proc/{child}/stat')
                if state.exists():
                    if state.read_text().split()[2] == 'Z':
                        break
                else:
                    try:
                        os.kill(child, 0)
                    except ProcessLookupError:
                        break
                time.sleep(.02)
            else:
                self.fail('owned descendant is still running after runner interruption')
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)
            if child is not None:
                try:
                    os.kill(child, signal.SIGKILL)
                except ProcessLookupError:
                    pass


unittest.main()
