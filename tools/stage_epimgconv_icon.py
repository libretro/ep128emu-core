#!/usr/bin/env python3
"""Install the epimgconv image resources into an unsigned release stage."""
from pathlib import Path
import shutil
import argparse

def stage(source: Path, dest: Path, platform: str):
    if platform == 'mac':
        paths = {'epimgconv.icns': 'Contents/Resources/epimgconv.icns'}
    elif platform == 'linux':
        paths = {'epimgconv.png': 'share/icons/epimgconv.png',
                 'epimgconv.desktop': 'share/applications/epimgconv.desktop'}
    else:
        raise ValueError(platform)
    for filename, relative in paths.items():
        sourcefile = source / 'resource' / filename
        target = dest / relative
        if not sourcefile.is_file():
            raise FileNotFoundError(sourcefile)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(sourcefile, target)
        if sourcefile.read_bytes() != target.read_bytes():
            raise RuntimeError(relative)
    return list(paths.values())

if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source', type=Path, required=True)
    p.add_argument('--stage', type=Path, required=True)
    p.add_argument('--platform', choices=['mac','linux'],required=True)
    a=p.parse_args()
    assert a.stage.is_dir()
    print('EPIMGCONV_ICON_STAGE_PASS', *stage(a.source,a.stage,a.platform),sep='\n')
