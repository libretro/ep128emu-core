// Source-only MP4 AVI staging: never truncate a prior failed-conversion AVI.
// The output name is UTF-8 on all hosts; FLTK's fl_open provides Win32 Unicode
// conversion and POSIX-compatible O_CREAT|O_EXCL atomic reservation.
#ifndef EP128EMU_VIDEO_CAPTURE_TEMPFILE_HPP
#define EP128EMU_VIDEO_CAPTURE_TEMPFILE_HPP

#include <FL/fl_utf8.h>
#include <cerrno>
#include <fcntl.h>
#include <string>
#ifdef WIN32
# include <io.h>
# include <windows.h>
#else
# include <unistd.h>
#endif

namespace Ep128EmuVideo {
  inline bool reserveTemporaryAVI(const std::string& mp4File,
                                  std::string& aviFile)
  {
    aviFile.clear();
    if (mp4File.empty())
      return false;
    for (unsigned int n = 0U; n < 1024U; n++) {
      std::string candidate(mp4File + ".ep128emu-tmp");
      if (n != 0U)
        candidate += "-" + std::to_string(n + 1U);
      candidate += ".avi";
#ifdef WIN32
      int fd = fl_open(candidate.c_str(),
                       _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY, 0600);
#else
      int fd = fl_open(candidate.c_str(),
                       O_CREAT | O_EXCL | O_WRONLY, 0600);
#endif
      if (fd >= 0) {
#ifdef WIN32
        _close(fd);
#else
        close(fd);
#endif
        aviFile = candidate;
        return true;
      }
      // EEXIST includes already-reserved and symlink paths: keep them.
      // Any other error is fatal, not a reason to truncate another file.
      if (errno != EEXIST)
        return false;
    }
    return false;
  }

  // Reserve a second private output name beside the selected MP4. FFmpeg's
  // -y can only truncate this newly reserved file, never the user's final.
  // Keeping the suffix .mp4 also makes FFmpeg infer the right muxer.
  inline bool reserveTemporaryMP4(const std::string& finalFile,
                                  std::string& stageFile)
  {
    stageFile.clear();
    if (finalFile.empty())
      return false;
    for (unsigned int n = 0U; n < 1024U; ++n) {
      std::string candidate(finalFile + ".ep128emu-encode");
      if (n != 0U)
        candidate += "-" + std::to_string(n + 1U);
      candidate += ".mp4";
#ifdef WIN32
      int fd = fl_open(candidate.c_str(),
                       _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY, 0600);
#else
      int fd = fl_open(candidate.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
#endif
      if (fd >= 0) {
#ifdef WIN32
        _close(fd);
#else
        close(fd);
#endif
        stageFile = candidate;
        return true;
      }
      if (errno != EEXIST)
        return false;
    }
    return false;
  }

  // Publish only after successful encoding. On every target this fails if
  // *any* file or symlink already occupies finalFile, including a new file
  // created concurrently after recording started.
  // On failure the complete private stage remains available for recovery.
  inline bool publishTemporaryMP4(const std::string& stageFile,
                                  const std::string& finalFile)
  {
    if (stageFile.empty() || finalFile.empty() || stageFile == finalFile)
      return false;
#ifdef WIN32
    // FLTK filenames are UTF-8; MoveFileW provides native Unicode and no
    // MOVEFILE_REPLACE_EXISTING flag, so an existing destination is safe.
    const int n1 = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                      stageFile.c_str(), -1, 0, 0);
    const int n2 = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                      finalFile.c_str(), -1, 0, 0);
    if (n1 < 1 || n2 < 1)
      return false;
    std::wstring from(size_t(n1), L'\0'), to(size_t(n2), L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                             stageFile.c_str(), -1, &from[0], n1) ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                             finalFile.c_str(), -1, &to[0], n2))
      return false;
    return MoveFileW(from.c_str(), to.c_str()) != FALSE;
#else
    // Atomic creation of the selected pathname; rename() would overwrite.
    // Both names reside in the same directory so this is the same volume.
    if (link(stageFile.c_str(), finalFile.c_str()) != 0)
      return false;
    (void) unlink(stageFile.c_str());
    return true;
#endif
  }

}
#endif
