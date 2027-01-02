# CBM-MFT assets in the Windows package

Both NSIS recipes consume the release stage directly and install the
canonical asset set from `windows-cbm-payload.json`. The two 1541 ROMs,
the two driver forms and the two printer samples go in `CBM-MFT`; the
plus4emu license and origin record go in `licenses/plus4emu`.
Uninstall removes those exact filenames and only empty directories.

Prepare the same validated asset set for each architecture before
running `makensis`:

```sh
python3 tools/windows_cbm_payload.py path/to/cbm-assets path/to/current/win32-stage
python3 tools/windows_cbm_payload.py path/to/cbm-assets path/to/current/win64-stage
```

The asset kit has the same relative directory layout
as the stage. It is not included in the public source tree. If recovering
the kit from a verified macOS package containing the same assets, use:

```sh
python3 tools/windows_cbm_payload.py --from-mac-zip path/to/release-mac.zip path/to/cbm-assets
```

Every input is validated before copying. Existing matching files are
accepted; a mismatching file is not overwritten. The eight files must match the size and SHA-256 in the manifest.
