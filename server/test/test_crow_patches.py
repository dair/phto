#!/usr/bin/env python3
"""GAP-26: apply every configured Crow patch to a pristine cached revision."""
import hashlib
import io
from pathlib import Path
import re
import subprocess
import sys
import tarfile
import tempfile

root, cached = (Path(value).resolve() for value in sys.argv[1:])
cmake = (root / 'CMakeLists.txt').read_text()
tag = re.search(r'GIT_REPOSITORY https://github.com/CrowCpp/Crow.git\s+GIT_TAG (\S+)', cmake).group(1)
patch_names = re.findall(r'third_party/crow/(crow-[\w-]+\.patch)', cmake)
assert len(patch_names) == len(set(patch_names)) == 6, patch_names
revision = subprocess.check_output(['git', '-C', str(cached), 'rev-parse', tag + '^{commit}'], text=True).strip()
assert subprocess.check_output(['git', '-C', str(cached), 'rev-parse', 'HEAD'], text=True).strip() == revision
archive = subprocess.check_output(['git', '-C', str(cached), 'archive', revision])
with tempfile.TemporaryDirectory(prefix='phto-crow-pristine-') as temp:
    destination = Path(temp)
    with tarfile.open(fileobj=io.BytesIO(archive)) as source:
        source.extractall(destination, filter='data')
    headers = destination / 'include/crow'
    def hashes(location=headers):
        return {str(path.relative_to(location)): hashlib.sha256(path.read_bytes()).hexdigest()
                for path in location.rglob('*') if path.is_file()}
    original = hashes()
    patches = [root / 'third_party/crow' / name for name in patch_names]
    command = ['cmake', '-DPATCH_FILES=' + '|'.join(map(str, patches)),
               '-DSOURCE_DIR=' + str(destination), '-P', str(root / 'third_party/crow/apply_patch.cmake')]
    first = subprocess.run(command, capture_output=True, text=True, timeout=30)
    assert first.returncode == 0, first.stdout + first.stderr
    patched = hashes()
    assert patched != original, 'pristine headers must actually change'
    assert first.stdout.count('-- Applied Crow patch ') == 6, first.stdout
    second = subprocess.run(command, capture_output=True, text=True, timeout=30)
    assert second.returncode == 0, second.stdout + second.stderr
    assert second.stdout.count('already applied') == 6, second.stdout
    assert hashes() == patched, 'reconfigure changes already-patched bytes'
    for count in range(1, len(patches)):
        partial = destination / f'prefix-{count}'
        partial.mkdir()
        with tarfile.open(fileobj=io.BytesIO(archive)) as source:
            source.extractall(partial, filter='data')
        prefix_command = ['cmake', '-DPATCH_FILES=' + '|'.join(map(str, patches[:count])),
                          '-DSOURCE_DIR=' + str(partial), '-P', str(root / 'third_party/crow/apply_patch.cmake')]
        prefix = subprocess.run(prefix_command, capture_output=True, text=True, timeout=30)
        assert prefix.returncode == 0, prefix.stdout + prefix.stderr
        upgrade = list(command)
        upgrade[2] = '-DSOURCE_DIR=' + str(partial)
        result = subprocess.run(upgrade, capture_output=True, text=True, timeout=30)
        assert result.returncode == 0, result.stdout + result.stderr
        assert result.stdout.count('-- Applied Crow patch ') == len(patches)-count, result.stdout
        assert hashes(partial/'include/crow') == patched, 'partial-prefix upgrade differs from clean full series'
    header = headers/'http_connection.h'
    header.write_text(header.read_text().replace('remote_ip_address_', 'intentionally_incompatible_peer_'))
    damaged = hashes()
    result = subprocess.run(command, capture_output=True, text=True, timeout=30)
    assert result.returncode != 0, 'incompatible tree must not be silently marked already patched'
    assert hashes() == damaged, 'failed recognition must not reverse live source hunks'
    print('PASS GAP-26: six pristine patches, five incremental prefixes, idempotence and incompatible-tree rejection; no download')
