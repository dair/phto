#!/usr/bin/env python3
"""Run a nonempty CTest E2E selection and reject skipped required tests."""
import argparse
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import xml.etree.ElementTree as ET

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build-dir', type=Path, default=Path(__file__).resolve().parents[1] / 'build')
parser.add_argument('--lane', choices=('smoke', 'regression', 'extended', 'fault', 'large', 'media', 'proxy', 'all'), default='regression')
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
command = ['ctest', '--test-dir', str(build), '-L', 'e2e']
if args.lane != 'all':
    command += ['-L', args.lane]
selection = subprocess.run(command + ['--show-only=json-v1'], capture_output=True, text=True, check=True)
tests = json.loads(selection.stdout)['tests']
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
result = build / 'Testing' / f'e2e-{args.lane}.xml'
result.parent.mkdir(exist_ok=True)
result.unlink(missing_ok=True)
print(f'Running {len(tests)} {args.lane} tests; report: {result}', flush=True)
def interrupted(signum, frame):
    raise KeyboardInterrupt

signal.signal(signal.SIGTERM, interrupted)
run = subprocess.Popen(command + ['--output-on-failure', '-j', str(args.jobs), '--output-junit', str(result)],
                       start_new_session=True)
try:
    returncode = run.wait()
except KeyboardInterrupt:
    # Own a separate process group, so this cannot signal the caller's shell.
    try:
        os.killpg(run.pid, signal.SIGTERM)
        run.wait(timeout=10)
    except subprocess.TimeoutExpired:
        os.killpg(run.pid, signal.SIGKILL)
        run.wait()
    except ProcessLookupError:
        pass
    finally:
        # CTest can exit before a descendant that ignores TERM. Its process
        # group remains ours until those descendants exit; finish the cleanup.
        try:
            os.killpg(run.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
    raise SystemExit('FAIL: E2E run interrupted; owned process group terminated')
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
skipped = [case.get('name') for case in report.findall('.//testcase') if case.find('skipped') is not None]
if skipped:
    print('FAIL: required tests skipped: ' + ', '.join(skipped), file=sys.stderr)
    raise SystemExit(1)
if any(case.find('failure') is not None or case.find('error') is not None
       or case.get('status') in ('fail', 'failed', 'error', 'notrun') for case in cases):
    raise SystemExit('FAIL: result report contains failed or incomplete tests')
raise SystemExit(returncode)
