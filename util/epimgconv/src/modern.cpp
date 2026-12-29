// SPDX-License-Identifier: GPL-2.0-or-later
#include "modern.hpp"
#include "video.hpp"
#include "imageconv.hpp"
#include "system.hpp"
#include <functional>
#include <cstring>
#ifndef WIN32
#include <unistd.h>
#endif
#include <FL/Fl_Shared_Image.H>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <sstream>

namespace Ep128ImgConv
{
namespace
{
struct Stopped {
};
struct Guard {
  Ep128Emu::Mutex &mutex;
  explicit Guard(Ep128Emu::Mutex &m) : mutex(m)
  {
    mutex.lock();
  }
  ~Guard()
  {
    mutex.unlock();
  }
};
class PaletteWorker : public Ep128Emu::Thread
{
  const std::function<void()> &job;
  void run()
  {
    job();
  }

public:
  explicit PaletteWorker(const std::function<void()> &f) : job(f) {}
  ~PaletteWorker()
  {
    join();
  }
};
static int processorCount()
{
#ifdef WIN32
  SYSTEM_INFO info;
  GetSystemInfo(&info);
  return std::max(1, int(info.dwNumberOfProcessors));
#else
  return std::max(1, int(sysconf(_SC_NPROCESSORS_ONLN)));
#endif
}
struct Progress {
  void (*message)(void *, const char *);
  bool (*percent)(void *, int);
  void *user;
  int last;
  int fieldPass=-1;
  Progress(void (*m)(void *, const char *), bool (*p)(void *, int), void *u)
      : message(m ? m : &defaultProgressMessageCb),
        percent(p ? p : &defaultProgressPercentageCb), user(u), last(-1)
  {
  }
  void text(const std::string &s)
  {
    if (message) {
      message(user, s.c_str());
    }
  }
  void at(int n)
  {
    if (fieldPass>=0) n=40+30*fieldPass+std::max(0,n-35)*30/65;
    n = std::max(n, last);
    bool changed = n != last;
    last = n;
    if (percent && (changed || percent != &defaultProgressPercentageCb) &&
        !percent(user, n)) {
      throw Stopped();
    }
  }
  static bool decodePercent(void *p, int n)
  {
    static_cast<Progress *>(p)->at(n / 8);
    return true;
  }
  static void decodeMessage(void *, const char *) {}
};
static int tvcCode(int i)
{
  return (i & 1) | ((i & 2) << 1) | ((i & 4) << 2) | ((i & 8) << 3);
}
static int tvcIndex(int i)
{
  i = (i | (i >> 1)) & 0x55;
  return (i & 1) | ((i & 4) >> 1) | ((i & 16) >> 2) | ((i & 64) >> 3);
}
} // namespace
struct ModernRaster {
  int w, h;
  std::vector<float> p;
  ModernRaster(int x, int y) : w(x), h(y), p(size_t(x) * size_t(y) * 3) {}
};
namespace {
using Raster=ModernRaster;
typedef std::array<uint64_t, 256> Hist;
typedef std::array<unsigned char, 256> Palette;
struct Band {
  int first, end;
};
struct Model {
  int mode, w, h, fieldHeight, colors, candidates, freeColors;
  bool tvc, attribute, biased, interlace;
  std::unique_ptr<ImageData> image;
  int sampleHeight;
  // Actual palette indices, including ALTIND, rather than distinct RGB values.
  std::vector<unsigned short> slots;
  Model(const char *file, const ImageConvConfig &c, bool trimCells)
  {
    VideoMode v(c.conversionType);
    if (!v.valid() || !v.accepts(c,c.outputFormat))
      throw Ep128Emu::Exception("Invalid video mode or output. Select EP Program, RAW + LPT or TVC KEP");
    if (c.bayerSize && c.bayerSize!=2 && c.bayerSize!=4 && c.bayerSize!=8)
      throw Ep128Emu::Exception("Bayer size must be auto, 2, 4 or 8");
    mode = v.ch ? (v.base==4 ? 3 : v.samples()==4 ? 1 : 0) : v.base;
    tvc = mode >= 7;
    attribute = mode == 6;
    biased = attribute || (mode >= 2 && mode <= 4);
    interlace = v.fields;
    int chars = c.width;
    fieldHeight = c.height;
    if (chars < 1 || fieldHeight < 1) {
      Fl_Shared_Image *f = Fl_Shared_Image::get(file);
      if (!f) {
        throw Ep128Emu::Exception("Cannot open input image");
      }
      double aspect = double(f->w()) / f->h();
      f->release();
      if (chars < 1 && fieldHeight < 1) {
        throw Ep128Emu::Exception("Specify at least one positive output dimension");
      }
      VideoMode::fit(chars,fieldHeight,aspect);
    }
    int unit = v.unit(c);
    int align = v.fieldAlignment(c);
    if (c.height<=0) fieldHeight -= fieldHeight%align;
    sampleHeight=fieldHeight*(interlace ? 2 : 1);
    if (trimCells && (v.ch || v.block)) {
      fieldHeight-=fieldHeight%align;
      if (!fieldHeight) throw Ep128Emu::Exception("No complete cell fits the output height");
    }
    if (fieldHeight%align)
      throw Ep128Emu::Exception("Height must contain whole cells or repeated scanline pairs");
    if (v.block && v.base==9 && c.width<=0) chars -= chars&1;
    if (v.block && v.base==9 && (chars&1))
      throw Ep128Emu::Exception("TVC 16-colour 8xN blocks require an even width");
    // Reject native program geometry before allocating image or raster
    // storage. The existing EXOS/NICK writer has these same limits.
    if (!tvc && VideoMode::program(c.outputFormat) &&
        (chars < 1 || chars > 46 || fieldHeight < 1 || fieldHeight > 288))
      throw Ep128Emu::Exception(
          "EP Program supports 1 to 46 visible characters and 1 to 288 lines per field");
    if (v.family || (v.pixel && (c.halfWidth || c.halfHeight))) {
      if (!tvc) checkModernLPTWidth(chars);
    }
    if (chars < 1 || chars > 255 || fieldHeight < 1 || fieldHeight > 16384) {
      throw Ep128Emu::Exception("Modern output dimensions are out of range");
    }
    int fmt = c.getOutputFormat();
    if (fmt == 60) checkModernLPTWidth(chars);
    if (tvc != (fmt >= 50 && fmt < 60)) {
      throw Ep128Emu::Exception("Select an output format for the chosen machine");
    }
    if (attribute && c.ditherType >= 4) {
      throw Ep128Emu::Exception("Ordered dither is not supported in attribute mode");
    }
    int vm = (mode == 0 || mode == 7)
                 ? 2
                 : ((mode == 1 || mode == 8) ? 0x22
                                             : (mode == 5 ? 0x62 : (attribute ? 4 : 0x42)));
    colors = (mode == 0 || mode == 7)
                 ? 2
                 : ((mode == 1 || mode == 8) ? 4 : (mode == 5 ? 256 : 16));
    if (v.pairs()) {
      colors = v.base==2 ? 4 : 8;
      vm = 4;
    } else if (v.ch || (v.pixel && c.halfWidth)) vm = (vm&96)|14;
    if (v.groups()) colors=8;
    candidates = tvc ? 16 : 256;
    // Retain the 4-bit NICK layout, but remove 8..15 from every search.
    if (v.canSkipBias() && c.skipBiasColors) {
      colors=8;
      biased=false;
    }
    freeColors = biased ? 8 : colors;
    // Per-row palette storage is the interoperable representation of arbitrary bands.
    int effective = c.modernPalette < 0 ? (c.paletteResolution ? 1 : 0) : c.modernPalette;
    int pal = (mode == 5 || mode == 9 || tvc || effective == 0) ? 0 : 1;
    int fields = interlace ? ((attribute || v.pairs()) ? 0x9C : (pal || v.alternating(c) ? 0x94 : 0x90)) : 0;
    image.reset(new ImageData(chars, fieldHeight, vm, 0, pal, fields, 0, v.groups()));
    image->setModern();
    image->glyphCount = v.count;
    image->blockAttr = v.block && !tvc && unit>1;
    image->cellHeight = unit;
    image->repeatLines = v.pixel && c.halfHeight;
    w = image->getPixelWidth();
    h = image->getPixelHeight();
    if (c.conversionQuality>=3 && colors!=256 && mode!=9) slots.resize(h);
    if (fmt >= 2 && fmt <= 5 && interlace) {
      throw Ep128Emu::Exception("The selected format cannot store interlace");
    }
    if (fmt == 2 && mode != 1) {
      throw Ep128Emu::Exception("Agsys CRF requires 4-color PIXEL mode");
    }
    if ((fmt >= 3 && fmt <= 6) &&
        ((c.modernPalette < 0 ? c.paletteResolution : c.modernPalette) != 0) &&
        colors != 256 && mode != 9) {
      throw Ep128Emu::Exception(
          "This legacy format requires a fixed palette; select Raw image + LPT or IVIEW");
    }
  }
};
// Source pixels and the first filter pass have independent lifetimes.
// Field count changes often preserve the horizontal sampling grid.
struct SourceCache {
  std::shared_ptr<Fl_Shared_Image> input;
  Raster horizontal{0,0};
  std::array<double,9> key{};
};
struct Weight {
  int index;
  double value;
};
static double sinc(double x)
{
  if (std::abs(x) < 1e-10) {
    return 1;
  }
  x *= 3.14159265358979323846;
  return std::sin(x) / x;
}
static std::vector<std::vector<Weight>> weights(int count, int extent, double scale, double offset,
                                                int filter)
{
  std::vector<std::vector<Weight>> all(count);
  for (int d = 0; d < count; ++d) {
    double center = (d + .5) * scale + offset - .5;
    if (filter == 0) {
      all[d].push_back({int(std::floor(center + .5)), 1});
      continue;
    }
    double stretch = std::max(1.0, scale);
    double radius = filter == 1 ? scale * .5 : ((filter == 3 ? 3 : 1) * stretch);
    int lo = int(std::floor(center - radius - .5)),
        hi = int(std::ceil(center + radius + .5));
    double total = 0;
    for (int s = lo; s <= hi; ++s) {
      double x = (s - center) / stretch, v = 0;
      if (filter == 1) {
        v = std::max(0.0, std::min(s + .5, center + scale * .5) -
                              std::max(s - .5, center - scale * .5));
      } else if (filter == 2) {
        v = std::max(0.0, 1 - std::abs(x));
      } else if (std::abs(x) < 3) {
        v = sinc(x) * sinc(x / 3);
      }
      if (std::abs(v) > 1e-14) {
        // Each outside run samples one constant border colour.
        if (s < 0 || s >= extent) {
          const int edge = s < 0 ? -1 : extent;
          if (!all[d].empty() && all[d].back().index == edge)
            all[d].back().value += v;
          else
            all[d].push_back({edge, v});
        } else {
          all[d].push_back({s, v});
        }
        total += v;
      }
    }
    if (std::abs(total) < 1e-12) {
      throw Ep128Emu::Exception("Invalid resampling weights");
    }
    for (Weight &v : all[d]) {
      v.value /= total;
    }
  }
  return all;
}
static Raster resample(const char *file, SourceCache &cache, const ImageConvConfig &c,
                       const Model &m, Progress &progress)
{
  auto input=cache.input;
  if (!input) {
    auto f=Fl_Shared_Image::get(file);
    if (!f) throw Ep128Emu::Exception("Cannot open input image");
    input.reset(f,[](Fl_Shared_Image *p){ p->release(); });
    if (f->w()<1 || f->h()<1 || f->w()>8192 || f->h()>8192)
      throw Ep128Emu::Exception("Input image dimensions are out of range");
    if (f->count()==1 && size_t(f->w())*f->h()*f->d()<=64U*1024U*1024U)
      cache.input=input;
  }
  int width=input->w(), height=input->h();
  int fit = c.modernFit < 0 ? c.scaleMode : c.modernFit;
  int filter = c.modernFilter < 0 ? (c.noInterpolation ? 0 : 3) : c.modernFilter;
  if (c.scaleX <= 0 || c.scaleY <= 0) {
    throw Ep128Emu::Exception("Image scale must be positive");
  }
  double par = double((*m.image)[8]) * 16 * m.h / (double(m.fieldHeight) * 2 * m.w);
  // Sample the requested canvas, omitting only its incomplete bottom cell.
  double common = (fit == 0 ? std::max(double(width) / (m.w * par), double(height) / m.sampleHeight)
                            : std::min(double(width) / (m.w * par), double(height) / m.sampleHeight));
  double sx = fit == 2 ? 1 : common * par / c.scaleX, sy = fit == 2 ? 1 : common / c.scaleY;
  if (fit == 2) {
    filter = 0;
  }
  // Both bilinear variants share the horizontal cache. The final raster
  // cache includes the requested filter, so sharpening runs exactly once.
  const bool sharpen=filter==4;
  if (sharpen) filter=2;
  double ox = (width - m.w * sx) * .5 - c.offsetX * sx,
         oy = (height - m.sampleHeight * sy) * .5 - c.offsetY * sy;
  auto wx = weights(m.w, width, sx, ox, filter), wy = weights(m.h, height, sy, oy, filter);
  float border[3];
  if (m.tvc) {
    convertTVCColorToYUV(c.borderColor, border[0], border[1], border[2]);
  } else {
    convertEPColorToYUV(c.borderColor, border[0], border[1], border[2]);
  }
  Raster out(m.w,m.h);
  std::array<double,9> key={{sx,ox,double(filter),double(m.tvc),double(c.borderColor),
    c.gammaCorrection,c.yMin,c.yMax,c.colorSaturationMult}};
  Raster local(0,0);
  bool keep=filter && size_t(m.w)*height*3*sizeof(float)<=32U*1024U*1024U;
  Raster &horizontal=keep ? cache.horizontal : local;
  if (!filter || horizontal.w!=m.w || horizontal.h!=height || cache.key!=key) {
    YUVImageConverter decoder;
    decoder.setEnableInterpolation(false);
    decoder.setGammaCorrection(float(c.gammaCorrection),1);
    decoder.setLuminanceRange(float(c.yMin),float(c.yMax));
    decoder.setColorSaturation(float(c.colorSaturationMult));
    decoder.setBorderColor(border[0],border[1],border[2]);
    decoder.setProgressMessageCallback(&Progress::decodeMessage,&progress);
    decoder.setProgressPercentageCallback(&Progress::decodePercent,&progress);
    // Keep the original colour transform, including alpha and clipping.
    // Feed it short strips so it never needs a full-size YUV copy of a
    // large RGB image. Indexed formats use the original palette reader.
    int depth=input->d();
    const unsigned char *data=input->count()==1 && depth>=1 && depth<=4
        ? reinterpret_cast<const unsigned char *>(input->data()[0]) : nullptr;
    bool direct=!filter && data;
    int nx=direct ? m.w : width, ny=direct ? m.h : height;
    int batch=data ? std::min(ny,64) : ny;
    Raster strip(nx,batch);
    decoder.setPixelStoreCallback([](void *p,int x,int y,float a,float b,float d) {
      auto &r=*static_cast<Raster *>(p);
      float *dst=r.p.data()+(size_t(y)*r.w+x)*3;
      dst[0]=a; dst[1]=b; dst[2]=d;
    },&strip);
    if (!direct) {
      horizontal=Raster(0,0);
      horizontal.p.resize(size_t(m.w)*height*3);
    }
    std::vector<unsigned char> packed(direct ? size_t(nx)*batch*depth : 0);
    for (int first=0;first<ny;first+=batch) {
      int count=std::min(ny-first,batch);
      progress.at(first*23/ny);
      decoder.setImageSize(nx,count);
      if (data) {
        const unsigned char *src=data;
        if (direct) {
          for (int i=0;i<count;++i) {
            int y=wy[first+i][0].index;
            if (y<0 || y>=height) continue;
            for (int j=0;j<nx;++j) {
              int x=wx[j][0].index;
              if (x>=0 && x<width)
                std::memcpy(&packed[(size_t(i)*nx+j)*depth],
                            data+(size_t(y)*width+x)*depth,depth);
            }
          }
          src=packed.data();
        } else src+=size_t(first)*width*depth;
        Fl_RGB_Image view(src,nx,count,depth);
        auto release=[](Fl_Shared_Image *p){p->release();};
        std::unique_ptr<Fl_Shared_Image,decltype(release)> part(
            Fl_Shared_Image::get(&view,0),release);
        if (!part) throw Ep128Emu::Exception("Cannot prepare source strip");
        if (!decoder.convertImageFile(part->name())) throw Stopped();
      } else if (!decoder.convertImageFile(file)) throw Stopped();
      for (int i=0;i<count;i++) {
        int y=first+i;
        const float *src=strip.p.data()+size_t(i)*nx*3;
        float *dst=(direct ? out.p : horizontal.p).data()+size_t(y)*m.w*3;
        if (direct) {
          int sy=wy[y][0].index;
          for (int x=0;x<nx;x++,dst+=3) {
            int sx=wx[x][0].index;
            std::copy_n(sy<0 || sy>=height || sx<0 || sx>=width ? border : src+x*3,3,dst);
            limitYUVColorToRGB(dst[0],dst[1],dst[2]);
          }
        } else {
          for (int x=0;x<m.w;x++) for (int ch=0;ch<3;ch++) {
            double sum=0;
            for (const Weight &v:wx[x])
              sum+=v.value*(v.index<0 || v.index>=width ? border[ch] : src[v.index*3+ch]);
            *dst++=float(sum);
          }
        }
      }
    }
    if (direct) return out;
    // Publish only complete passes. A cancelled decode cannot be a hit.
    horizontal.w=m.w; horizontal.h=height;
    if (keep) cache.key=key;
  }
  for (int y = 0; y < m.h; ++y) {
    for (int x = 0; x < m.w; ++x) {
      float values[3];
      for (int ch = 0; ch < 3; ++ch) {
        double sum = 0;
        for (const Weight &v : wy[y]) {
          sum += v.value * (v.index < 0 || v.index >= height
                                ? border[ch]
                                : horizontal.p[(size_t(v.index) * m.w + x) * 3 + ch]);
        }
        values[ch] = float(sum);
      }
      limitYUVColorToRGB(values[0], values[1], values[2]);
      for (int ch = 0; ch < 3; ++ch) {
        out.p[(size_t(y) * m.w + x) * 3 + ch] = values[ch];
      }
    }
    progress.at(23 + y * 12 / m.h);
  }
  if (sharpen) {
    // Radius-one unsharp mask, 80% of Y minus the cross blur [1,4,1]
    // with one additional tap above and below (total weight eight).
    // Keep original neighbours even when writing the result in place.
    std::vector<float> above(m.w);
    for (int x=0;x<m.w;++x) above[x]=out.p[3*x];
    for (int y=0;y<m.h;++y) {
      float *row=out.p.data()+size_t(y)*m.w*3;
      float left=row[0];
      for (int x=0;x<m.w;++x) {
        float *p=row+3*x;
        float center=p[0],right=x+1<m.w ? p[3] : center;
        float up=above[x],down=y+1<m.h ? p[3*m.w] : center;
        float detail=4*center-(left+right+up+down);
        float lo=std::min(center,std::min(std::min(left,right),std::min(up,down)));
        float hi=std::max(center,std::max(std::max(left,right),std::max(up,down)));
        p[0]=std::max(lo,std::min(hi,center+0.1f*detail));
        if (p[0]!=center) limitYUVColorToRGB(p[0],p[1],p[2]);
        above[x]=left=center;
      }
      if (!(y&31)) progress.at(35);
    }
  }
  return out;
}
struct Search {
  const ImageConvConfig &cfg;
  const Model &model;
  float py[256], pu[256], pv[256];
  std::vector<double> errors;
  std::atomic<bool> cancel;
  Search(const ImageConvConfig &c, const Model &m)
      : cfg(c), model(m), errors((m.colors == 256 || m.mode == 9) ? 0 : 65536), cancel(false)
  {
    for (int i = 0; i < 256; ++i) {
      if (m.tvc) {
        convertTVCColorToYUV(tvcCode(i & 15), py[i], pu[i], pv[i]);
      } else {
        convertEPColorToYUV(i, py[i], pu[i], pv[i]);
      }
    }
    if (errors.empty()) return;
    for (int i = 0; i < 256; ++i) {
      for (int j = 0; j < 256; ++j) {
        double y = py[i] - py[j], u = pu[i] - pu[j], v = pv[i] - pv[j];
        errors[i * 256 + j] = y * y + c.colorErrorScale * (u * u + v * v);
      }
    }
  }
  int nearest(float y, float u, float v) const
  {
    int best = 0;
    double err = std::numeric_limits<double>::max();
    for (int i = 0; i < model.candidates; ++i) {
      double a = y - py[i], b = u - pu[i], c = v - pv[i],
             e = a * a + cfg.colorErrorScale * (b * b + c * c);
      if (e < err) {
        err = e;
        best = i;
      }
    }
    return best;
  }
  double error(const Hist &h, const Palette &p) const
  {
    double sum = 0;
    for (int a = 0; a < model.candidates; ++a) {
      if (h[a]) {
        double best = 1e30;
        for (int i = 0; i < model.colors; ++i) {
          best = std::min(best, errors[a * 256 + p[i]]);
        }
        sum += h[a] * best;
      }
    }
    return sum;
  }
  Palette initial(int bias) const
  {
    Palette p = {{0}};
    for (int i = 0; i < model.freeColors; ++i) {
      if (i < 8 && cfg.paletteColors[i] >= 0) {
        p[i] = static_cast<unsigned char>(model.tvc ? tvcIndex(cfg.paletteColors[i])
                                                    : (cfg.paletteColors[i] & 255));
      }
    }
    if (model.biased) {
      for (int i = 8; i < 16; ++i) {
        p[i] = static_cast<unsigned char>((bias << 3) | (i & 7));
      }
    }
    if (model.colors == 256 || model.mode == 9) {
      for (int i = 0; i < model.colors; ++i) {
        p[i] = static_cast<unsigned char>(i);
      }
    }
    return p;
  }
  Palette quick(const Hist &h, int bias) const
  {
    Palette p = initial(bias);
    std::vector<int> order(model.candidates);
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return h[a] > h[b]; });
    bool used[256] = {false};
    if (model.biased) {
      for (int i = 8; i < 16; ++i) {
        used[p[i]] = true;
      }
    }
    for (int i = 0; i < model.freeColors; ++i) {
      if (i < 8 && cfg.paletteColors[i] >= 0) {
        used[p[i]] = true;
      }
    }
    size_t next = 0;
    for (int i = 0; i < model.freeColors; ++i) {
      if (!(i < 8 && cfg.paletteColors[i] >= 0)) {
        while (next < order.size() && used[order[next]]) {
          ++next;
        }
        p[i] = static_cast<unsigned char>(next < order.size() ? order[next++] : 0);
        used[p[i]] = true;
      }
    }
    return p;
  }
  Palette optimize(const Hist &h, int bias, int effort, Progress *poll=nullptr)
  {
    if (model.colors == 256 || model.mode == 9) {
      return initial(bias);
    }
    Palette winner = quick(h, bias);
    double best = error(h, winner);
    if (best < 1e-18) {
      return winner;
    }
    uint32_t seed = 2166136261U;
    for (int i = 0; i < model.candidates; ++i) {
      seed ^= uint32_t(h[i]);
      seed *= 16777619U;
    }
    std::vector<int> active;
    for (int i = 0; i < model.candidates; ++i) {
      if (h[i]) {
        active.push_back(i);
      }
    }
    int trials = std::max(1, (effort + 1) / 2);
    for (int trial = 0; trial < trials; ++trial) {
      Palette p = trial ? initial(bias) : winner;
      if (trial) {
        for (int i = 0; i < model.freeColors; ++i) {
          if (!(i < 8 && cfg.paletteColors[i] >= 0)) {
            seed = seed * 1664525U + 1013904223U;
            p[i] = static_cast<unsigned char>(seed % model.candidates);
          }
        }
      }
      double current = error(h, p);
      for (int sweep = 0; sweep < effort + 2; ++sweep) {
        if (poll) poll->at(0);
        bool changed = false;
        for (int slot = 0; slot < model.freeColors; ++slot) {
          if (cancel.load()) {
            return winner;
          }
          if (slot < 8 && cfg.paletteColors[slot] >= 0) {
            continue;
          }
          std::vector<double> without(active.size(), 1e30);
          for (size_t a = 0; a < active.size(); ++a) {
            for (int j = 0; j < model.colors; ++j) {
              if (j != slot) {
                without[a] = std::min(without[a], errors[active[a] * 256 + p[j]]);
              }
            }
          }
          int color = p[slot];
          double value = current;
          for (int candidate = 0; candidate < model.candidates; ++candidate) {
            double sum = 0;
            for (size_t a = 0; a < active.size(); ++a) {
              sum +=
                  h[active[a]] * std::min(without[a], errors[active[a] * 256 + candidate]);
              if (sum > value) {
                break;
              }
            }
            if (sum < value - 1e-12) {
              value = sum;
              color = candidate;
            }
          }
          if (color != p[slot]) {
            p[slot] = static_cast<unsigned char>(color);
            current = value;
            changed = true;
          }
        }
        if (!changed) {
          break;
        }
      }
      if (current < best) {
        best = current;
        winner = p;
      }
    }
    return winner;
  }
};
static std::vector<Hist> prefix(const Raster &r, const Search &search, Progress &progress)
{
  std::vector<Hist> rows(size_t(r.h) + 1);
  rows[0].fill(0);
  for (int y = 0; y < r.h; ++y) {
    progress.at(35);
    rows[y + 1] = rows[y];
    for (int x = 0; x < r.w; ++x) {
      size_t i = (size_t(y) * r.w + x) * 3;
      ++rows[y + 1][search.nearest(r.p[i], r.p[i + 1], r.p[i + 2])];
    }
  }
  return rows;
}
static Hist range(const std::vector<Hist> &rows, int first, int end)
{
  Hist h;
  for (int c = 0; c < 256; ++c) {
    h[c] = rows[end][c] - rows[first][c];
  }
  return h;
}
static long number(const std::string &text, size_t &pos)
{
  while (pos < text.size() && text[pos] == ' ') {
    ++pos;
  }
  if (pos == text.size() || text[pos] < '0' || text[pos] > '9') {
    throw Ep128Emu::Exception("Expected a positive band number");
  }
  long value = 0;
  while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
    value = value * 10 + text[pos++] - '0';
    if (value > 32768) {
      throw Ep128Emu::Exception("Band number out of range");
    }
  }
  return value;
}
static void delimiter(const std::string &s, size_t &p, char c)
{
  while (p < s.size() && s[p] == ' ') {
    ++p;
  }
  if (p >= s.size() || s[p++] != c) {
    throw Ep128Emu::Exception("Use contiguous 1-based bands, for example 1-96:0;97-288:1");
  }
}
static std::vector<Band> custom(const std::string &text, int height, int unit,
                                bool *adjusted=nullptr, int requested=0)
{
  std::vector<Band> bands;
  size_t p = 0;
  int expected = 1;
  while (p < text.size()) {
    int first = int(number(text, p));
    delimiter(text, p, '-');
    int end = int(number(text, p));
    delimiter(text, p, ':');
    int step = int(number(text, p));
    if (first != expected || end < first || end > std::max(height,requested)) {
      throw Ep128Emu::Exception(
          "Palette bands must cover the entire output without overlaps or gaps");
    }
    // Validate the requested ranges, then move each shared boundary once.
    // A range wholly absorbed by its predecessor contributes no empty band.
    int start=VideoMode::alignBand(first-1,unit);
    int limit=std::min(height,VideoMode::alignBand(end,unit));
    int amount=step ? VideoMode::alignBand(step,unit) : limit-start;
    if (adjusted) {
      // Check the plan without expanding it into per-row bands while typing.
      if (limit!=end || (step && step<end-first+1 && amount!=step))
        *adjusted=true;
    } else {
      for (int y=start; y<limit; y+=amount)
        bands.push_back({y,std::min(limit,y+amount)});
    }
    expected = end + 1;
    while (p < text.size() && text[p] == ' ') {
      ++p;
    }
    if (p == text.size()) {
      break;
    }
    delimiter(text, p, ';');
  }
  if (expected != height + 1 && (!requested || expected != requested + 1)) {
    throw Ep128Emu::Exception("Palette bands must cover the entire output height");
  }
  return bands;
}
static std::vector<Band> automatic(const std::vector<Hist> &rows, Search &search, int bias,
                                   int budget, Progress &progress)
{
  int height = int(rows.size()) - 1;
  std::vector<Band> bands(1, Band{0, height});
  int stride = std::max(1, (height + 511) / 512);
  int unit = search.model.image->cellHeight;
  stride = VideoMode::alignBand(stride,unit);
  struct Candidate { double gain; int split; };
  std::vector<Candidate> best(1, Candidate{0, -1});
  while (int(bands.size()) < std::min(height, budget)) {
    progress.at(44);
    double gain = 1e-12;
    int chosen = -1, split = 0;
    for (size_t i = 0; i < bands.size(); ++i) {
      Candidate &candidate = best[i];
      if (candidate.split < 0) {
        candidate = {0, 0};
        Hist parent = range(rows, bands[i].first, bands[i].end);
        double old = search.error(parent, search.quick(parent, bias));
        for (int y = bands[i].first + stride; y < bands[i].end; y += stride) {
          progress.at(44);
          Hist a = range(rows, bands[i].first, y), b = range(rows, y, bands[i].end);
          double delta = old - search.error(a, search.quick(a, bias)) -
                         search.error(b, search.quick(b, bias));
          if (delta > candidate.gain) {
            candidate = {delta, y};
          }
        }
      }
      if (candidate.gain > gain) {
        gain = candidate.gain;
        chosen = int(i);
        split = candidate.split;
      }
    }
    if (chosen < 0) {
      break;
    }
    int end = bands[chosen].end;
    bands[chosen].end = split;
    bands.insert(bands.begin() + chosen + 1, Band{split, end});
    best[chosen] = {0, -1};
    best.insert(best.begin() + chosen + 1, Candidate{0, -1});
  }
  return bands;
}
static std::string describe(const std::vector<Band> &bands)
{
  std::ostringstream s;
  for (size_t i = 0; i < bands.size(); ++i) {
    if (i) {
      s << ';';
    }
    s << bands[i].first + 1 << '-' << bands[i].end << ":0";
  }
  return s.str();
}
static int chooseBias(const std::vector<Hist> &rows, Search &search, Progress &progress)
{
  if (!search.model.biased) {
    if (search.cfg.skipBiasColors && VideoMode(search.cfg.conversionType).canSkipBias())
      return std::max(0,search.cfg.fixBias);
    return 0;
  }
  if (search.cfg.fixBias >= 0) {
    return search.cfg.fixBias;
  }
  Hist total = range(rows, 0, int(rows.size()) - 1);
  double best = 1e30;
  int selected = 0;
  for (int bias = 0; bias < 32; ++bias) {
    Palette p = search.optimize(total, bias, 1, &progress);
    double e = search.error(total, p);
    if (e < best) {
      best = e;
      selected = bias;
    }
    progress.at(36 + bias / 4);
  }
  return selected;
}
static std::vector<Band> plan(const ImageConvConfig &c, int height,
                              const std::vector<Hist> &rows, Search &search, int bias,
                              Progress &progress)
{
  if (search.model.mode == 5 || search.model.mode == 9) {
    return {{0, height}};
  }
  int kind = c.modernPalette < 0 ? (c.paletteResolution ? 1 : 0) : c.modernPalette;
  if (search.model.tvc) {
    if (c.modernPalette > 0) {
      throw Ep128Emu::Exception("TVC KEP supports a single palette");
    }
    return {{0, height}};
  }
  if (kind == 2) {
    return custom(c.modernRanges,height,search.model.image->cellHeight,
                  nullptr,search.model.sampleHeight);
  }
  if (kind == 3) {
    return automatic(rows, search, bias, c.modernBudget, progress);
  }
  std::vector<Band> result;
  int step = kind == 0 ? height : c.modernStep;
  step=VideoMode::alignBand(step,search.model.image->cellHeight);
  for (int y = 0; y < height; y += step) {
    result.push_back({y, std::min(height, y + step)});
  }
  return result;
}
static std::vector<Palette> optimizeBands(const std::vector<Band> &bands,
                                          const std::vector<Hist> &rows, Search &search,
                                          int bias, Progress &progress)
{
  std::vector<Palette> output(bands.size());
  std::atomic<size_t> next(0), done(0);
  Ep128Emu::Mutex lock;
  std::exception_ptr error;
  std::map<Hist, Palette> cache;
  int workers = search.cfg.modernWorkers;
  if (!workers) {
    workers = std::max(1, std::min(4, processorCount() - 1));
  }
  workers = std::min(workers, int(bands.size()));
  auto worker = [&]() {
    try {
      while (!search.cancel.load()) {
        size_t i = next.fetch_add(1);
        if (i >= bands.size()) {
          break;
        }
        Hist h = rows.empty() ? Hist{} : range(rows, bands[i].first, bands[i].end);
        bool found = false;
        {
          Guard guard(lock);
          auto it = cache.find(h);
          if (it != cache.end()) {
            output[i] = it->second;
            found = true;
          }
        }
        if (!found) {
          output[i] = search.optimize(
              h, bias, search.cfg.conversionQuality + (search.model.mode == 4 ? 2 : 0),
              workers==1 ? &progress : nullptr);
          Guard guard(lock);
          cache.emplace(h, output[i]);
        }
        done.fetch_add(1);
        if (workers==1) progress.at(45 + int(done.load()*35/bands.size()));
      }
    } catch (...) {
      Guard guard(lock);
      if (!error) {
        error = std::current_exception();
      }
      search.cancel.store(true);
    }
  };
  // A single band does not need a thread, a join or the 10 ms poll.
  if (workers==1) {
    worker();
    if (error) std::rethrow_exception(error);
    return output;
  }
  std::function<void()> job = worker;
  std::vector<std::unique_ptr<PaletteWorker>> threads;
  threads.reserve(workers);
  Ep128Emu::ThreadLock poll(false);
  try {
    for (int i = 0; i < workers; ++i) {
      threads.emplace_back(new PaletteWorker(job));
      threads.back()->start();
    }
    while (done.load() < bands.size() && !search.cancel.load()) {
      progress.at(45 + int(done.load() * 35 / bands.size()));
      poll.wait(10);
    }
  } catch (...) {
    search.cancel.store(true);
    for (auto &t : threads) {
      t->join();
    }
    throw;
  }
  for (auto &t : threads) {
    t->join();
  }
  if (error) {
    std::rethrow_exception(error);
  }
  return output;
}
// Error diffusion remains ordered across all rows and across palette boundaries.
#include "characters.inc"
#include "charfit.inc"
// Anchor the mixture at the nearest ink. Project onto each segment in
// weighted YUV, charging 20% of the mixture variance to avoid distant
// complements. This needs two linear scans, including every FIXBIAS slot.
static int bayer16(const Search &s,const Palette &pal,int count,
                   double y,double u,double v,float threshold)
{
  double error[16];
  int a=0;
  for (int i=0;i<count;i++) {
    int c=pal[i];
    double dy=y-s.py[c],du=u-s.pu[c],dv=v-s.pv[c];
    error[i]=dy*dy+s.cfg.colorErrorScale*(du*du+dv*dv);
    if (error[i]<error[a]) a=i;
  }
  int b=a;
  double best=0,mix=0;
  for (int i=0;i<count;i++) {
    double span=0.8*s.errors[pal[a]*256+pal[i]];
    double gain=span-(error[i]-error[a]);
    if (gain<=0 || gain*gain<=best*span) continue;
    best=gain*gain/span;
    mix=0.5*gain/span;
    b=i;
  }
  // Keep the matrix phase stable as the nearest endpoint changes.
  if (pal[a]>pal[b]) threshold=1.0f-threshold;
  return mix>threshold ? b : a;
}

