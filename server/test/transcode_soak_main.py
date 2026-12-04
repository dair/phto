"""server_transcode_soak_test driver (plan 0023 step 11, plan 0027 TC-R02). Started by test_transcode_soak.sh.in.

Two load phases against one imagerd (default transcode limits), each with ~75 distinct sources, uploads during the
load, mixed thumb/preview/full traffic, 304 and cache-hit traffic, aborted clients, a warm-up and a burst. /proc is
sampled throughout. See docs/testing/transcode-soak.md for the derivation of the bounds.
"""

import json
import random
import re
import shutil
import sys
import tempfile
import threading
import time
from pathlib import Path

sys.dont_write_bytecode = True  # a ctest run must not leave __pycache__ in the source tree
sys.path.insert(0, str(Path(__file__).resolve().parent))
from transcode_soak_client import Phase, judge  # noqa: E402
from transcode_soak_daemon import MIB, Daemon, Sampler  # noqa: E402
from transcode_soak_fixtures import Bases, build_items  # noqa: E402

(DAEMON_BIN, ADMIN_BIN, SOAK_MAKE, PROBE, HEIC_FIXTURE, NEF_FIXTURE, PORT, SECONDS) = sys.argv[1:9]
PORT = int(PORT)
SECONDS = float(SECONDS)

# ---- bounds (derivations in docs/testing/transcode-soak.md and DEPLOYMENT.md "Rendition memory") ----------------------
MAX_MEMORY_MB = 1024  # [transcode].max_memory_mb default: the reservation ceiling of all running jobs together
UPLOAD_DECODE_MB = 2 * 80 + 64  # two uploader threads x ~80 MiB validator decode (12 MP HEIC, DEPLOYMENT.md) + NEF
ALLOCATOR_SLACK_MB = 192  # glibc arena retention and fragmentation above the live decoder memory
RSS_MARGIN_MB = UPLOAD_DECODE_MB + ALLOCATOR_SLACK_MB
FD_TOLERANCE = 4
OMP_NUM_THREADS = 2  # as the DEPLOYMENT.md systemd unit sets it (the daemon is started with it)
THREADS_IN_POOL = 12  # [server].threads of the soak daemon
# libgomp keeps the idle team member of every thread that ran a LibRaw job: (OMP_NUM_THREADS - 1) per Crow worker
# (measured: 36 settled threads against a 24 baseline = +12) plus the eager worker and slack for lazy thread creation.
THREAD_TOLERANCE = THREADS_IN_POOL * (OMP_NUM_THREADS - 1) + 4
# A grid HEIC decode spawns one short-lived decoder thread per tile (51 for valid.heic, plan 0023 §8.2): two jobs at
# once plus the settled pool. Recorded, and only asserted against runaway growth.
PEAK_THREADS_SANITY = 24 + 2 * 70 + THREAD_TOLERANCE + 40
PLATEAU_RSS_MB = 48  # phase-2 settled RSS may exceed phase 1 by this much (allocator noise, not growth)
PLATEAU_HWM_MB = 96
SETTLE_SECONDS = 10

checks = 0


def check(ok, message):
    global checks
    if not ok:
        raise AssertionError(message)
    checks += 1
    print('PASS:', message, flush=True)


def settle(daemon, seconds=SETTLE_SECONDS):
    """Wait until no job runs or waits (three consecutive idle polls), then `seconds` more of idleness."""
    idle = 0
    deadline = time.monotonic() + 180
    while idle < 3 and time.monotonic() < deadline:
        s = daemon.stats()
        idle = idle + 1 if s['running'] == 0 and s['waiting'] == 0 else 0
        time.sleep(0.5)
    check(idle >= 3, 'transcode work drains to idle after the load')
    time.sleep(seconds)


def delete_all(daemon, items):
    bad = 0
    for item in items:
        if item.id and daemon.request('DELETE', '/items/' + item.id)[0] != 204:
            bad += 1
    return bad


def cache_files(daemon):
    return [p for p in (daemon.cache / 'r1').rglob('*') if p.is_file()]


def mib(kib_value):
    return kib_value / 1024


