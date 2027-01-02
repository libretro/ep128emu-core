# Printer acoustic reference

Original: Star-LC-10-printer-01.ogg, recorded by Priwo on 2009-05-25.
https://commons.wikimedia.org/wiki/File:Star-LC-10-printer-01.ogg
https://upload.wikimedia.org/wikipedia/commons/1/17/Star-LC-10-printer-01.ogg

The author released the recording into the public domain worldwide and grants unconditional permission where dedication is not legally possible (see source page). Source SHA-1 e3b7f68a629edc7d153a67a7cbef51c8e7b6422e and SHA-256 e67f4e2c0e5d24428f0960554097da1cb6793da99cafbf33ccb44369274cd73a. The original may be downloaded from the source URL above; the checksum pins the recording.

The emulator uses three actual 360 ms excerpts at 0.77, 4.35 and 7.66 s. Decode/downmix to mono at 24 kHz with FFmpeg 8.1.2; shared peak reduction if necessary, short linear boundary fades; no artificial sound synthesis. Generated header: gui/cbm_printer_sound_samples.hpp. To regenerate or verify, download the original recording to any local path and run tools/cbm_mft/generate_printer_sound.py --recording PATH [--check]. Original recording is not bundled separately; the compiled sound data is embedded. The source describes a Star LC-10, not Seikosha SP-180VC. No exact model-specific acoustic claim.
