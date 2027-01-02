// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef EPIMGCONV_MODERN_HPP
#define EPIMGCONV_MODERN_HPP
#include "epimgconv.hpp"
#include <vector>
#include <memory>
namespace Ep128ImgConv
{
struct ModernPreviewCache;
// Modern sampling and palette planning operate on the native stored pixel grid.
ImageData *convertModernImage(const char *, const ImageConvConfig &,
                              void (*)(void *, const char *), bool (*)(void *, int),
                              void *, std::shared_ptr<ModernPreviewCache> *cache = nullptr,
                              bool trimCells = false, ConversionReport *report = nullptr);
std::string suggestModernBands(const char *, const ImageConvConfig &,
                               void (*)(void *, const char *) = 0,
                               bool (*)(void *, int) = 0, void * = 0, bool trimCells = false,
                               std::shared_ptr<ModernPreviewCache> *cache = nullptr);
struct ModernBundleFile {
  std::string path;
  std::vector<unsigned char> data;
};
std::vector<ModernBundleFile> makeModernBundle(const char *, const ImageData &,
    bool program=false, const std::vector<unsigned char> *layout=nullptr);
inline void checkModernLPTWidth(int chars)
{
  if (chars < 1 || chars > 46)
    throw Ep128Emu::Exception("Raw LPT requires 1 to 46 visible characters");
}
std::vector<std::string> unusedModernFiles(const std::vector<ModernBundleFile> &files);
bool writeModernFiles(const std::vector<ModernBundleFile> &files,
                      const std::vector<bool> &approved);
bool writeModernBundle(const char *, const ImageData &, bool overwrite);
// Display-only LPB templates. LD1/LD2 are zero; each field totals header height.
std::vector<int> modernProgramRuns(const ImageData &);
bool customBandsAdjusted(const std::string &, int height, int unit);
} // namespace Ep128ImgConv
#endif
