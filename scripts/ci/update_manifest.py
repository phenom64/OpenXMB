#!/usr/bin/env python3
"""Build and sign OpenXMB System Update manifests.

For each platform package this writes ``openxmb-update-<platform>.json``
and its minisign signature ``openxmb-update-<platform>.json.minisig``. When
the previous release's package is supplied, it also writes
``openxmb-update-<platform>-from-<old>.tar``: the files that changed, each
compressed with zstd (``<path>.zst``) or, where it is smaller, as a
``zstd --patch-from`` patch against the old file (``<path>.zstpatch``).

Signing uses an Ed25519 secret key (32-byte seed) given as base64 in the
environment variable named by --key-env. Signatures are minisign "Ed"
signatures and verify with ``minisign -V -m <file> -P <public key>``.

    python update_manifest.py keygen                 # prints a new key pair
    python update_manifest.py build --version 0.4.0-beta.5 --platform windows-x86_64 \\
        --package OpenXMB-0.4.0-beta.5-windows-x86_64.zip --base-url https://... \\
        [--previous OpenXMB-0.4.0-beta.4-windows-x86_64.zip --previous-version 0.4.0-beta.4] \\
        --notes notes.md --out dist/release
"""
import argparse
import base64
import hashlib
import io
import json
import os
import secrets
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
import zipfile
from pathlib import Path

