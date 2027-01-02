#!/usr/bin/env python3
"""Retrieve pinned upstream source and recreate the exact helper source trees."""
import argparse, hashlib, io, json, pathlib, shutil, tarfile, urllib.request
p=argparse.ArgumentParser()
p.add_argument('output',type=pathlib.Path)
p.add_argument('--cache',type=pathlib.Path,help='Optional directory containing the pinned upstream archives')
a=p.parse_args()
r=pathlib.Path(__file__).resolve().parent
a.output.mkdir(exist_ok=False,parents=True)
base='https://codeload.github.com/'
urls={'XADMaster.tar.gz':base+'MacPaw/XADMaster/tar.gz/7cb9ee0abbb163f261e4cb74501e15067032319c',
      'UniversalDetector.tar.gz':base+'MacPaw/universal-detector/tar.gz/4eb832d999628edcd3d134e46bd35357c8c99a85',
      'x264.tar.gz':base+'mirror/x264/tar.gz/c24e06c2e184345ceb33eb20a15d1024d9fd3497',
      'ffmpeg-8.1.2.tar.xz':'https://ffmpeg.org/releases/ffmpeg-8.1.2.tar.xz'}
def digest(v):return hashlib.sha256(v).hexdigest()
def get(n):
 if a.cache is not None and (a.cache/n).is_file():return (a.cache/n).read_bytes()
 with urllib.request.urlopen(urls[n],timeout=120) as f:return f.read()
def unpack_bytes(blob):
 with tarfile.open(fileobj=io.BytesIO(blob),mode='r:*') as t:
  return {i.name.split('/',1)[1]:(t.extractfile(i).read(),i.mode) for i in t if i.isfile() and '/' in i.name}
def write_tree(dest,src,manifest):
 dest.mkdir(parents=True,exist_ok=False)
 for n,h in sorted(manifest.items()):
  data,mode=src[n]
  assert digest(data)==h,n
  target=dest/n
  assert dest.resolve() in target.resolve().parents,n
  target.parent.mkdir(parents=True,exist_ok=True)
  target.write_bytes(data);target.chmod(mode)
 assert set(manifest)=={str(x.relative_to(dest)) for x in dest.rglob('*') if x.is_file()}
xad=json.loads((r/'xad-manifest.json').read_text())
for name in ('XADMaster','UniversalDetector'):
 src=unpack_bytes(get(name+'.tar.gz'))
 src['Makefile.ep128emu-arm64']=((r/(name+'.mk')).read_bytes(),0o644)
 if name=='XADMaster':
  data,mode=src['unar.m']
  old=b' VERSION_STRING @" (" @__DATE__ @"), a tool'
  new=b' VERSION_STRING @", a tool'
  assert data.count(old)==1
  src['unar.m']=(data.replace(old,new),mode)
 write_tree(a.output/'xad'/name,src,xad[name])
 print(name,len(xad[name]),'exact source files verified')
x264_src=unpack_bytes(get('x264.tar.gz'))
x264=json.loads((r/'x264-manifest.json').read_text())
assert set(x264_src)==set(x264)
write_tree(a.output/'x264',x264_src,x264)
with tarfile.open(a.output/'x264-c24e06c.tar.gz','w:gz') as f:f.add(a.output/'x264',arcname='x264')
ffmpeg=get('ffmpeg-8.1.2.tar.xz')
assert digest(ffmpeg)=='464beb5e7bf0c311e68b45ae2f04e9cc2af88851abb4082231742a74d97b524c'
(a.output/'ffmpeg-8.1.2.tar.xz').write_bytes(ffmpeg)
shutil.copy2(r/'build-codec.sh',a.output/'build-codec.sh')
print('FFmpeg and x264 exact source verified; build instructions available.')
