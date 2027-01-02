// Windows folder presets must carry the selected native filter, not an all-files mask.
#ifndef EP128EMU_FILE_DIALOG_FILTER_HPP
#define EP128EMU_FILE_DIALOG_FILTER_HPP
#include <string>
#include <vector>
namespace Ep128Emu {
inline std::string windowsOpenFileMask(const char *filter, int index)
{
  if (!filter || index < 0) return "*";
  std::string row(filter);
  while (index-- > 0) {
    const size_t next = row.find('\n');
    if (next == std::string::npos) return "*"; // native "All files" entry
    row.erase(0, next + 1);
  }
  row.resize(row.find('\n') == std::string::npos ? row.size() : row.find('\n'));
  const size_t tab = row.find('\t');
  if (tab != std::string::npos) row.erase(0, tab + 1);
  if (row.empty()) return "*";
  // FLTK brace alternatives become the semicolon-separated masks Windows accepts.
  std::vector<std::string> pending(1, row), masks;
  while (!pending.empty()) {
    std::string value = pending.back();
    pending.pop_back();
    const size_t open = value.rfind('{');
    const size_t close = open == std::string::npos ? open : value.find('}', open + 1);
    if (open == std::string::npos || close == std::string::npos) {
      masks.push_back(value);
    }
    else {
      size_t start = open + 1;
      do {
        size_t end = value.find(',', start);
        if (end == std::string::npos || end > close) end = close;
        pending.push_back(value.substr(0, open) + value.substr(start, end - start) +
                          value.substr(close + 1));
        start = end + 1;
      } while (start <= close);
    }
    if (pending.size() + masks.size() > 256) return "*";
  }
  std::string result;
  for (const std::string& mask : masks) {
    if (!result.empty()) result += ';';
    result += mask;
  }
  return result.empty() ? "*" : result;
}
}
#endif
