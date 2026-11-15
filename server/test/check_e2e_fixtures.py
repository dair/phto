#!/usr/bin/env python3
"""Verify repository fixture identity without invoking application validators."""
import hashlib
import json
from pathlib import Path
import sys

root = Path(sys.argv[1]).resolve()
manifest = json.loads((root / 'server/test/e2e-fixtures.json').read_text())
assert manifest['schema_version'] == 1
assert len(manifest['fixtures']) == 6
for entry in manifest['fixtures']:
    path = (root / entry['path']).resolve()
    assert path.is_relative_to(root), 'fixture escapes repository'
    assert path.is_file(), f'required fixture missing: {entry["path"]}'
    data = path.read_bytes()
    assert len(data) == entry['size_bytes'], f'fixture size changed: {entry["path"]}'
    assert hashlib.sha256(data).hexdigest() == entry['sha256'], f'fixture hash changed: {entry["path"]}'
    print(f'PASS: {entry["format"]} fixture identity ({len(data)} bytes)')
