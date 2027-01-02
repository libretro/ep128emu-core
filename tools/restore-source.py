#!/usr/bin/env python3
"""Restore the pinned source dependencies and verify each resulting file."""
import argparse,hashlib,io,json,os,pathlib,subprocess,tarfile,urllib.request
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--cache',type=pathlib.Path,help='Optional directory containing the pinned downloads')
a=p.parse_args()
root=pathlib.Path(__file__).resolve().parents[1]
manifest=json.loads((root/'tools/source-dependencies.json').read_text())
digest=lambda v:hashlib.sha256(v).hexdigest()
cache={}
def load(name):
 if name not in cache:
  if a.cache and (a.cache/name).is_file():blob=(a.cache/name).read_bytes()
  else:
   with urllib.request.urlopen(manifest['archives'][name],timeout=120) as f:blob=f.read()
  if name.endswith('.tar.gz'):
   with tarfile.open(fileobj=io.BytesIO(blob),mode='r:*') as t:
    cache[name]={i.name.split('/',1)[1]:t.extractfile(i).read() for i in t if i.isfile() and '/' in i.name}
  else:cache[name]={name:blob}
 return cache[name]
def path(name):
 result=root/name
 if root not in result.resolve().parents:raise ValueError(name)
 return result
for name,item in sorted(manifest['files'].items(),key=lambda x:x[1]['kind']=='copy'):
 dest=path(name)
 if dest.is_file() and digest(dest.read_bytes())==item['sha256']:continue
 if dest.exists() and not (item['kind']=='patch' and dest.is_file() and digest(dest.read_bytes())==item['base_sha256']):
  raise RuntimeError('Refusing to overwrite an edited file: '+name)
 if item['kind']=='copy':data=path(item['path']).read_bytes()
 else:data=load(item['archive'])[item['path']]
 if item['kind']=='patch':
  if digest(data)!=item['base_sha256']:raise RuntimeError('Mismatched upstream base: '+name)
  if not dest.exists():dest.parent.mkdir(parents=True,exist_ok=True);dest.write_bytes(data);dest.chmod(item['mode'])
  patch=path(item['patch'])
  subprocess.run(['git','apply','--no-index','--check',str(patch)],cwd=root,check=True)
  subprocess.run(['git','apply','--no-index',str(patch)],cwd=root,check=True)
  data=dest.read_bytes()
 if digest(data)!=item['sha256']:raise RuntimeError('Mismatched restored source: '+name)
 if item['kind']!='patch':dest.parent.mkdir(parents=True,exist_ok=True);dest.write_bytes(data)
 dest.chmod(item['mode'])
print('Verified',len(manifest['files']),'source files.')
