#!/usr/bin/env python3
"""Synthetic positive/negative intake tests; no project writes or network."""
import hashlib
import json
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
import warnings
import zipfile

TOOL=Path(__file__).with_name('obv-artifact-intake.py')
H=lambda b:hashlib.sha256(b).hexdigest()


class IntakeTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)
        self.archive=self.root/'test.zip'

    def write(self, entries=None, rows=None):
        entries=[('a.txt',b'hello')] if entries is None else entries
        rows=[f'{H(data)}  {name.filename if isinstance(name,zipfile.ZipInfo) else name}' for name,data in entries] if rows is None else rows
        with warnings.catch_warnings(), zipfile.ZipFile(self.archive,'w',compression=zipfile.ZIP_STORED) as z:
            warnings.simplefilter('ignore',UserWarning)
            for name,data in entries:
                z.writestr(name,data)
            z.writestr('SHA256SUMS.txt','\n'.join(rows)+'\n')
        return self.archive

    def invoke(self, expected, extra=(), pin=True, sha=None, size=None):
        args=[sys.executable,str(TOOL),str(self.archive)]
        before=self.archive.read_bytes() if self.archive.exists() else None
        if pin:
            args+=['--sha256',sha or H(before or b''),'--size',str(size if size is not None else len(before or b'')),
                   '--authority','synthetic fixture input (not production provenance)']
        p=subprocess.run(args+list(extra),capture_output=True,text=True,timeout=120)
        self.assertEqual(p.returncode,{'PASS':0,'FAIL':1,'BLOCKED':2}[expected],p.stdout+p.stderr)
        out=json.loads(p.stdout)
        self.assertEqual(out['status'],expected)
        for gate in ('technical_acceptance','av','installation'):
            self.assertEqual(out['gates'][gate],'NOT_RUN')
        if before is not None:
            self.assertEqual(self.archive.read_bytes(),before)
        return out

    def test_valid(self):
        self.write([('nested/a.txt',b'hello'),('b.txt',b'')]); out=self.invoke('PASS')
        self.assertEqual(out['zip']['manifest_files'],2)
        self.assertEqual(out['gates']['git_identity'],'NOT_RUN')
    def test_no_external_pin(self):
        self.write(); self.invoke('BLOCKED',pin=False)
    def test_wrong_external_hash(self):
        self.write(); self.invoke('FAIL',sha='0'*64)
    def test_wrong_size(self):
        self.write(); self.invoke('FAIL',size=self.archive.stat().st_size-1)
    def test_wrong_manifest_hash(self):
        self.write(rows=['0'*64+'  a.txt']);self.invoke('FAIL')
    def test_missing_manifest_member(self):
        self.write(rows=[H(b'hello')+'  b.txt']);self.invoke('FAIL')
    def test_extra_member(self):
        self.write([('a.txt',b'hello'),('b.txt',b'bad')],[H(b'hello')+'  a.txt']);self.invoke('FAIL')
    def test_duplicate_zip(self):
        self.write([('a.txt',b'hello'),('a.txt',b'hello')]);self.invoke('FAIL')
    def test_duplicate_manifest(self):
        row=H(b'hello')+'  a.txt';self.write(rows=[row,row]);self.invoke('FAIL')
    def test_alias_manifest(self):
        row=H(b'hello');self.write(rows=[row+'  a.txt',row+'  ./a.txt']);self.invoke('FAIL')
    def test_traversal(self):
        self.write([('../escape',b'x')]);self.invoke('FAIL')
    def test_absolute(self):
        self.write([('/absolute',b'x')]);self.invoke('FAIL')
    def test_backslash(self):
        self.write([('foo\\bar',b'x')]);self.invoke('FAIL')
    def test_device(self):
        self.write([('NUL.txt',b'x')]);self.invoke('FAIL')
    def test_case_alias(self):
        self.write([('a.txt',b'x'),('A.txt',b'y')]);self.invoke('FAIL')
    def test_file_dir_conflict(self):
        self.write([('a',b'x'),('a/b',b'y')]);self.invoke('FAIL')
    def test_symlink(self):
        i=zipfile.ZipInfo('link');i.create_system=3;i.external_attr=(stat.S_IFLNK|0o777)<<16
        self.write([(i,b'outside')]);self.invoke('FAIL')
    def test_manifest_missing(self):
        with zipfile.ZipFile(self.archive,'w') as z:z.writestr('a',b'x');z.writestr('b',b'y')
        self.invoke('FAIL')
    def test_crc_damage(self):
        self.write(); b=self.archive.read_bytes();self.archive.write_bytes(b.replace(b'hello',b'jello',1));self.invoke('FAIL')
    def test_truncated_zip(self):
        self.write();self.archive.write_bytes(self.archive.read_bytes()[:-12]);self.invoke('FAIL')
    def test_git_incomplete_pins(self):
        self.write();self.invoke('BLOCKED',['--bundle','x.bundle'])
    def test_unsupported_compression(self):
        with zipfile.ZipFile(self.archive,'w',compression=zipfile.ZIP_BZIP2) as z:
            z.writestr('a.txt',b'hello');z.writestr('SHA256SUMS.txt',H(b'hello')+'  a.txt\n')
        self.invoke('FAIL')

    def git_fixture(self):
        if not shutil.which('git'):self.skipTest('git unavailable')
        repo=self.root/'repo';repo.mkdir()
        def git(*args):
            return subprocess.check_output(['git','-C',str(repo),'-c','user.name=OBV fixture','-c','user.email=fixture@example.invalid',*args],stderr=subprocess.PIPE,text=True).strip()
        git('init','--object-format=sha1','--template=','-b','test')
        (repo/'file').write_text('one');git('add','file');git('commit','-m','one');parent=git('rev-parse','HEAD')
        (repo/'file').write_text('two');git('add','file');git('commit','-m','two');head=git('rev-parse','HEAD');tree=git('rev-parse','HEAD^{tree}')
        bundle=self.root/'full.bundle';git('bundle','create',str(bundle),'refs/heads/test')
        self.write([('full.bundle',bundle.read_bytes())]);return git,head,tree,parent

    def test_git_full(self):
        _,head,tree,parent=self.git_fixture()
        out=self.invoke('PASS',['--bundle','full.bundle','--commit',head,'--tree',tree,'--parent',parent]);self.assertEqual(out['git']['fsck'],'PASS')
    def test_git_wrong_commit(self):
        _,_,tree,parent=self.git_fixture();self.invoke('FAIL',['--bundle','full.bundle','--commit','1'*40,'--tree',tree,'--parent',parent])
    def test_git_wrong_tree(self):
        _,head,_,parent=self.git_fixture();self.invoke('FAIL',['--bundle','full.bundle','--commit',head,'--tree','1'*40,'--parent',parent])
    def test_git_wrong_parent(self):
        _,head,tree,_=self.git_fixture();self.invoke('FAIL',['--bundle','full.bundle','--commit',head,'--tree',tree,'--parent','1'*40])
    def test_git_thin_bundle(self):
        git,head,tree,parent=self.git_fixture();thin=self.root/'thin.bundle';git('bundle','create',str(thin),'refs/heads/test','^'+parent)
        self.write([('thin.bundle',thin.read_bytes())]);self.invoke('BLOCKED',['--bundle','thin.bundle','--commit',head,'--tree',tree,'--parent',parent])


if __name__=='__main__':unittest.main(verbosity=2)
