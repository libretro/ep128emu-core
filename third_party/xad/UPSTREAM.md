RAR archive extractor
=====================

The included ep128emu-unar helper is built from XADMaster and
UniversalDetector sources.

XADMaster: https://github.com/MacPaw/XADMaster
Commit: 7cb9ee0abbb163f261e4cb74501e15067032319c
License: LGPL-2.1-or-later (see the included license).

UniversalDetector: https://github.com/MacPaw/universal-detector
Commit: 4eb832d999628edcd3d134e46bd35357c8c99a85
License: see the included license.

The pinned upstream sources and matching local build recipes may be
retrieved using tools/helper-sources/fetch-helpers.py. See THIRD-PARTY.txt.
The helper incorporates XADMaster's bundled WavPack decoder.
Unused upstream prebuilt binary artifacts and unrelated test fixtures are
not included. The helper's help text omits the compile-time date.