def main():
    work = Path(tempfile.mkdtemp(prefix='phto-tsoak-'))
    daemon = Daemon(DAEMON_BIN, ADMIN_BIN, work, PORT)
    sampler = None
    try:
        t_gen = time.monotonic()
        bases = Bases(work, SOAK_MAKE, HEIC_FIXTURE, NEF_FIXTURE)
        print(f'MEASURE base generation: {time.monotonic() - t_gen:.1f} s', flush=True)
        selfcheck(bases)
        daemon.write_config()
        daemon.start()
        time.sleep(2)
        baseline = daemon.resources()
        print('MEASURE baseline: ' + json.dumps(baseline), flush=True)

        sampler = Sampler(daemon)
        sampler.start()
        report = {'baseline': baseline, 'phases': []}
        settled = []
        for number, warm_size in ((1, 'thumb'), (2, 'preview')):
            t_start = time.monotonic()
            items = build_items(bases, number)
            phase = Phase(daemon, items, PROBE, random.Random(24 + number), f'phase{number}')
            mark = sampler.series[-1][0] if sampler.series else 0
            elapsed = phase.run(SECONDS, 6, warm_size, 1000 * number)
            warm = phase.warm_finish(wait_s=20)
            settle(daemon)
            after = daemon.resources()
            stats = daemon.stats()
            settled.append(after)
            deleted_bad = delete_all(daemon, items)
            time.sleep(1)
            leftover = len(cache_files(daemon))
            record = {
                'phase': number, 'load_s': round(elapsed, 1), 'counts': dict(phase.counts), 'warm': warm,
                'settled': after, 'peak_threads': sampler.peak(3, mark), 'peak_fds': sampler.peak(4, mark),
                'peak_rss_mib': round(mib(sampler.peak(1, mark)), 1), 'hwm_mib': round(mib(after['hwm_kib']), 1),
                'stats': {k: stats[k] for k in ('jobs_run', 'cache_bytes', 'cache_files', 'evictions', 'write_failures',
                                                'negative_entries', 'eager_generated', 'warm_generated')},
                'requests': stats['requests'], 'cache_files_after_delete': leftover,
                'latency_by_kind': latency_summary(phase), 'seconds_total': round(time.monotonic() - t_start, 1),
            }
            report['phases'].append(record)
            print(f'MEASURE phase {number}: ' + json.dumps(record), flush=True)
            for message in phase.failures[:20]:
                print('FAILURE:', message, flush=True)
            check(not phase.failures, f'phase {number}: every response is a valid image, 304, expected 503 (no 500)')
            check(phase.counts['uploads'] == len(items), f'phase {number}: all {len(items)} sources uploaded')
            check(deleted_bad == 0, f'phase {number}: every item deleted (204)')
            check(phase.counts['200'] >= SECONDS * 1.5, f'phase {number}: renditions served ({phase.counts["200"]}, '
                  f'at least {SECONDS * 1.5:.0f})')
            check(phase.counts['304'] >= 5, f'phase {number}: 304 revalidations exercised ({phase.counts["304"]})')
            check(phase.counts['200_repeat'] >= 5, f'phase {number}: repeat (cache-hit) answers identical')
            check(phase.counts['decode_checked'] >= max(5, SECONDS // 4), f'phase {number}: sampled answers fully decoded by image_probe')
            check(phase.counts['aborted'] >= 1, f'phase {number}: aborted-client requests exercised')
            check(warm['state'] in ('done', 'cancelled'), f'phase {number}: warm-up ended ({warm["state"]})')
            check(stats['write_failures'] == 0, f'phase {number}: no derivative write failures')
            check(leftover == 0, f'phase {number}: delete purges every derivative ({leftover} left)')
            check(not list((daemon.cache / 'tmp').iterdir()), f'phase {number}: cache tmp/ is empty')

        sampler.stop()
        final = daemon.resources()
        report['final'] = final
        report['peaks'] = {
            'rss_mib': round(mib(sampler.peak(1)), 1), 'hwm_mib': round(mib(final['hwm_kib']), 1),
            'threads': sampler.peak(3), 'fds': sampler.peak(4), 'reserved_mib': round(sampler.reserved_max / MIB, 1),
            'running': sampler.running_max, 'waiting': sampler.waiting_max,
            'cache_mib': round(sampler.cache_bytes_max / MIB, 1),
        }
        print('MEASURE final: ' + json.dumps(report['peaks']), flush=True)
        report['series_10s'] = series(sampler, 10)
        print('MEASURE series (per 10 s: t, max RSS MiB, max threads, max FDs): ' + json.dumps(report['series_10s']),
              flush=True)

        # ---- assertions on the resource series -------------------------------------------------------------------
        bound_kib = baseline['rss_kib'] + (MAX_MEMORY_MB + RSS_MARGIN_MB) * 1024
        print(f'MEASURE rss bound: baseline {mib(baseline["rss_kib"]):.0f} MiB + {MAX_MEMORY_MB} (max_memory_mb) + '
              f'{RSS_MARGIN_MB} (upload decodes {UPLOAD_DECODE_MB} + allocator slack {ALLOCATOR_SLACK_MB}) = '
              f'{mib(bound_kib):.0f} MiB; measured VmHWM {mib(final["hwm_kib"]):.0f} MiB', flush=True)
        check(final['hwm_kib'] <= bound_kib, 'peak RSS (VmHWM) below baseline + max_memory_mb + margin')
        check(sampler.reserved_max <= MAX_MEMORY_MB * MIB, 'reserved bytes never exceed max_memory_mb')
        check(sampler.running_max <= 2, 'at most max_concurrent (2) jobs ever ran at once')
        check(sampler.waiting_max <= 4, 'at most max_waiting (4) requests ever waited')
        check(not sampler.errors, 'every /proc and /stats sample succeeded: ' + '; '.join(sampler.errors[:3]))
        for number, after in enumerate(settled, 1):
            check(after['fds'] <= baseline['fds'] + FD_TOLERANCE,
                  f'phase {number}: FD count back to baseline ({after["fds"]} vs {baseline["fds"]} + {FD_TOLERANCE})')
            check(after['threads'] <= baseline['threads'] + THREAD_TOLERANCE,
                  f'phase {number}: thread count back to baseline ({after["threads"]} vs {baseline["threads"]} + '
                  f'{THREAD_TOLERANCE})')
        check(sampler.peak(3) <= PEAK_THREADS_SANITY,
              f'thread peak {sampler.peak(3)} (grid HEIC tiles) stays bounded (sanity limit {PEAK_THREADS_SANITY})')
        check(settled[1]['fds'] <= settled[0]['fds'] + 2, 'FD count does not grow between the two phases')
        check(settled[1]['threads'] <= settled[0]['threads'] + 2, 'thread count does not grow between the two phases')
        check(settled[1]['rss_kib'] <= settled[0]['rss_kib'] + PLATEAU_RSS_MB * 1024,
              f'settled RSS plateaus: phase 2 {mib(settled[1]["rss_kib"]):.0f} MiB vs phase 1 '
              f'{mib(settled[0]["rss_kib"]):.0f} MiB (+{PLATEAU_RSS_MB} MiB allowed)')
        check(settled[1]['hwm_kib'] <= settled[0]['hwm_kib'] + PLATEAU_HWM_MB * 1024,
              'peak RSS does not keep growing between the two phases')

        # ---- drain with transcodes in flight ---------------------------------------------------------------------
        check(drain_with_work(daemon, bases) == 0, 'SIGTERM with cold renditions in flight drains and exits 0')
        scan_log(daemon, report)
        report['seconds'] = round(time.monotonic() - t_gen, 1)
        print('MEASURE report: ' + json.dumps(report), flush=True)
        print(f'Results: {checks} soak assertions passed in {report["seconds"]} s')
    except BaseException:
        if sampler:
            sampler.stop()
        daemon.kill()
        log = work / 'daemon.log'
        if log.exists():
            print(log.read_text(errors='replace')[-6000:])
        raise
    finally:
        daemon.kill()
        shutil.rmtree(work, ignore_errors=True)


def series(sampler, bucket):
    """Per `bucket` seconds: [t, max RSS MiB, max threads, max fds] of the sampled /proc series."""
    out = {}
    for t, rss, _, threads, fds in sampler.series:
        row = out.setdefault(int(t // bucket) * bucket, [0.0, 0, 0])
        row[0], row[1], row[2] = max(row[0], mib(rss)), max(row[1], threads), max(row[2], fds)
    return [[t, round(r[0]), r[1], r[2]] for t, r in sorted(out.items())]


def selfcheck(bases):
    """The response judge must accept a good image and reject truncation, a wrong type and a wrong size."""
    jpg, w, h = bases.jpeg[0]
    png, pw, ph = bases.png[1]
    check(judge(jpg, 'image/jpeg', 'image/jpeg', max(w, h)) is None, 'judge accepts a complete JPEG')
    check(judge(png, 'image/png', 'image/png', max(pw, ph)) is None, 'judge accepts a complete PNG')
    check(judge(jpg[:-100], 'image/jpeg', 'image/jpeg', None) is not None, 'judge rejects a truncated JPEG')
    check(judge(png[:-100], 'image/png', 'image/png', None) is not None, 'judge rejects a truncated PNG')
    check(judge(jpg, 'image/jpeg', 'image/png', None) is not None, 'judge rejects a wrong Content-Type')
    check(judge(jpg, 'image/jpeg', 'image/jpeg', 512) is not None, 'judge rejects a wrong long edge')


# Lines imagerd may legitimately write to stderr during this workload (everything else fails the test).
KNOWN_LOG = [
    (re.compile(r'^imagerd: serving HTTP on '), 'startup banner'),
    (re.compile(r'\[ERROR   \] An uncaught exception occurred: write: Broken pipe$'), 'client went away mid-response'),
    (re.compile(r'\[ERROR   \] asio\.system:32 - happened while sending buffers$'), 'client went away mid-response'),
    (re.compile(r'^libpng warning: IDAT: Too much image data$'), 'PNG validator on an Adam7 upload'),
    (re.compile(r'^unknown file: data corrupted at \d+$'), 'LibRaw on a damaged NEF'),
    (re.compile(r'^imagerd: signal 15, draining \(up to \d+s\)$'), 'drain at the end of the test'),
    (re.compile(r'^imagerd: shutdown complete$'), 'drain at the end of the test'),
]


def scan_log(daemon, report):
    counts, unknown = {}, []
    for line in (daemon.work / 'daemon.log').read_text(errors='replace').splitlines():
        if not line.strip():
            continue
        for pattern, label in KNOWN_LOG:
            if pattern.search(line):
                counts[label] = counts.get(label, 0) + 1
                break
        else:
            unknown.append(line)
    report['log'] = counts
    print('MEASURE daemon log: ' + json.dumps(counts), flush=True)
    for line in unknown[:10]:
        print('UNEXPECTED LOG LINE:', line, flush=True)
    check(not unknown, f'daemon log holds only known lines ({len(unknown)} unexpected)')


def latency_summary(phase):
    out = {}
    for took, kind, size in phase.latency:
        out.setdefault(f'{kind}/{size}', []).append(took)
    return {k: {'n': len(v), 'max_s': round(max(v), 2), 'mean_s': round(sum(v) / len(v), 2)} for k, v in sorted(out.items())}


def drain_with_work(daemon, bases):
    """Upload fresh cold items, start their renditions on several threads, SIGTERM 0.3 s later; the exit code."""
    items = build_items(bases, 3)
    heavy = [i for i in items if i.kind in ('heic', 'nef', 'nefdmg', 'heicgen')][:8]
    phase = Phase(daemon, heavy, '', random.Random(3), 'drain')
    for t in phase.upload_all(heavy, 4):
        t.join()
    check(phase.counts['uploads'] == len(heavy), 'drain: cold sources uploaded')
    outcomes = []

    def go(item):
        try:
            status, _, _ = daemon.request('GET', f'/items/{item.id}/content?size=preview&format=jpeg', timeout=60)
            outcomes.append(status)
        except OSError:
            outcomes.append('closed')

    threads = [threading.Thread(target=go, args=(i,)) for i in heavy[:6]]
    for t in threads:
        t.start()
    time.sleep(0.3)
    code = daemon.terminate(timeout=60)
    for t in threads:
        t.join(timeout=60)
    print('MEASURE drain outcomes: ' + json.dumps(outcomes), flush=True)
    check(all(o in (200, 503, 'closed') for o in outcomes), 'drain: in-flight requests end 200, 503 or closed only')
    return code


main()