static void quantize(const Raster &r, Model &m, Search &search,
                     const std::vector<Band> &bands, const std::vector<Palette> &palettes,
                     int bias, Progress &progress)
{
  const ImageConvConfig &c = search.cfg;
  const int dither=c.modernDither();
  // Index the matrix by stored scanline within a field. Both fields
  // need the entire tile, otherwise their average cancels the checkerboard.
  // A repeated pair in one field
  // occupies display lines 0,1 (progressive) or 0,2 / 1,3 (interlaced).
  const bool compact=m.image->repeatLines && dither==4;
  const int fields=m.interlace ? 2 : 1;
  const int height=compact ? r.h/2 : r.h;
  YUVImage input(r.w, height), errors(r.w, height);
  IndexedImage indexed(r.w, height);
  errors.clear();
  for (int y = 0; y < height; ++y) {
    int line=compact ? y+(y & ~(fields-1)) : y;
    for (int x = 0; x < r.w; ++x) {
      size_t i = (size_t(line) * r.w + x) * 3;
      input.setPixel(x, y, r.p[i], r.p[i + 1], r.p[i + 2]);
    }
  }
  bool pre = (m.mode == 2 && dither != 0);
  Palette all;
  for (int i = 0; i < 256; ++i) {
    all[i] = static_cast<unsigned char>(i);
  }
  if (pre) {
    for (int y = 0; y < height; ++y) {
      progress.at(80);
      if (dither>=4)
        ditherLine_ordered(indexed,input,y,dither,all.data(),256,search.py,
                           dither==4 ? c.bayerSize : 0,float(c.ditherDiffusion),
                           dither==4 ? y/fields : y);
      else
        ditherLine(indexed,input,errors,y,dither,c.ditherDiffusion,
                   c.colorErrorScale,all.data(),256,search.py,search.pu,search.pv);
    }
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < r.w; ++x) {
        int i = indexed[y][x];
        input.setPixel(x, y, search.py[i], search.pu[i], search.pv[i]);
      }
    }
    errors.clear();
  }
  const bool block=VideoMode(c.conversionType).block;
  const int blockRows=block ? m.image->cellHeight : 1;
  const int samples=8*blockRows;
  // Reuse a single distance table, even for 256-line blocks.
  std::vector<double> distances((block || m.attribute) ? m.colors*samples : 0);
  std::vector<std::pair<int,int>> pairs(size_t(r.w)/8);
  int storedRow=0;
  size_t band = 0;
  for (int y = 0; y < r.h; ++y) {
    while (y >= bands[band].end) {
      ++band;
    }
    const Palette &palette = palettes[band];
    m.image->setFixBias(y, bias);
    for (int i = 0; i < std::min(8, m.colors); ++i) {
      m.image->setPaletteColor(y, i, m.tvc ? tvcCode(palette[i]) : palette[i]);
    }
    if (!m.attribute && !block) {
      if (compact && (y & fields)) continue;
      const int row=storedRow++;
      unsigned used=0;
      if (m.mode == 9 && dither >= 4) {
        ditherLine_ordered_TVC16(indexed,input,row,dither,dither==4 ? c.bayerSize : 0,
                                  float(c.ditherDiffusion),
                                  dither==4 ? row/fields : row);
      } else if (dither==4 && (m.mode==3 || m.mode==4)) {
        const int size=c.bayerSize ? c.bayerSize : 64;
        for (int x=0;x<r.w;x++) {
          float t=bayerThreshold(x,row/fields,size);
          t=0.5f+float(c.ditherDiffusion)*(t-0.5f);
          indexed[row][x]=static_cast<unsigned char>(bayer16(search,palette,m.colors,
              input.y(x,row),input.u(x,row),input.v(x,row),t));
        }
      } else if (!pre && dither>=4) {
        ditherLine_ordered(indexed,input,row,dither,palette.data(),m.colors,search.py,
                           dither==4 ? c.bayerSize : 0,float(c.ditherDiffusion),
                           dither==4 ? row/fields : row);
      } else {
        ditherLine(indexed, input, errors, row, pre ? 0 : dither, c.ditherDiffusion,
                   c.colorErrorScale, palette.data(), m.colors, search.py, search.pu,
                   search.pv);
      }
      for (int x = 0; x < r.w; ++x) {
        int value = indexed[row][x];
        if (m.mode == 9) {
          value = (value == 8 ? 0 : value);
          value = (value & 6) | ((value & 1) << 3) | ((value & 8) >> 3);
        }
        used|=1U<<(value&15);
        m.image->setPixel(x, y, value);
        if (compact) m.image->setPixel(x,y+fields,value);
      }
      if (!m.slots.empty()) m.slots[y]=used;
    } else {
      // Each 8 x N cell shares one pair of palette entries.
      unsigned used=0;
      if (y%blockRows==0) for (int x = 0; x < r.w; x += 8) {
        double best = 1e30;
        int a = 0, b = 0;
        for (int k = 0; k < samples; ++k) {
          int xx=x+k%8, yy0=y+k/8;
          float yy = input.y(xx, yy0), u = input.u(xx, yy0), v = input.v(xx, yy0);
          double weight=c.conversionQuality>1 ? edgeWeight(r,xx,yy0) : 1.0;
          for (int t = 0; t < m.colors; ++t) {
            int code = palette[t];
            double dy = yy - search.py[code], du = u - search.pu[code],
                   dv = v - search.pv[code];
            distances[t*samples+k] = weight*(dy*dy+c.colorErrorScale*(du*du+dv*dv));
          }
        }
        for (int ca = 0; ca < m.colors; ++ca) {
          for (int cb = ca; cb < m.colors; ++cb) {
            double cost = 0;
            for (int k = 0; k < samples; ++k) {
              cost += std::min(distances[ca*samples+k], distances[cb*samples+k]);
            }
            if (cost < best) {
              best = cost;
              a = ca;
              b = cb;
            }
          }
        }
        pairs[size_t(x) / 8] = {a, b};

      }
      for (int step = 0; step < r.w; ++step) {
        int x = (y & 1) ? r.w - 1 - step : step;
        auto pair = pairs[size_t(x) / 8];
        if (!m.tvc && !(x&7)) m.image->setAttributes(x,y,pair.first,pair.second);
        float yy = input.y(x, y) + errors.y(x, y), u = input.u(x, y) + errors.u(x, y),
              v = input.v(x, y) + errors.v(x, y);
        double best = 1e30;
        int selected = 0;
        int codes[2] = {palette[pair.first], palette[pair.second]};
        for (int k = 0; k < 2; ++k) {
          double a = yy - search.py[codes[k]], b = u - search.pu[codes[k]],
                 d = v - search.pv[codes[k]],
                 e = a * a + c.colorErrorScale * (b * b + d * d);
          if (e < best) {
            best = e;
            selected = k;
          }
        }
        int slot=selected ? pair.second : pair.first;
        used|=1U<<slot;
        int val=m.tvc ? slot : selected;
        if (m.mode==9) {
          if (val==8) val=0;
          val=(val&6)|((val&1)<<3)|((val&8)>>3);
        }
        m.image->setPixel(x,y,val);
        if (dither > 0) {
          float e[3] = {float((yy - search.py[codes[selected]]) * c.ditherDiffusion),
                        float((u - search.pu[codes[selected]]) * c.ditherDiffusion),
                        float((v - search.pv[codes[selected]]) * c.ditherDiffusion)};
          static const int fs[][3] = {{1, 0, 7}, {-1, 1, 3}, {0, 1, 5}, {1, 1, 1}};
          static const int st[][3] = {{1, 0, 8},  {2, 0, 4}, {-2, 1, 2}, {-1, 1, 4},
                                      {0, 1, 8},  {1, 1, 4}, {2, 1, 2},  {-2, 2, 1},
                                      {-1, 2, 2}, {0, 2, 4}, {1, 2, 2},  {2, 2, 1}};
          static const int ja[][3] = {{1, 0, 7},  {2, 0, 5}, {-2, 1, 3}, {-1, 1, 5},
                                      {0, 1, 7},  {1, 1, 5}, {2, 1, 3},  {-2, 2, 1},
                                      {-1, 2, 3}, {0, 2, 5}, {1, 2, 3},  {2, 2, 1}};
          const int(*table)[3] = c.ditherType == 1 ? fs : (c.ditherType == 2 ? st : ja);
          int count = c.ditherType == 1 ? 4 : 12;
          float norm = c.ditherType == 1 ? 16.0f : (c.ditherType == 2 ? 42.0f : 48.0f);
          for (int k = 0; k < count; ++k) {
            int xx = x + ((y & 1) ? -table[k][0] : table[k][0]), row = y + table[k][1];
            if (xx < 0 || xx >= r.w || row >= r.h) {
              continue;
            }
            float weight = table[k][2] / norm;
            errors.y(xx, row) += e[0] * weight;
            errors.u(xx, row) += e[1] * weight;
            errors.v(xx, row) += e[2] * weight;
          }
        }
      }
      if (!m.slots.empty()) m.slots[y]=used;
    }
    progress.at(80 + y * 19 / r.h);
  }
  if (m.image->repeatLines && !compact) {
    int n=m.interlace ? 2 : 1;
    for (int y=0; y<m.h; ++y) if (y&n)
      for (int x=0; x<m.w; ++x) m.image->setPixel(x,y,indexed[y-n][x]);
  }
  m.image->setBorderColor(c.borderColor);
}