# ---- Ed25519 (RFC 8032 section 6 reference) ----
P = 2**255 - 19
L = 2**252 + 27742317777372353535851937790883648493
D = -121665 * pow(121666, P - 2, P) % P
SQRT_M1 = pow(2, (P - 1) // 4, P)


def _add(a, b):
    x1, y1, z1, t1 = a
    x2, y2, z2, t2 = b
    A = (y1 - x1) * (y2 - x2) % P
    B = (y1 + x1) * (y2 + x2) % P
    C = 2 * t1 * t2 * D % P
    Dd = 2 * z1 * z2 % P
    E, F, G, H = B - A, Dd - C, Dd + C, B + A
    return (E * F % P, G * H % P, F * G % P, E * H % P)


def _mul(s, p):
    q = (0, 1, 1, 0)
    while s:
        if s & 1:
            q = _add(q, p)
        p = _add(p, p)
        s >>= 1
    return q


def _recover_x(y, sign):
    x2 = (y * y - 1) * pow(D * y * y + 1, P - 2, P)
    x = pow(x2, (P + 3) // 8, P)
    if (x * x - x2) % P:
        x = x * SQRT_M1 % P
    if x & 1 != sign:
        x = P - x
    return x


_GY = 4 * pow(5, P - 2, P) % P
_GX = _recover_x(_GY, 0)
G = (_GX, _GY, 1, _GX * _GY % P)


def _encode(p):
    zinv = pow(p[2], P - 2, P)
    x, y = p[0] * zinv % P, p[1] * zinv % P
    return int.to_bytes(y | ((x & 1) << 255), 32, 'little')


def _expand(seed):
    h = hashlib.sha512(seed).digest()
    a = int.from_bytes(h[:32], 'little')
    a &= (1 << 254) - 8
    a |= 1 << 254
    return a, h[32:]


def public_key(seed):
    return _encode(_mul(_expand(seed)[0], G))


def sign(seed, message):
    a, prefix = _expand(seed)
    A = _encode(_mul(a, G))
    r = int.from_bytes(hashlib.sha512(prefix + message).digest(), 'little') % L
    R = _encode(_mul(r, G))
    k = int.from_bytes(hashlib.sha512(R + A + message).digest(), 'little') % L
    return R + int.to_bytes((r + k * a) % L, 32, 'little')


def key_id(seed):
    # minisign ids are random; derive a stable one from the public key.
    return hashlib.sha512(public_key(seed)).digest()[:8]


def minisign_public(seed):
    raw = b'Ed' + key_id(seed) + public_key(seed)
    return 'untrusted comment: OpenXMB update key\n' + base64.b64encode(raw).decode() + '\n'


def minisign_sign(seed, data, trusted_comment):
    sig = sign(seed, data)
    line = base64.b64encode(b'Ed' + key_id(seed) + sig).decode()
    glob = base64.b64encode(sign(seed, sig + trusted_comment.encode())).decode()
    return f'untrusted comment: signature from OpenXMB update key\n{line}\ntrusted comment: {trusted_comment}\n{glob}\n'


# ---- packages ----
def sha512_file(path):
    h = hashlib.sha512()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def extract(package, into):
    """Unpack a release package to a plain file tree (zip, tar.gz or dmg contents dir)."""
    package = Path(package)
    if package.is_dir():
        shutil.copytree(package, into, dirs_exist_ok=True)
    elif package.suffix == '.zip':
        with zipfile.ZipFile(package) as z:
            z.extractall(into)
    elif package.name.endswith(('.tar.gz', '.tgz', '.tar')):
        with tarfile.open(package) as t:
            t.extractall(into, filter='data')
    else:
        raise SystemExit(f'Cannot unpack {package.name}; pass the unpacked application folder instead')
    # Packages hold one top-level folder; files are relative to it.
    entries = [e for e in Path(into).iterdir()]
    return entries[0] if len(entries) == 1 and entries[0].is_dir() else Path(into)


def tree(root):
    out = {}
    for path in sorted(Path(root).rglob('*')):
        if path.is_file() and not path.is_symlink():
            out[path.relative_to(root).as_posix()] = path
    return out


def zstd(*args):
    subprocess.run(['zstd', '-q', '-f', *map(str, args)], check=True)


def build_delta(old_root, new_root, out_tar):
    old, new = tree(old_root), tree(new_root)
    files, removed = [], sorted(set(old) - set(new))
    with tempfile.TemporaryDirectory() as tmp, tarfile.open(out_tar, 'w', format=tarfile.PAX_FORMAT) as tar:
        for rel, path in new.items():
            new_hash = sha512_file(path)
            old_hash = sha512_file(old[rel]) if rel in old else None
            if old_hash == new_hash:
                continue
            entry = {'path': rel, 'size': path.stat().st_size, 'sha512': new_hash}
            full = Path(tmp) / 'full.zst'
            zstd('-19', '--long=27', path, '-o', full)
            best, name = full, rel + '.zst'
            if old_hash:
                patch = Path(tmp) / 'patch.zst'
                zstd('-19', '--long=27', '--patch-from', old[rel], path, '-o', patch)
                if patch.stat().st_size < full.stat().st_size:
                    best, name = patch, rel + '.zstpatch'
                    entry['from_sha512'] = old_hash
            tar.add(best, arcname=name)
            files.append(entry)
    return files, removed


def build(args):
    seed_b64 = os.environ.get(args.key_env, '')
    if not seed_b64:
        raise SystemExit(f'{args.key_env} is not set; refusing to publish an unsigned manifest')
    seed = base64.b64decode(seed_b64)
    if len(seed) != 32:
        raise SystemExit(f'{args.key_env} must hold a base64 32-byte Ed25519 seed')
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    package = Path(args.package)
    manifest = {
        'format': 1,
        'version': args.version,
        'prerelease': '-' in args.version,
        'platform': args.platform,
        'released': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()),
        'notes': Path(args.notes).read_text(encoding='utf-8') if args.notes else '',
        'full': {'url': f'{args.base_url}/{package.name}', 'size': package.stat().st_size, 'sha512': sha512_file(package)},
        'deltas': [],
    }
    if args.previous:
        with tempfile.TemporaryDirectory() as old_dir, tempfile.TemporaryDirectory() as new_dir:
            old_root, new_root = extract(args.previous, old_dir), extract(package, new_dir)
            name = f'openxmb-update-{args.platform}-from-{args.previous_version}.tar'
            files, removed = build_delta(old_root, new_root, out / name)
            manifest['deltas'].append({'from': args.previous_version, 'url': f'{args.base_url}/{name}',
                                       'size': (out / name).stat().st_size, 'sha512': sha512_file(out / name),
                                       'files': files, 'removed': removed})
    body = (json.dumps(manifest, indent=1, ensure_ascii=False) + '\n').encode('utf-8')
    target = out / f'openxmb-update-{args.platform}.json'
    target.write_bytes(body)
    comment = f'timestamp:{int(time.time())}\tfile:{target.name}\tversion:{args.version}'
    (out / (target.name + '.minisig')).write_text(minisign_sign(seed, body, comment), encoding='utf-8')
    print(target)


def main():
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(dest='command', required=True)
    sub.add_parser('keygen')
    b = sub.add_parser('build')
    b.add_argument('--version', required=True)
    b.add_argument('--platform', required=True)
    b.add_argument('--package', required=True)
    b.add_argument('--base-url', required=True)
    b.add_argument('--previous')
    b.add_argument('--previous-version')
    b.add_argument('--notes')
    b.add_argument('--out', default='dist/release')
    b.add_argument('--key-env', default='OPENXMB_UPDATE_SIGNING_KEY')
    s = sub.add_parser('sign')
    s.add_argument('file')
    s.add_argument('--key-env', default='OPENXMB_UPDATE_SIGNING_KEY')
    args = parser.parse_args()
    if args.command == 'keygen':
        seed = secrets.token_bytes(32)
        print('Secret (store as the OPENXMB_UPDATE_SIGNING_KEY repository secret; never commit it):')
        print(base64.b64encode(seed).decode())
        print('Public key (commit as packaging/update-key.pub):')
        print(minisign_public(seed), end='')
    elif args.command == 'sign':
        seed = base64.b64decode(os.environ[args.key_env])
        data = Path(args.file).read_bytes()
        Path(args.file + '.minisig').write_text(minisign_sign(seed, data, f'file:{Path(args.file).name}'), encoding='utf-8')
    else:
        if args.previous and not args.previous_version:
            raise SystemExit('--previous needs --previous-version')
        build(args)


if __name__ == '__main__':
    sys.exit(main())
