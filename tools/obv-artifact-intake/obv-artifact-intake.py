#!/usr/bin/env python3
"""Read-only OBV ZIP/SHA256SUMS intake; optional full Git bundle identity.
Use separately established pins, never pins obtained from the inspected ZIP.
No extraction to user paths, checkout, payload execution, network or CI.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import struct
import subprocess
import tempfile
import time
import unicodedata
import zipfile
import zlib

VERSION = '0.1.0-isolated'
CHUNK = 1024 * 1024
MAX_ARCHIVE = 512 * CHUNK
MAX_EXPANDED = 2048 * CHUNK
MAX_MANIFEST = 4 * CHUNK
MAX_ENTRIES = 10000
HEX64 = re.compile(r'[0-9a-f]{64}\Z')
OID = re.compile(r'[0-9a-f]{40}\Z')
SUM_LINE = re.compile(r'([0-9a-fA-F]{64}) [ *](.+)\Z')
DEVICES = re.compile(r'(CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³])\Z', re.I)


class Failure(Exception):
    pass


class Blocked(Exception):
    pass


def require(ok, message):
    if not ok:
        raise Failure(message)


def safe_name(name):
    # Strict portable file-only schema; no extraction of even valid members.
    require(isinstance(name, str) and 0 < len(name) <= 1024, 'invalid path length')
    require(name == unicodedata.normalize('NFC', name), 'noncanonical Unicode path')
    for part in name.split('/'):
        require(part not in ('', '.', '..') and part[-1] not in ' .', 'unsafe path: '+repr(name))
        require(not any(c in '\\:<>"|?*' or ord(c) < 32 or ord(c) == 127 for c in part),
                'unsafe path: '+repr(name))
        require(not DEVICES.fullmatch(part.split('.')[0].rstrip(' ')), 'reserved path: '+repr(name))
    return name


def stream_sha(src, limit, sink=None):
    # Same SHA256 byte contract as r375/helper/verify_archive.py; stream once.
    h = hashlib.sha256()
    count = 0
    while True:
        data = src.read(CHUNK)
        if not data:
            break
        count += len(data)
        require(count <= limit, 'byte limit exceeded')
        h.update(data)
        if sink is not None:
            sink.write(data)
    return h.hexdigest(), count


def manifest_map(raw):
    # GNU SHA256SUMS format used by R294, R358/R362, R388 and R401.
    result = {}
    for line in raw.decode('utf-8-sig').splitlines():
        m = SUM_LINE.fullmatch(line)
        require(m is not None, 'invalid SHA256SUMS row')
        name = safe_name(m[2].removeprefix('./'))
        require(name not in result, 'duplicate manifest member: '+repr(name))
        result[name] = m[1].lower()
    require(bool(result), 'empty manifest')
    return result


def verify_zip(snapshot, manifest, bundle, bundle_path):
    safe_name(manifest)
    if bundle is not None:
        safe_name(bundle)
        require(bundle != manifest, 'bundle is manifest')
    with zipfile.ZipFile(snapshot) as z:
        infos = z.infolist()
        require(1 < len(infos) <= MAX_ENTRIES, 'invalid entry count')
        names, aliases = {}, set()
        for i in infos:
            n = safe_name(i.orig_filename)
            require(n == i.filename, 'ZIP filename normalization')
            require(not i.is_dir() and not (i.external_attr & 0x10), 'directory entry unsupported')
            require(stat.S_IFMT(i.external_attr >> 16) in (0, stat.S_IFREG), 'nonregular ZIP member')
            require(not (i.flag_bits & 1), 'encrypted member unsupported')
            require(i.compress_type in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED), 'unsupported compression')
            alias = n.casefold()
            require(n not in names and alias not in aliases, 'duplicate/alias member: '+repr(n))
            names[n] = i
            aliases.add(alias)
        for n in names:
            parts = n.split('/')
            require(not any('/'.join(parts[:k]).casefold() in aliases for k in range(1,len(parts))),
                    'file/directory path conflict')
        require(sum(i.file_size for i in infos) <= MAX_EXPANDED, 'expanded byte limit exceeded')
        require(manifest in names and names[manifest].file_size <= MAX_MANIFEST, 'missing/oversized manifest')
        # Reading to EOF checks CRC via ZipExtFile. No separate testzip pass.
        with z.open(names[manifest]) as f:
            raw = f.read(MAX_MANIFEST+1)
            require(len(raw) == names[manifest].file_size <= MAX_MANIFEST and not f.read(1), 'manifest length mismatch')
        expected = manifest_map(raw)
        missing = sorted(set(expected)-set(names))
        extra = sorted(set(names)-{manifest}-set(expected))
        require(manifest not in expected and not missing and not extra,
                'manifest coverage mismatch: missing='+repr(missing[:8])+' extra='+repr(extra[:8]))
        if bundle is not None:
            require(bundle in expected, 'requested bundle missing from manifest')
        for n,h in sorted(expected.items()):
            with z.open(names[n]) as f:
                if n == bundle:
                    with bundle_path.open('xb') as out:
                        got,size = stream_sha(f, names[n].file_size, out)
                else:
                    got,size = stream_sha(f, names[n].file_size)
            require(size == names[n].file_size and got == h, 'member length/SHA256 mismatch: '+repr(n))
        return {'entries':len(infos),'manifest_files':len(expected),'expanded_bytes':sum(i.file_size for i in infos),
                'manifest_sha256':hashlib.sha256(raw).hexdigest(),'crc':'PASS','coverage':'EXACT'}


def verify_git(bundle, scratch, commit, tree, parents):
    git = shutil.which('git')
    if not git:
        raise Blocked('git unavailable')
    # Use a fresh bare local repository and no caller Git config/environment.
    env = {k:v for k,v in os.environ.items() if not k.upper().startswith('GIT_')}
    env.update(GIT_CONFIG_NOSYSTEM='1', GIT_CONFIG_GLOBAL=os.devnull,
               GIT_TERMINAL_PROMPT='0', GIT_NO_REPLACE_OBJECTS='1', GIT_ALLOW_PROTOCOL='file', LC_ALL='C')
    repo = scratch/'bare.git'
    def run(*args, init=False, prerequisite=False):
        command = [git, '-c', 'core.hooksPath='+os.devnull]
        if not init:
            command += ['-C',str(repo)]
        try:
            p = subprocess.run(command+list(args), env=env, cwd=scratch,
                               stdin=subprocess.DEVNULL, capture_output=True, timeout=90)
        except (OSError,subprocess.TimeoutExpired) as e:
            raise Blocked('git unavailable/timed out: '+type(e).__name__) from e
        if p.returncode:
            detail = (p.stdout+p.stderr).decode('utf-8','replace')[-1000:]
            if prerequisite and 'prerequisite' in detail.lower():
                raise Blocked('full bundle required; missing prerequisite objects')
            raise Failure('git '+args[0]+' failed: '+detail)
        return p.stdout
    run('init','--bare','--object-format=sha1','--template=',str(repo),init=True)
    run('bundle','verify',str(bundle),prerequisite=True)
    heads = run('bundle','list-heads',str(bundle)).splitlines()
    require(any(line.split(b' ',1)[0] == commit.encode('ascii') for line in heads), 'expected commit not advertised by bundle')
    run('bundle','unbundle',str(bundle))
    require(run('cat-file','-t',commit).strip()==b'commit', 'expected object is not a commit')
    headers = run('cat-file','commit',commit).split(b'\n\n',1)[0].splitlines()
    actual_tree = [x[5:].decode('ascii') for x in headers if x.startswith(b'tree ')]
    actual_parents = [x[7:].decode('ascii') for x in headers if x.startswith(b'parent ')]
    require(actual_tree == [tree] and actual_parents == parents, 'commit tree/ordered parent mismatch')
    run('update-ref','refs/heads/intake',commit)
    run('fsck','--full','--strict','--no-reflogs')
    return {'commit':commit,'tree':tree,'parents':parents,'advertised_heads':len(heads),'bundle_verify':'PASS','fsck':'PASS'}


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('archive',type=Path)
    p.add_argument('--sha256',help='externally established archive SHA256')
    p.add_argument('--size',type=int,help='externally established byte count')
    p.add_argument('--authority',help='reference to independent pin source, not a proof of its authority')
    p.add_argument('--manifest',default='SHA256SUMS.txt')
    p.add_argument('--bundle',help='manifest-covered member for optional full Git check')
    p.add_argument('--commit'); p.add_argument('--tree')
    group=p.add_mutually_exclusive_group(); group.add_argument('--parent',action='append'); group.add_argument('--root-commit',action='store_true')
    a=p.parse_args(argv)
    start=time.monotonic()
    git_scope=bool(a.bundle or a.commit or a.tree or a.parent or a.root_commit)
    receipt={'schema':'OBV_ARTIFACT_INTAKE_1','tool_version':VERSION,
             'tool_sha256':hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),'scope':'ZIP_AND_GIT' if git_scope else 'ZIP_ONLY',
             'archive':a.archive.name,'authority_reference':a.authority,'expected':{'sha256':a.sha256,'size':a.size},
             'gates':{k:'NOT_RUN' for k in ('archive_identity','zip_manifest','git_identity','technical_acceptance','av','installation')},
             'status':'BLOCKED'}
    stage='archive_identity'
    try:
        if not (a.authority and a.authority.strip() and a.sha256 and HEX64.fullmatch(a.sha256)
                and a.size is not None and 0<a.size<=MAX_ARCHIVE):
            raise Blocked('independent SHA256, size and authority reference required (within size limit)')
        if git_scope:
            stage='git_identity'
            if not (a.bundle and a.commit and OID.fullmatch(a.commit) and a.tree and OID.fullmatch(a.tree)
                    and (a.root_commit or a.parent) and all(OID.fullmatch(x) for x in (a.parent or []))):
                raise Blocked('complete independent bundle/commit/tree/ordered parent pins required; use --root-commit only for root')
            receipt['expected']['git']={'bundle':a.bundle,'commit':a.commit,'tree':a.tree,'parents':a.parent or []}
            stage='archive_identity'
        if not a.archive.is_file():
            raise Blocked('archive unavailable or not a regular file')
        with tempfile.TemporaryDirectory(prefix='obv-intake-') as tmp:
            scratch=Path(tmp).resolve(); snapshot=scratch/'archive.zip'; bundle_path=scratch/'artifact.bundle'
            with a.archive.open('rb') as src, snapshot.open('xb') as out:
                require(stat.S_ISREG(os.fstat(src.fileno()).st_mode), 'nonregular archive')
                got,size=stream_sha(src, a.size, out)
            receipt['actual']={'sha256':got,'size':size}
            require(size==a.size and got==a.sha256, 'independent archive size/SHA256 mismatch')
            receipt['gates'][stage]='PASS'
            stage='zip_manifest'
            receipt['zip']=verify_zip(snapshot,a.manifest,a.bundle,bundle_path)
            receipt['gates'][stage]='PASS'
            if git_scope:
                stage='git_identity'
                receipt['git']=verify_git(bundle_path,scratch,a.commit,a.tree,a.parent or [])
                receipt['gates'][stage]='PASS'
        receipt['status']='PASS'
    except (Failure,zipfile.BadZipFile,UnicodeError,RuntimeError,ValueError,NotImplementedError,EOFError,struct.error,zlib.error) as e:
        receipt['status']=receipt['gates'][stage]='FAIL'; receipt['error']=str(e)[:1600]
    except (Blocked,OSError) as e:
        receipt['status']=receipt['gates'][stage]='BLOCKED'; receipt['error']=str(e)[:1600]
    receipt['elapsed_ms']=round((time.monotonic()-start)*1000,3)
    print(json.dumps(receipt,ensure_ascii=True,sort_keys=True,separators=(',',':')))
    return {'PASS':0,'FAIL':1,'BLOCKED':2}[receipt['status']]


if __name__ == '__main__':
    raise SystemExit(main())