// The histogram search cannot predict which slots survive cell constraints,
// shared glyphs and dithering. Retry only when an unpinned slot is unused
// and some source colours are still missing from that band.
static void refineSlots(const Raster &r,Model &m,Search &s,const std::vector<Hist> &rows,
                        const std::vector<Band> &bands,std::vector<Palette> &pal,
                        int bias,Progress &progress)
{
  if (m.slots.empty()) return;
  const auto &cfg=s.cfg;
  ImageData &img=*m.image;
  const VideoMode v(cfg.conversionType);
  unsigned available=0;
  for (int k=0;k<m.freeColors;k++)
    if (cfg.paletteColors[k]<0) available|=1U<<k;
  if (!available) return;
  auto score=[&]() {
    double sum=0,weighted=0;
    for (int y=0;y<r.h;y++) {
      if (!(y&31)) progress.at(99);
      for (int x=0;x<r.w;x++) {
        int c=img.getPixelColor(x,y);
        if (m.tvc) c=tvcIndex(c);
        auto a=&r.p[(size_t(y)*r.w+x)*3];
        double dy=a[0]-s.py[c],du=a[1]-s.pu[c],dv=a[2]-s.pv[c];
        double e=dy*dy+cfg.colorErrorScale*(du*du+dv*dv);
        sum+=e;
        weighted+=e*edgeWeight(r,x,y);
      }
    }
    return std::make_pair(sum,cfg.modernDither()==4 ? bayerScore(r,img,s) : weighted);
  };
  for (int pass=0;pass<(cfg.conversionQuality>=7 ? 2 : 1);pass++) {
    bool changed=false;
    for (size_t i=0;i<bands.size();i++) {
      const Band &band=bands[i];
      auto &p=pal[i];
      unsigned used=0;
      for (int y=band.first;y<band.end;y++) used|=m.slots[y];
      if (v.ch) {
        // The winning group order may differ from the initial palette.
        int line=band.first;
        size_t pos=img.getPaletteDataOffset((img[5]&4) ? (line&1) : 0);
        if (img[4]) pos+=size_t(line/(m.interlace ? 2 : 1))*img.paletteSize();
        for (int k=0;k<m.freeColors;k++) p[k]=img[pos+k];
        // CH 2x2 may address the second pair through slots 4 and 5.
        if (v.base==2) used|=(used&48)>>2;
      }
      if (!(available&~used)) continue;
      Hist h=range(rows,band.first,band.end);
      for (int k=0;k<m.freeColors;k++) {
        if (!((available&~used)&(1U<<k))) continue;
        double best=0;
        int choice=-1;
        for (int c=0;c<m.candidates;c++) if (h[c]) {
          double loss=1e30;
          for (int j=0;j<m.colors;j++)
            loss=std::min(loss,s.errors[c*256+p[j]]);
          double gain=loss*h[c];
          if (gain>best) { best=gain; choice=c; }
        }
        if (choice<0) break;
        p[k]=static_cast<unsigned char>(choice);
        changed=true;
      }
    }
    if (!changed) return;
    auto before=score();
    std::vector<unsigned char> saved(&img[0],&img[0]+img.size()),font,screen;
    int mask=img.altMask;
    if (v.ch) {
      font.swap(img.glyphs);
      screen.swap(img.screen);
      characters(r,m,s,bands,pal,bias,progress,false);
    } else quantize(r,m,s,bands,pal,bias,progress);
    auto after=score();
    // Require a genuine RMS reduction without sacrificing edges or Bayer tone.
    if (!(after.first<before.first-1e-12 && after.second<=before.second)) {
      std::copy(saved.begin(),saved.end(),&img[0]);
      img.glyphs.swap(font);
      img.screen.swap(screen);
      img.altMask=mask;
      return;
    }
  }
}
} // namespace

