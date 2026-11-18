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
def hold():
 child_code='import signal,time; signal.signal(signal.SIGTERM,signal.SIG_IGN); time.sleep(120)'
 child=subprocess.Popen([sys.executable,'-c',child_code])
 Path(os.environ['E2E_RUNNER_CHILD']).write_text(str(child.pid))
 time.sleep(120)
if mode=='phase_discovery':hold()
if '--show-only=json-v1' in sys.argv:
 if mode=='empty': names=[]
 if mode=='duplicate_selection': names=names+names[:1]
 if mode=='absent_required': names=names[:-1]
 print(json.dumps({'tests':[{'name':name} for name in names]}));sys.exit(0)
if mode in ('phase_fixture','phase_startup'):hold()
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
if mode=='phase_publication':
 report.write_text('<testsuite><testcase')
 hold()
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
                        E2E_RUNNER_CHILD=str(self.root / 'child.pid'), E2E_RUNNER_READY=str(self.root / 'child.ready'),
                        PHTO_E2E_LOCK_FILE=str(self.root / 'runner.lock'))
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

    def test_interrupt_at_each_owned_phase(self):
        for mode in ('phase_discovery', 'phase_fixture', 'phase_startup', 'phase_publication'):
            for signum in (signal.SIGINT, signal.SIGTERM):
                with self.subTest(mode=mode, signal=signum):
                    (self.root / 'child.pid').unlink(missing_ok=True)
                    self.interrupt_case(mode, signum)

    def test_discovery_interruption_removes_stale_report(self):
        report = self.build / 'Testing/e2e-smoke.xml'
        report.parent.mkdir()
        report.write_text('<testsuite><testcase name="stale"/></testsuite>')
        self.interrupt_case('phase_discovery')
        self.assertFalse(report.exists())

    def test_competing_run_does_not_signal_owner(self):
        owner = subprocess.Popen(self.command, env=dict(self.env, E2E_RUNNER_CASE='interrupt'),
                                 stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        child = None
        try:
            deadline = time.monotonic() + 5
            while not (self.root / 'child.pid').exists() and time.monotonic() < deadline:
                self.assertIsNone(owner.poll())
                time.sleep(.02)
            self.assertTrue((self.root / 'child.pid').exists())
            child = int((self.root / 'child.pid').read_text())
            competitor = self.run_case('success')
            self.assertNotEqual(competitor.returncode, 0)
            self.assertIn('another E2E runner', competitor.stderr)
            self.assertIsNone(owner.poll(), 'competing run must not kill the lock owner')
            os.kill(child, 0)
            owner.send_signal(signal.SIGTERM)
            owner.communicate(timeout=12)
            self.assertNotEqual(owner.returncode, 0)
            self.assertEqual(self.run_case('success').returncode, 0, 'lock released after interruption')
        finally:
            if owner.poll() is None:
                owner.send_signal(signal.SIGTERM)
                owner.communicate(timeout=12)
            if child:
                try:
                    os.kill(child, signal.SIGKILL)
                except ProcessLookupError:
                    pass

    def test_real_ctest_timeout_cannot_succeed(self):
        ctest = shutil.which('ctest')
        self.assertIsNotNone(ctest)
        (self.bin / 'ctest').unlink()
        (self.bin / 'ctest').symlink_to(ctest)
        child_path = self.root / 'timeout-child.pid'
        code = ('import subprocess,sys,time; from pathlib import Path; '
                'child=subprocess.Popen([sys.executable,"-c","import time; time.sleep(120)"]); '
                f'Path({str(child_path)!r}).write_text(str(child.pid)); time.sleep(120)')
        lines = []
        for index, name in enumerate(self.names):
            body = code if index == 0 else 'pass'
            lines.append(f'add_test({name} "{sys.executable}" -c [==[{body}]==])')
            lines.append(f'set_tests_properties({name} PROPERTIES LABELS "e2e;smoke" TIMEOUT 1)')
            if index == 0:
                lines.append(f'set_tests_properties({name} PROPERTIES FIXTURES_SETUP owned_fixture)')
            else:
                lines.append(f'set_tests_properties({name} PROPERTIES FIXTURES_REQUIRED owned_fixture)')
        (self.build / 'CTestTestfile.cmake').write_text('\n'.join(lines))
        try:
            result = self.run_case('success')
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertTrue(child_path.exists(), 'actual CTest child reached timeout fixture')
            self.assertIn('Timeout', result.stdout)
            self.assert_child_gone(int(child_path.read_text()))
        finally:
            if child_path.exists():
                try:
                    os.kill(int(child_path.read_text()), signal.SIGKILL)
                except ProcessLookupError:
                    pass

    def test_real_ctest_all_excludes_optional_hour_soak(self):
        ctest = shutil.which('ctest')
        self.assertIsNotNone(ctest)
        (self.bin / 'ctest').unlink()
        (self.bin / 'ctest').symlink_to(ctest)
        names = json.loads((ROOT / 'tools/e2e-required-tests.json').read_text())['all']
        marker = self.root / 'hour-test-was-launched'
        lines = []
        for name in names:
            lines.append(f'add_test({name} "{sys.executable}" -c pass)')
            lines.append(f'set_tests_properties({name} PROPERTIES LABELS e2e)')
        code = f'from pathlib import Path; Path({str(marker)!r}).touch(); raise SystemExit(1)'
        lines.append(f'add_test(server_model_soak_test "{sys.executable}" -c [==[{code}]==])')
        lines.append('set_tests_properties(server_model_soak_test PROPERTIES LABELS "e2e;soak")')
        (self.build / 'CTestTestfile.cmake').write_text('\n'.join(lines))
        command = list(self.command)
        command[-1] = 'all'
        result = subprocess.run(command, env=dict(self.env, E2E_RUNNER_CASE='success'),
                                capture_output=True, text=True, timeout=15)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertFalse(marker.exists(), 'ordinary all must not launch the explicitly enabled hour test')

    def assert_child_gone(self, child):
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline:
            state = Path(f'/proc/{child}/stat')
            if state.exists():
                if state.read_text().split()[2] == 'Z':
                    return
            else:
                try:
                    os.kill(child, 0)
                except ProcessLookupError:
                    return
            time.sleep(.02)
        self.fail('owned descendant is still running after runner completion')

    def interrupt_case(self, mode, signum=signal.SIGTERM):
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
            process.send_signal(signum)
            stdout, stderr = process.communicate(timeout=12)
            self.assertNotEqual(process.returncode, 0, stdout + stderr)
            self.assert_child_gone(child)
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
