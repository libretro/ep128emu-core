#!/usr/bin/env python3
"""Stage exact source-built standalone SjASMep and its license/manual/provenance."""
from pathlib import Path
import argparse,hashlib,json,shutil
ROOT=Path(__file__).resolve().parents[1]
VENDOR=ROOT/'third_party/sjasmep'
def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def validate_vendor(vendor=VENDOR):
    origin=json.loads((vendor/'ORIGIN.json').read_text())
    assert origin['commit']=='b3317a81a40506d19441d5724a97b357c8afbda9'
    for n,h in origin['upstream_files_sha256'].items():assert sha(vendor/n)==h,n
    assert sha(vendor/'LICENSE')==origin['derived_notice_sha256']
    assert not origin['modified_upstream_files']
def resource_paths(target):
    if target.startswith('mac'):
        return ('Contents/MacOS/sjasmep',{'LICENSE':'Contents/Resources/licenses/sjasmep/LICENSE','sjasm.txt':'Contents/Resources/licenses/sjasmep/sjasm.txt','ORIGIN.json':'Contents/Resources/licenses/sjasmep/ORIGIN.json'})
    if target.startswith('win'):
        return ('sjasmep.exe',{'LICENSE':'licenses/LICENSE.SjASMep','sjasm.txt':'licenses/SjASMep.txt','ORIGIN.json':'licenses/SjASMep-ORIGIN.json'})
    assert target=='linux_x86_64'
    return ('bin/sjasmep',{'LICENSE':'licenses/sjasmep/LICENSE','sjasm.txt':'licenses/sjasmep/sjasm.txt','ORIGIN.json':'licenses/sjasmep/ORIGIN.json'})
def stage(binary,root,target,vendor=VENDOR):
    validate_vendor(vendor)
    program,resources=resource_paths(target)
    result={}
    for source,name in [(Path(binary),program)]+[(vendor/k,v) for k,v in resources.items()]:
        p=Path(root)/name
        p.parent.mkdir(parents=True,exist_ok=True)
        assert not p.exists() or (p.is_file() and not p.is_symlink() and sha(p)==sha(source)),p
        if not p.exists():shutil.copy2(source,p)
        assert sha(p)==sha(source)
        result[name]=sha(p)
    return result
if __name__=='__main__':
    a=argparse.ArgumentParser()
    a.add_argument('--binary',type=Path,required=True);a.add_argument('--stage',type=Path,required=True);a.add_argument('--target',choices=['mac_universal','mac_arm64','win32','win64','linux_x86_64'],required=True)
    p=a.parse_args();print(json.dumps(stage(p.binary,p.stage,p.target),indent=2))