bool customBandsAdjusted(const std::string &text, int height, int unit)
{
  bool adjusted=false;
  try {
    custom(text,height,unit,&adjusted);
  } catch (const Ep128Emu::Exception &) {
    return false; // Incomplete input is not an alignment conflict.
  }
  return adjusted;
}

// The GUI drops all stages on file replacement or a new clipboard image.
// Both fields share the sampled raster, band boundaries and one FIXBIAS.
// Use a symmetric cost for these decisions, even if the weights are swapped.
static const ImageConvConfig &planningConfig(const ImageConvConfig &c,
                                            std::unique_ptr<ImageConvConfig> &copy)
{
  if (!VideoMode(c.conversionType).alternating(c)) return c;
  copy.reset(new ImageConvConfig);
  copy->copySettings(c);
  copy->colorErrorScale=std::sqrt(c.colorErrorScale*c.oddColorErrorScale);
  return *copy;
}

struct ModernPreviewCache {
  std::string file;
  SourceCache source;
  std::array<int,12> geometry{};
  std::array<double,8> adjustments{};
  ModernRaster image{0,0};
  std::vector<Hist> rows;
  double errorScale=-1;
};

static ModernPreviewCache &prepare(const char *file,const ImageConvConfig &c, Model &m,
    Search &search,Progress &progress,ModernPreviewCache &local,
    std::shared_ptr<ModernPreviewCache> *cache,bool average)
{
    const bool fixedHardware = m.colors == 256 || m.mode == 9;
    ModernPreviewCache *entry=&local;
    if (cache) {
      const size_t bytes=size_t(m.w)*m.h*3*sizeof(float)+(size_t(m.h)+1)*sizeof(Hist);
      if (bytes<=16U*1024U*1024U) {
        const std::array<int,12> geometry={{m.w,m.h,m.fieldHeight,m.sampleHeight,(*m.image)[8],
            m.tvc,average && m.image->repeatLines,c.borderColor,c.modernFit,c.scaleMode,
            c.modernFilter,c.noInterpolation}};
        const std::array<double,8> adjustments={{c.gammaCorrection,c.yMin,c.yMax,
            c.colorSaturationMult,c.scaleX,c.scaleY,c.offsetX,c.offsetY}};
        if (!*cache || (*cache)->file!=file) {
          *cache=std::make_shared<ModernPreviewCache>();
          (*cache)->file=file;
        }
        entry=cache->get();
        if (entry->geometry!=geometry || entry->adjustments!=adjustments) {
          entry->image=Raster(0,0);
          entry->rows.clear();
          entry->geometry=geometry;
          entry->adjustments=adjustments;
        }
      } else cache->reset();
    }
    if (!entry->image.w) {
      progress.text("Modern: resampling to native pixels");
      Raster sampled = resample(file,entry->source,c,m,progress);
      if (average && m.image->repeatLines) {
        int n=m.interlace ? 2 : 1;
        for (int y=0; y<m.h; ++y) if (!(y&n))
          for (int k=0; k<m.w*3; ++k) {
            float &a=sampled.p[y*m.w*3+k], &b=sampled.p[(y+n)*m.w*3+k];
            a=b=(a+b)*0.5f;
          }
      }
      entry->image=std::move(sampled);
    }
    const Raster &image=entry->image;
    if (!fixedHardware && (entry->rows.empty() || entry->errorScale!=c.colorErrorScale)) {
      entry->rows=prefix(image,search,progress);
      entry->errorScale=c.colorErrorScale;
    }
    return *entry;
}
ImageData *convertModernImage(const char *file, const ImageConvConfig &c,
                              void (*message)(void *, const char *),
                              bool (*percent)(void *, int), void *user,
                              std::shared_ptr<ModernPreviewCache> *cache, bool trimCells,
                              ConversionReport *report)
{
  Progress progress(message, percent, user);
  try {
    Model m(file, c, trimCells);
    std::unique_ptr<ImageConvConfig> field;
    const auto &common=planningConfig(c,field);
    Search search(common,m);
    ModernPreviewCache local;
    auto &entry=prepare(file,common,m,search,progress,local,cache,true);
    const auto &image=entry.image;
    const std::vector<Hist> empty;
    const auto &rows=(m.colors==256 || m.mode==9) ? empty : entry.rows;
    progress.text("Modern: selecting shared FIXBIAS");
    int bias = chooseBias(rows, search, progress);
    auto bands = plan(c, m.h, rows, search, bias, progress);
    for (Band b : bands)
      if (b.end % m.image->cellHeight)
        throw Ep128Emu::Exception("Palette bands must follow whole cells or line pairs");
    if ((c.getOutputFormat() >= 3 && c.getOutputFormat() <= 6) && bands.size() != 1) {
      throw Ep128Emu::Exception("Select Raw image + LPT or IVIEW for multiple palettes");
    }
    progress.text("Modern bands: " + describe(bands));
    auto render=[&](Search &pass,const std::vector<Hist> &hist) {
      auto palettes=optimizeBands(bands,hist,pass,bias,progress);
      progress.text("Modern: ordered dithering");
      if (m.image->glyphCount || m.attribute || VideoMode(c.conversionType).block)
        adaptCells(image,m,pass,hist,bands,palettes,bias,progress);
      if (!m.image->glyphCount)
        quantize(image,m,pass,bands,palettes,bias,progress);
      refineSlots(image,m,pass,hist,bands,palettes,bias,progress);
    };
    if (!field) render(search,rows);
    else {
      // As in the comparison tool, preserve the complete raster context
      // for error diffusion, cell optimisation and cross-line palette search.
      auto pass=[&](int parity,double scale) {
        progress.fieldPass=parity;
        field->colorErrorScale=scale;
        Search weighted(*field,m);
        render(weighted,prefix(image,weighted,progress));
      };
      pass(0,c.colorErrorScale);
      // The image header, mode and bias precede both field payloads.
      // Each payload starts at its palette and includes all plane bytes.
      ImageData &img=*m.image;
      size_t first=img.getPaletteDataOffset(),second=img.getPaletteDataOffset(1);
      if (!first || second<=first || second-first!=img.size()-second)
        throw Ep128Emu::Exception("Invalid independent field layout");
      std::vector<unsigned char> even(&img[first],&img[second]);
      pass(1,c.oddColorErrorScale);
      std::copy(even.begin(),even.end(),&img[first]);
      progress.fieldPass=-1;
    }
    if (m.image->glyphCount) {
      progress.text("Modern: fitting character banks");
      fitCharacterBanks(image,m,search,bias,bands,progress);
    }
    progress.at(100);
    std::ostringstream done;
    done << "Modern: " << bands.size() << " palettes, FIXBIAS " << bias;
    if (field) done << ", even/odd chroma " << c.colorErrorScale << "/" << c.oddColorErrorScale;
    progress.text(done.str());
    if (report) report->measure(*m.image,c,nullptr,image.p.data());
    if (report && trimCells && m.image->glyphCount)
      m.image->editSamples=image.p;
    return m.image.release();
  } catch (const Stopped &) {
    return 0;
  }
}
std::string suggestModernBands(const char *file, const ImageConvConfig &c,
                               void (*message)(void *, const char *),
                               bool (*percent)(void *, int), void *user, bool trimCells,
                               std::shared_ptr<ModernPreviewCache> *cache)
{
  Progress progress(message, percent, user);
  try {
    Model m(file, c, trimCells);
    std::unique_ptr<ImageConvConfig> field;
    const auto &common=planningConfig(c,field);
    Search search(common,m);
    ModernPreviewCache local;
    const auto &rows=prepare(file,common,m,search,progress,local,cache,false).rows;
    if (m.colors == 256 || m.mode == 9) return describe({{0, m.h}});
    int bias = chooseBias(rows, search, progress);
    return describe(automatic(rows, search, bias, c.modernBudget, progress));
  } catch (const Stopped &) {
    return std::string();
  }
}
} // namespace Ep128ImgConv
