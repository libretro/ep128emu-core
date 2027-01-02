"""Derive source PCM from the public-domain recording, offline."""
from pathlib import Path
import argparse, array, hashlib, subprocess, sys
root=Path(__file__).resolve().parents[2]
parser=argparse.ArgumentParser();parser.add_argument('--recording',required=True,type=Path);parser.add_argument('--check',action='store_true');args=parser.parse_args()
src=args.recording
dst=root/'gui/cbm_printer_sound_samples.hpp'
assert hashlib.sha256(src.read_bytes()).hexdigest()=='e67f4e2c0e5d24428f0960554097da1cb6793da99cafbf33ccb44369274cd73a'
assert subprocess.check_output(['ffmpeg','-version'],text=True).splitlines()[0].startswith('ffmpeg version 8.1.2 '), 'Use the pinned reference decoder'
raw=subprocess.check_output(['ffmpeg','-v','error','-nostdin','-i',str(src),'-ac','1','-ar','24000','-f','s16le','-'])
pcm=array.array('h');pcm.frombytes(raw)
if sys.byteorder!='little':pcm.byteswap()
starts=(18480,104400,183840)
n=8640
clips=[pcm[k:k+n] for k in starts]
assert all(len(a)==n for a in clips)
peak=max(abs(x) for a in clips for x in a)
den=max(peak,20000)
def envelope(a):
    # Shared gain preserves relative loudness. 6ms attack, 12ms release.
    result=[]
    for i,x in enumerate(a):
        numer=min(288,i*2,n-1-i)
        v=abs(x)*20000*numer//(den*288)
        result.append(-v if x<0 else v)
    return result
samples=[envelope(a) for a in clips]
assert all(a[0]==0 and a[-1]==0 for a in samples)
lines=['// Generated from public-domain Priwo Star LC-10 recording; see third_party/printer-audio/ORIGIN.md.',
       '// Do not edit; tools/cbm_mft/generate_printer_sound.py regenerates this source.',
       '#ifndef EP128EMU_CBM_PRINTER_SOUND_SAMPLES_HPP','#define EP128EMU_CBM_PRINTER_SOUND_SAMPLES_HPP',
       '#include <stdint.h>','namespace CbmPrinterSound {',
       'enum { SampleRate=24000, ClipFrames=8640, ClipCount=3 };',
       'static const int16_t recordedSamples[ClipCount][ClipFrames] = {']
for a in samples:
    lines.append('  {')
    for i in range(0,n,16):lines.append('    '+','.join(map(str,a[i:i+16]))+',')
    lines.append('  },')
lines.extend(['};','}','#endif',''])
text='\n'.join(lines)
if args.check: assert dst.read_bytes()==text.encode(), 'Recorded source differs from reference'
else: dst.write_bytes(text.encode())
for i,a in enumerate(samples):
    print('RECORDED_CLIP',i,'frames',len(a),'peak',max(map(abs,a)),'RMS',round((sum(x*x for x in a)/len(a))**0.5))
print('RECORDED_SOURCE_REPRODUCIBLE_PASS',hashlib.sha256(text.encode()).hexdigest())
