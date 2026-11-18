#!/usr/bin/env python3
"""Run a nonempty CTest E2E selection and reject skipped required tests."""
import argparse
import fcntl
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET


def interrupted(signum, frame):
    raise KeyboardInterrupt


def terminate_group(process):
    """Only signal the separate process group created by this runner."""
    try:
        os.killpg(process.pid, signal.SIGTERM)
        process.wait(timeout=10)
    except subprocess.TimeoutExpired:
        os.killpg(process.pid, signal.SIGKILL)
        process.wait()
    except ProcessLookupError:
        pass
    finally:
        # The parent can exit before a descendant that ignores TERM.
        try:
            os.killpg(process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass


def run_owned(command, capture=False):
    process = subprocess.Popen(command, start_new_session=True,
                               stdout=subprocess.PIPE if capture else None,
                               stderr=subprocess.PIPE if capture else None, text=True)
    try:
        stdout, stderr = process.communicate()
        return subprocess.CompletedProcess(command, process.returncode, stdout, stderr)
    finally:
        # Also covers discovery interruption and failed/timeout CTest runs.
        terminate_group(process)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, default=Path(__file__).resolve().parents[1] / 'build')
    parser.add_argument('--lane', choices=('smoke', 'regression', 'extended', 'fault', 'large', 'media', 'proxy', 'soak', 'all'), default='regression')
    parser.add_argument('--jobs', type=int, default=4)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    for tool in ('ctest', 'bash', 'python3', 'curl', 'openssl'):
        if not shutil.which(tool):
            raise SystemExit(f'FAIL: required E2E tool missing: {tool}')
    build = args.build_dir.resolve()
    for binary in ('server/imagerd', 'imageradmin/imageradmin', 'imagestore/imagestore'):
        if not (build / binary).is_file():
            raise SystemExit(f'FAIL: build required binary first: {build / binary}')

    signal.signal(signal.SIGTERM, interrupted)
    signal.signal(signal.SIGINT, interrupted)
    # Fixed ports are shared by builds/clones owned by this user. Keep the
    # inode after unlock: unlinking a flock file permits two independent locks.
    # An override supports isolated network namespaces and black-box tests.
    lock_path = Path(os.environ.get('PHTO_E2E_LOCK_FILE',
                         str(Path(tempfile.gettempdir()) / f'phto-e2e-{os.getuid()}.lock')))
    with lock_path.open('a') as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise SystemExit('FAIL: another E2E runner owns the fixed ports; serialize runs across builds')
        return run_selection(args, build)


def run_selection(args, build):
    result = build / 'Testing' / f'e2e-{args.lane}.xml'
    result.parent.mkdir(exist_ok=True)
    # Discovery can itself fail/be interrupted: stale success must go first.
    result.unlink(missing_ok=True)
    command = ['ctest', '--test-dir', str(build), '-L', 'e2e']
    if args.lane != 'soak':
        command += ['-LE', '^soak$']
    if args.lane != 'all':
        command += ['-L', args.lane]
    selection = run_owned(command + ['--show-only=json-v1'], capture=True)
    if selection.returncode:
        raise SystemExit(f'FAIL: CTest discovery failed: {selection.stderr}')
    try:
        tests = json.loads(selection.stdout)['tests']
    except (ValueError, KeyError, TypeError) as error:
        raise SystemExit(f'FAIL: malformed CTest selection: {error}')
    if not tests:
        raise SystemExit(f'FAIL: no registered tests selected for {args.lane}; configure the build first')
    selected = [test['name'] for test in tests]
    if len(selected) != len(set(selected)):
        raise SystemExit('FAIL: duplicate names in CTest selection')
    manifest = Path(__file__).with_name('e2e-required-tests.json')
    if manifest.exists():
        required = set(json.loads(manifest.read_text()).get(args.lane, []))
        absent = required - set(selected)
        if absent:
            raise SystemExit('FAIL: required journeys absent from selection: ' + ', '.join(sorted(absent)))
    print(f'Running {len(tests)} {args.lane} tests; report: {result}', flush=True)
    run = run_owned(command + ['--output-on-failure', '-j', str(args.jobs), '--output-junit', str(result)])
    if not result.is_file():
        raise SystemExit('FAIL: CTest did not create a result report')
    try:
        report = ET.parse(result)
    except ET.ParseError as error:
        raise SystemExit(f'FAIL: malformed/incomplete CTest result report: {error}')
    cases = report.findall('.//testcase')
    reported = [case.get('name') for case in cases]
    if len(reported) != len(set(reported)) or set(reported) != set(selected):
        raise SystemExit('FAIL: reported test cases do not match the selected test set')
    skipped = [case.get('name') for case in cases if case.find('skipped') is not None]
    if skipped:
        raise SystemExit('FAIL: required tests skipped: ' + ', '.join(skipped))
    if any(case.find('failure') is not None or case.find('error') is not None
           or case.get('status') in ('fail', 'failed', 'error', 'notrun') for case in cases):
        raise SystemExit('FAIL: result report contains failed or incomplete tests')
    return run.returncode


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        raise SystemExit('FAIL: E2E run interrupted; owned process groups terminated')
