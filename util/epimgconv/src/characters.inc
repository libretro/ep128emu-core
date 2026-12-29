// SPDX-License-Identifier: GPL-2.0-or-later
// Included in the Modern converter's private namespace.
// Candidate palette search for 8 x N cells. Each cell votes for its least
// expensive legal pair. Different slots may share the same hardware colour.
static float edgeWeight(const Raster &r, int x, int y)
{
  const float *p=&r.p[(size_t(y)*r.w+x)*3];
  float edge=0;
  auto compare=[&](const float *q) {
    float a=p[0]-q[0], b=p[1]-q[1], c=p[2]-q[2];
    edge=std::max(edge,a*a+b*b+c*c);
  };
  if (x) compare(p-3);
  if (x+1<r.w) compare(p+3);
  if (y) compare(p-3*r.w);
  if (y+1<r.h) compare(p+3*r.w);
  return 1.0f+std::min(1.0f,4.0f*edge);
}

// Keep a sparse list of coherent transitions inside each two-colour cell.
// Compare samples three pixels apart to span the antialiasing fringe.
// Parallel differences on both sides reject isolated specks and thin noise.
struct CellEdges {
  struct Edge { unsigned short a,b; float penalty; };
  std::vector<Edge> edges;
  std::vector<size_t> start;
  CellEdges(const Raster &r,int h,const Search &s,const std::vector<Hist> &rows,
            bool enabled,Progress &progress) {
    if (!enabled || rows.empty()) return;
    const float chroma=s.cfg.colorErrorScale;
    const int cols=r.w/8;
    const auto &hist=rows.back();
    // Require two substantial regions. Rare antialias shades should not
    // displace a useful pair even if they occur along a long boundary.
    auto common=[&](const float *p) {
      return hist[s.nearest(p[0],p[1],p[2])]*50>=size_t(r.w)*r.h;
    };
    start.reserve(cols*(r.h/h)+1);
    for (int row=0;row<r.h;row+=h) for (int col=0;col<r.w;col+=8) {
      if (!(start.size()&255)) progress.at(80);
      start.push_back(edges.size());
      float lo=1, hi=0;
      for (int j=0;j<h;++j) for (int x=0;x<8;++x) {
        float y=r.p[((row+j)*r.w+col+x)*3];
        lo=std::min(lo,y); hi=std::max(hi,y);
      }
      // High contrast already has a large squared colour error.
      float scale=0.02f/(0.02f+(hi-lo)*(hi-lo));
      // Budget up to two 8x8 cells of normalised squared error per
      // transition before local contrast and spatial support attenuate it.
      float penalty=128.0f*scale*scale;
      auto check=[&](int x,int y,bool horizontal) {
        int unit=horizontal ? 3 : 3*r.w;
        int side=horizontal ? 3*r.w : 3;
        int step=3*unit;
        if (horizontal ? col+x<2 || col+x+5>=r.w : row+y<2 || row+y+5>=r.h) return;
        const float *p=&r.p[((row+y)*r.w+col+x)*3];
        float strength=0, noise=0, contrast=0;
        for (int k=0;k<3;++k) {
          float d=p[step+k]-p[k];
          float u=p[k]-p[k-2*unit],v=p[k+step]-p[k+step+2*unit];
          noise+=(k ? chroma : 1.0f)*(u*u+v*v);
          contrast+=(k ? chroma : 1.0f)*d*d;
          float left=p[step+k-side]-p[k-side];
          float right=p[step+k+side]-p[k+side];
          strength+=(k ? chroma : 1.0f)*std::min(d*d,std::min(d*left,d*right));
        }
        // Saturate early so a long pale outline can compete with dark detail.
        if (strength>0.009f && strength>0.45f*contrast && noise<0.06f*strength) {
          // Require stable colours on both sides, away from the boundary.
          // Short highlights and texture often produce a parallel gradient too.
          auto flat=[&](const float *q) {
            for (int j=-2;j<=2;++j) {
              float d=q[j*side]-q[0];
              if (d*d>0.0004f) return false;
            }
            return true;
          };
          if (!flat(p-2*unit) || !flat(p+step+2*unit) ||
              !common(p) || !common(p+step)) return;
          int a=y*8+x;
          edges.push_back({static_cast<unsigned short>(a),
                           static_cast<unsigned short>(a+(horizontal ? 3 : 24)),
                           penalty*std::min(1.0f,(strength-0.009f)*64)});
        }
      };
      for (int y=0;y<h;++y) {
        if (row+y>=2 && row+y+2<r.h)
          for (int x=0;x<5;++x) check(x,y,true);
        if (y+3<h)
          for (int x=0;x<8;++x) if (col+x>=2 && col+x+2<r.w)
            check(x,y,false);
      }
    }
    start.push_back(edges.size());
  }
  float loss(int cell,const float *a,const float *b) const {
    float sum=0;
    for (size_t j=start[cell];j<start[cell+1];++j) {
      const Edge &e=edges[j];
      if ((a[e.a]<b[e.a])==(a[e.b]<b[e.b])) sum+=e.penalty;
    }
    return sum;
  }
};

// Project onto the segment joining two colours in weighted YUV space.
// a and b are the squared distances to the endpoints, gap is their squared
// separation. The nearest endpoint is a. Retain a small grain penalty.
static inline float mixtureGain(float a,float b,float gap)
{
  float d=gap-(b-a);
  return d>0 ? (0.25f*d)*(d/gap) : 0.0f;
}

struct CellPaletteSearch {
  const Search &s;
  const int colors;
  const bool paired;
  int cells, n;
  std::vector<int> codes;
  std::vector<float> costs;
  std::vector<std::pair<double,Palette>> choices;
  typedef std::array<int,16> Slots;
  Slots initial;
  bool locked(int k) const {
    return k>=s.model.freeColors || s.cfg.paletteColors[k]>=0;
  }
  const float *pair(int a,int b) const {
    if (b>a) std::swap(a,b);
    return &costs[(a*(a+1)/2+b)*cells];
  }
  // Score one replacement against the best unaffected pair in each cell.
  double score(const Slots &p, std::vector<float> &best, int skip=-1) const {
    std::fill(best.begin(),best.end(),1e30f);
    for (int a=0;a<colors;a+=(paired ? 2 : 1)) {
      if (a==skip || p[a]<0) continue;
      for (int b=paired ? a+1 : a;b<(paired ? a+2 : colors);++b) {
        if (b==skip || p[b]<0) continue;
        const float *d=pair(p[a],p[b]);
        for (int i=0;i<cells;++i) best[i]=std::min(best[i],d[i]);
      }
    }
    return std::accumulate(best.begin(),best.end(),0.0);
  }
  void offer(const Slots &p,const Palette &base,std::vector<float> &best) {
    Palette out=base;
    for (int k=0;k<colors;++k) out[k]=static_cast<unsigned char>(codes[p[k]]);
    for (const auto &v:choices) if (out==v.second) return;
    choices.emplace_back(score(p,best),out);
  }
  CellPaletteSearch(const Search &search,const Raster &r,const Band &band,
                    const Hist &freq,const Palette &base,bool pairs,Progress &progress,
                    const CellEdges &edges)
    : s(search),colors(s.model.colors),paired(pairs)
  {
    const int quality=s.cfg.conversionQuality;
    int rows=s.model.image->cellHeight, cols=r.w/8;
    int total=cols*((band.end-band.first)/rows);
    // Bound the triangular table independently of image and character height.
    cells=std::min(total,1024+quality*512);
    initial.fill(-1);
    auto add=[&](int c) {
      auto it=std::find(codes.begin(),codes.end(),c);
      if (it!=codes.end()) return int(it-codes.begin());
      codes.push_back(c);
      return int(codes.size())-1;
    };
    bool movable=false;
    for (int k=0;k<colors;++k) {
      initial[k]=add(base[k]);
      movable|=!locked(k);
    }
    if (!movable || !cells) return;
    for (int i=0;i<s.model.candidates;++i) if (freq[i]) add(i);
    // Preserve all base entries. Rank extra candidates by pixel frequency.
    int first=*std::max_element(initial.begin(),initial.begin()+colors)+1;
    std::stable_sort(codes.begin()+first,codes.end(),
                     [&](int a,int b){return freq[a]>freq[b];});
    codes.resize(std::min(int(codes.size()),std::min(24,first+4+quality)));
    n=int(codes.size());
    if (n<2 || (!paired && n==first)) return;
    costs.resize(size_t(n)*(n+1)/2*cells);
    const bool bayer=paired && s.cfg.modernDither()==4;
    std::vector<float> d(n*8*rows), weights(bayer ? 8*rows : 0);

    for (int i=0;i<cells;++i) {
      if (!(i&7) || rows>=32) progress.at(80);
      int pos=int((2LL*i+1)*total/(2*cells));
      int x0=pos%cols*8,y0=band.first+pos/cols*rows;
      double flat=0;
      for (int j=0;j<8*rows;++j) {
        int x=x0+(j&7), y=y0+j/8;
        const float *p=&r.p[(size_t(y)*r.w+x)*3];
        float weight=edgeWeight(r,x,y);
        flat+=2.0f-weight;
        if (bayer) weights[j]=weight;
        for (int k=0;k<n;++k) {
          int c=codes[k];
          float a=p[0]-s.py[c], b=p[1]-s.pu[c], v=p[2]-s.pv[c];
          d[k*8*rows+j]=weight*(a*a+float(s.cfg.colorErrorScale)*(b*b+v*v));
        }
      }
      // Large uniform areas reveal small colour shifts particularly well.
      float importance=float(flat/(8*rows));
      importance=1.0f+2.0f*importance*importance;
      int index=i;
      for (int a=0;a<n;++a) for (int b=0;b<=a;++b) {
        const float *x=&d[a*8*rows], *y=&d[b*8*rows];
        float sum=0;
        if (bayer && a!=b) {
          float gap=float(s.errors[codes[a]*256+codes[b]]);
          for (int j=0;j<8*rows;++j) {
            float lo=std::min(x[j],y[j]), hi=std::max(x[j],y[j]);
            sum+=lo-0.94f*float(s.cfg.ditherDiffusion)*mixtureGain(lo,hi,gap*weights[j]);
          }
        } else {
          for (int j=0;j<8*rows;++j) sum+=std::min(x[j],y[j]);
        }
        // This pass assumes an unlimited font. Reserve part of the edge
        // weight for the actual encoded image, where glyph reuse is known.
        if (paired && !edges.start.empty())
          sum+=0.75f*edges.loss(y0/rows*cols+x0/8,x,y);
        costs[index]=sum*importance; index+=cells;
      }
    }
    std::vector<float> best(cells);
    if (!paired) {
      // ATTR has no fixed pairs. For each free slot test the best partner
      // among all other slots, including the immutable FIXBIAS bank.
      Slots p=initial;
      std::vector<float> tmp(cells);
      for (int pass=0;pass<1+quality/4;++pass) {
        bool changed=false;
        for (int k=0;k<s.model.freeColors;++k) if (!locked(k)) {
          progress.at(80);
          double low=score(p,best);
          score(p,best,k);
          int winner=p[k];
          for (int a=0;a<n;++a) {
            if (std::find(p.begin(),p.begin()+colors,a)!=p.begin()+colors) continue;
            tmp=best;
            for (int j=0;j<colors;++j) if (j!=k) {
              const float *v=pair(a,p[j]);
              for (int i=0;i<cells;++i) tmp[i]=std::min(tmp[i],v[i]);
            }
            double sum=std::accumulate(tmp.begin(),tmp.end(),0.0);
            if (sum<low) { low=sum; winner=a; }
          }
          changed|=p[k]!=winner; p[k]=winner;
        }
        if (!changed) break;
      }
      if (p!=initial) offer(p,base,best);
      return;
    }
    // Merge low-cost neighbouring colours in frequency-weighted YUV space.
    // These are candidate sets only. Always evaluate against the source.
    std::vector<int> active(n);
    std::iota(active.begin(),active.end(),0);
    Hist weight=freq;
    int limit=colors==8 ? 4 : 3;
    while (int(active.size())>=limit) {
      int count=int(active.size());
      if (count==n || (count<=colors && (quality>=5 || count==limit || count==colors-1))) {
        Slots p=initial;
        for (int k=0;k<colors;++k) if (!locked(k)) p[k]=-1;
        for (int pass=0;pass<2+quality/3;++pass) {
          bool changed=false;
          for (int k=0;k<colors;k+=2) {
            if (locked(k) && locked(k+1)) continue;
            progress.at(80);
            score(p,best,k);
            int x=p[k],y=p[k+1];
            double low=1e100;
            for (int a:active) for (int b:active) {
              if (locked(k) ? a!=p[k] : (!locked(k+1) && a>=b)) continue;
              if (locked(k+1) && b!=p[k+1]) continue;
              const float *v=pair(a,b);
              double sum=0;
              for (int i=0;i<cells && sum<low;++i) sum+=std::min(best[i],v[i]);
              if (sum<low) { low=sum; x=a; y=b; }
            }
            changed|=x!=p[k] || y!=p[k+1]; p[k]=x; p[k+1]=y;
          }
          if (!changed) break;
        }
        offer(p,base,best);
      }
      double low=1e100;
      int drop=-1,keep=-1;
      for (int a:active) {
        bool fixed=false;
        for (int k=0;k<colors;++k) if (locked(k) && initial[k]==a) fixed=true;
        if (fixed) continue;
        for (int b:active) if (a!=b) {
          double loss=weight[codes[a]]*s.errors[codes[a]*256+codes[b]];
          if (loss<low) { low=loss; drop=a; keep=b; }
        }
      }
      if (drop<0) break;
      weight[codes[keep]]+=weight[codes[drop]];
      active.erase(std::find(active.begin(),active.end(),drop));
    }
    std::stable_sort(choices.begin(),choices.end(),
        [](const std::pair<double,Palette> &a,const std::pair<double,Palette> &b){
          return a.first<b.first;
        });
  }
};

// Reorder unlocked palette entries jointly for each band. Score each pair
// once per cell, then try inexpensive swaps against the cached errors.
static void pairPalette(ImageData &img, std::vector<float> &costs, int stride,
                        int colors, int len, int cols, int height,
                        const std::vector<Band> &bands, const std::vector<Palette> &pal,
                        const ImageConvConfig &cfg,
                        std::vector<std::array<unsigned char,8>> &ordered)
{
  const int passes=1+cfg.conversionQuality/3;
  for (size_t b=0;b<bands.size();++b) {
    const int first=bands[b].first/height*cols, end=bands[b].end/height*cols;
    std::vector<float> table((end-first)*64);
    for (int i=first;i<end;++i) {
      const float *p=&costs[i*len*stride];
      for (int x=0;x<colors;++x)
        for (int y=0;y<x;++y) {
          float err=0;
          for (int j=0;j<len;++j) err+=std::min(p[j*stride+x],p[j*stride+y]);
          table[(i-first)*64+x*8+y]=table[(i-first)*64+y*8+x]=err;
        }
    }
    int order[8]={0,1,2,3,4,5,6,7};
    auto score=[&]() {
      double total=0;
      for (int i=first;i<end;++i) {
        const float *p=&table[(i-first)*64];
        float best=1e30f;
        for (int k=0;k<colors;k+=2) best=std::min(best,p[order[k]*8+order[k+1]]);
        total+=best;
      }
      return total;
    };
    double best=score();
    for (int pass=0;pass<passes;++pass) {
      int a=-1,d=-1;
      for (int x=0;x<colors;++x)
        for (int y=0;y<x;++y) {
          if (x/2==y/2 || cfg.paletteColors[x]>=0 || cfg.paletteColors[y]>=0) continue;
          std::swap(order[x],order[y]);
          double err=score();
          std::swap(order[x],order[y]);
          if (err<best) { best=err; a=x; d=y; }
        }
      if (a<0) break;
      std::swap(order[a],order[d]);
    }
    if (!ordered.empty())
      for (int k=0;k<colors;++k) ordered[b][k]=pal[b][order[k]];
    for (int i=first*len;i<end*len;++i) {
      float *p=&costs[i*stride], old[8];
      std::copy(p,p+colors,old);
      for (int k=0;k<colors;++k) p[k]=old[order[k]];
      for (int k=colors;k<stride;++k) if (cfg.paletteColors[k]<0) p[k]=p[k-2];
    }
    for (int y=bands[b].first;y<bands[b].end;++y) {
      for (int k=0;k<colors;++k) img.setPaletteColor(y,k,pal[b][order[k]]);
      for (int k=colors;k<stride;++k)
        if (cfg.paletteColors[k]<0) img.setPaletteColor(y,k,pal[b][order[k-2]]);
    }
  }
}

// The horizontal period divides the glyph width. Odd heights need just
// two phases on alternating character rows to avoid vertical striping.
static float characterThreshold(int x,int y,int w,int h)
{
  static const int square[16]={0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
  static const int shortRows[8]={0,4,1,5,6,2,7,3};
  static const int single[4]={0,2,1,3};
  static const int narrow[4]={0,2,3,1};
  if (w==2) return (narrow[(y&1)*2+(x&1)]+0.5f)/4;
  if (h==1) return (single[(x^(y&1))&3]+0.5f)/4;
  if (h%4) return (shortRows[(y&1)*4+(x&3)]+0.5f)/8;
  return (square[(y&3)*4+(x&3)]+0.5f)/16;
}

// Form a separate target for every legal colour group. In native 4/16
// colour modes only test partners of the nearest ink, keeping work linear.
static void characterMix(float *cost,const unsigned char *inks,int colors,
                         const Search &s,float threshold,float weight)
{
  int a=int(std::min_element(cost,cost+colors)-cost), b=a;
  float best=0, fraction=0, separation=0;
  for (int k=0;k<colors;++k) if (k!=a) {
    float gap=float(s.errors[inks[a]*256+inks[k]]);
    float gain=mixtureGain(cost[a],cost[k],gap);
    if (gain>best) {
      best=gain; b=k; separation=gap;
      fraction=0.5f*(1-(cost[k]-cost[a])/gap);
    }
  }
  // Keep the phase stable when the nearest endpoint changes halfway.
  bool reverse=s.py[inks[a]]>s.py[inks[b]] ||
               (s.py[inks[a]]==s.py[inks[b]] && inks[a]>inks[b]);
  float t=reverse ? 1-threshold : threshold;
  int target=fraction>t ? b : a;
  float base=std::max(0.0f,cost[a]-0.94f*float(s.cfg.ditherDiffusion)*best);
  float margin=std::abs(t-fraction);
  for (int k=0;k<colors;++k) {
    float penalty=0;
    if (k!=target) {
      if (k==a || k==b) penalty=separation*(0.1f+margin);
      else penalty=float(s.errors[inks[target]*256+inks[k]]);
    }
    cost[k]=weight*(base+penalty);
  }
}

static void characters(const Raster &r, Model &m, Search &s,
                       const std::vector<Band> &bands, const std::vector<Palette> &pal,
                       int bias, Progress &progress, bool reorder)
{
  ImageData &img = *m.image;
  const VideoMode v(s.cfg.conversionType);
  const int w = v.samples(), h = img.cellHeight, n = v.count;
  const int cols = img[8], cells = cols * (r.h/h), len = w*h;
  const int depth = 8/w, colors = std::min(m.colors,1 << depth);
  typedef unsigned char Byte;
  const int stride = v.ch && v.base==2 ? 6 : m.colors;
  std::vector<float> costs(size_t(cells)*len*stride);
  // Use the existing dither kernels as a secondary target. The original
  // YUV error still contributes when comparing shared glyphs and pairs.
  const bool bayer=s.cfg.modernDither()==4;
  const bool preDither=s.cfg.modernDither() && !bayer;
  int dw=preDither ? r.w : 1, dh=preDither ? r.h : 1;
  IndexedImage indices(dw,dh);
  YUVImage original(dw,dh), errors(dw,dh);
  if (preDither) {
    errors.clear();
    for (int y=0;y<r.h;++y)
      for (int x=0;x<r.w;++x) {
        const float *p=&r.p[(y*r.w+x)*3];
        original.setPixel(x,y,p[0],p[1],p[2]);
      }
  }
  size_t band = 0;
  for (int y=0; y<r.h; ++y) {
    if (!(y&15)) progress.at(80);
    while (y>=bands[band].end) ++band;
    if (s.cfg.modernDither()==5)
      ditherLine_ordered(indices,original,y,5,pal[band].data(),m.colors,s.py,
                         0,float(s.cfg.ditherDiffusion),y);
    else if (preDither)
      ditherLine(indices,original,errors,y,s.cfg.ditherType,s.cfg.ditherDiffusion,
                 s.cfg.colorErrorScale,pal[band].data(),m.colors,s.py,s.pu,s.pv);
    img.setFixBias(y,bias);
    for (int i=0; i<std::min(8,m.colors); ++i) img.setPaletteColor(y,i,pal[band][i]);
    for (int x=0; x<r.w; ++x) {
      size_t p = ((y/h*cols + x/w)*len + y%h*w + x%w)*stride;
      const float *src = &r.p[(y*r.w+x)*3];
      float weight=!bayer && s.cfg.conversionQuality>1 ? edgeWeight(r,x,y) : 1.0f;
      for (int i=0; i<stride; ++i) {
        int c = i>=m.colors ? (s.cfg.paletteColors[i]>=0 ? s.cfg.paletteColors[i] :
                                pal[band][i-2]) : pal[band][i];
        if (!x && i>=m.colors) img.setPaletteColor(y,i,c);
        double a=src[0]-s.py[c], b=src[1]-s.pu[c], d=src[2]-s.pv[c];
        double err=a*a+s.cfg.colorErrorScale*(b*b+d*d);
        if (preDither)
          err+=s.errors[c*256+pal[band][indices[y][x]]];
        costs[p+i] = weight*float(err);
      }
    }
  }
  std::vector<std::array<Byte,8>> ordered;
  if (reorder && v.pairs()) {
    if (bayer) ordered.resize(bands.size());
    pairPalette(img,costs,stride,m.colors,len,cols,h,bands,pal,s.cfg,ordered);
  }
  if (bayer) {
    for (size_t b=0;b<bands.size();++b) {
      Palette inks=pal[b];
      if (!ordered.empty()) std::copy_n(ordered[b].begin(),m.colors,inks.begin());
      for (int k=m.colors;k<stride;++k)
        inks[k]=s.cfg.paletteColors[k]<0 ? inks[k-2] : s.cfg.paletteColors[k];
      for (int y=bands[b].first;y<bands[b].end;++y) {
        if (!(y&31)) progress.at(80);
        for (int x=0;x<r.w;++x) {
          float *p=&costs[((y/h*cols+x/w)*len+y%h*w+x%w)*stride];
          int phase=v.fields ? y/2 : y;
          float threshold=s.cfg.bayerSize ? bayerThreshold(x,phase,s.cfg.bayerSize)
                                          : characterThreshold(x,phase,w,v.fields ? (h+1)/2 : h);
          threshold=0.5f+float(s.cfg.ditherDiffusion)*(threshold-0.5f);
          float weight=s.cfg.conversionQuality>1 ? edgeWeight(r,x,y) : 1.0f;
          for (int k=0;k<stride;k+=colors)
            characterMix(p+k,inks.data()+k,colors,s,threshold,weight);
        }
      }
    }
  }
  // Seed the shared dictionary from recurring shapes and strong edges across
  // the whole image. A shape may be shared by unrelated colour pairs.
  std::vector<int> order(cells);
  std::iota(order.begin(),order.end(),0);
  if (s.cfg.conversionQuality>1 && cells>n) {
    std::map<std::vector<Byte>,int> counts;
    std::vector<const int *> frequency(cells);
    std::vector<double> gain(cells);
    std::vector<Byte> shape(len),tmp(len);
    for (int i=0;i<cells;++i) {
      if (!(i&63)) progress.at(80);
      double best=1e100,flat=1e100;
      const float *cost=&costs[i*len*stride];
      for (int pair=0;pair<stride;pair+=colors) {
        double fixed[16]={},sum=0;
        for (int j=0;j<len;++j) {
          const float *p=cost+j*stride+pair;
          tmp[j]=Byte(std::min_element(p,p+colors)-p);
          for (int k=0;k<colors;++k) fixed[k]+=p[k];
          sum+=p[tmp[j]];
        }
        flat=std::min(flat,*std::min_element(fixed,fixed+colors));
        if (sum<best) { best=sum; shape=tmp; }
      }
      gain[i]=flat-best;
      frequency[i]=&++counts[shape];
    }
    for (int i=0;i<cells;++i) gain[i]=(gain[i]+0.015*len)*(*frequency[i]);
    std::stable_sort(order.begin(),order.end(),[&](int a,int b){return gain[a]>gain[b];});
  }
  std::vector<Byte> bestFont;
  double bestError = 1e100;
  // Code bits can be shared by the font address and the palette selector.
  for (int mask : {0,64,128,192}) {
    if (v.pairs() ? (v.base==2 ? mask!=64 && mask!=128 : mask!=192)
                  : mask!=(v.groups() ? 128 : 0))
      continue;
    struct Code { int code, glyph, pair; };
    std::vector<Code> codes;
    for (int c=0; c<256; ++c) {
      int g=c&(n-1), pair=((mask&64) && (c&128) ? 2 : 0) |
                          ((mask&128) && (c&64) ? 4 : 0);
      if (pair>=stride || v.reserved(g,s.cfg.characterReserve,mask)) continue;
      if (std::none_of(codes.begin(),codes.end(),[&](Code a){return a.glyph==g && a.pair==pair;}))
        codes.push_back({c,g,pair});
    }
    std::vector<Byte> font(n*len), map(cells), used(n), candidate(len);
    std::vector<float> totals(n*len*colors);
    // Keep the original order, including ties. An unchanged winning glyph
    // only has to compete with glyphs edited since the previous assignment.
    std::vector<Code> modified;
    std::vector<Byte> changedGlyph(n);
    std::vector<float> lastCost(cells);
    // Only reuse matches after the dictionary filled up. Until then,
    // trials can still write scratch bytes into unused exported glyphs.
    const int available=n-std::min(n/4,s.cfg.characterReserve);
    int allocated=0, reusableFrom=cells;
    int rounds=2+s.cfg.conversionQuality/2;
    for (int round=0; round<rounds; ++round) {
      std::fill(totals.begin(),totals.end(),0.0f);
      double error=0;
      int nextFrom=allocated==available ? 0 : cells;
      for (int pos=0; pos<cells; ++pos) {
        int i=order[pos];
        if (!(pos&7) || len>=256) progress.at(80+18*round/rounds);
        const float *cost=&costs[i*len*stride];
        float best=1e30f;
        Code choice=codes.front();
        bool reuse=pos>=reusableFrom && !changedGlyph[map[i]&(n-1)];
        if (reuse) {
          best=lastCost[i];
          int code=map[i];
          choice={code,code&(n-1),((mask&64) && (code&128) ? 2 : 0) |
                                  ((mask&128) && (code&64) ? 4 : 0)};
        }
        bool tried[8]={};
        for (Code a : (reuse ? modified : codes)) {
          float sum=0;
          if (!used[a.glyph]) {
            if (tried[a.pair]) continue;
            tried[a.pair]=true;
            for (int j=0; j<len && sum<=best; ++j) {
              const float *p=cost+j*stride+a.pair;
              candidate[j]=Byte(std::min_element(p,p+colors)-p);
              sum+=p[candidate[j]];
            }
          } else {
            const Byte *pixels=&font[a.glyph*len];
            for (int j=0; j<len && sum<=best; ++j)
              sum+=cost[j*stride+a.pair+pixels[j]];
          }
          if (sum<best || (sum==best && used[a.glyph] &&
              (!used[choice.glyph] || a.code<choice.code))) {
            best=sum; choice=a;
            if (!used[a.glyph])
              std::copy(candidate.begin(),candidate.end(),font.begin()+a.glyph*len);
          }
        }
        lastCost[i]=best;
        if (!used[choice.glyph] && ++allocated==available) nextFrom=pos+1;
        used[choice.glyph]=1;
        map[i]=Byte(choice.code);
        error+=best;
        float *t=&totals[choice.glyph*len*colors];
        for (int j=0; j<len; ++j)
          for (int k=0; k<colors; ++k) t[j*colors+k]+=cost[j*stride+choice.pair+k];
      }
      if (error<bestError) {
        bestError=error; bestFont=font; img.screen=map; img.altMask=mask;
      }
      if (round+1==rounds) break;
      bool changed=false;
      std::fill(changedGlyph.begin(),changedGlyph.end(),0);
      for (int i=0; i<n*len; ++i) {
        const float *p=&totals[i*colors];
        int k=int(std::min_element(p,p+colors)-p);
        if (p[k]<p[font[i]]) { font[i]=Byte(k); changedGlyph[i/len]=1; changed=true; }
      }
      if (!changed) break;
      reusableFrom=nextFrom;
      modified.clear();
      for (Code a : codes) if (changedGlyph[a.glyph]) modified.push_back(a);
    }
  }
  img.glyphs.assign(n*h,0);
  for (int g=0; g<n; ++g)
    for (int y=0; y<h; ++y) {
      int row = v.fields ? VideoMode::fontLine(h,y) : y;
      Byte &b=img.glyphs[row*n+g];
      for (int x=0; x<w; ++x) {
        int value=bestFont[g*len+y*w+x];
        for (int k=0; k<depth; ++k) {
          int plane=depth==4 ? ((k&1)*2+(k>>1)) : k;
          b |= Byte(((value>>k)&1) << (7-x-plane*w));
        }
      }
    }
  std::fill(m.slots.begin(),m.slots.end(),0);
  for (int i=0; i<cells; ++i) {
    int c=img.screen[i], g=c&(n-1);
    int pair=((img.altMask&64) && (c&128) ? 2 : 0) |
             ((img.altMask&128) && (c&64) ? 4 : 0);
    for (int y=0; y<h; ++y) {
      int yy=i/cols*h+y, xx=i%cols*w;
      if (v.pairs()) img.setAttributes(xx,yy,pair,pair+1);
      unsigned used=0;
      for (int x=0; x<w; ++x) {
        int value=bestFont[g*len+y*w+x];
        used|=1U<<(pair+value);
        img.setPixel(xx+x,yy,value);
      }
      if (!m.slots.empty()) m.slots[yy]|=used;
    }
  }
  img.setBorderColor(s.cfg.borderColor);
}

// Evaluate mean colour over 2x2 and 4x4 neighbourhoods in addition to
// individual samples. Keep most of the point error at strong edges.
static double bayerScore(const Raster &r,const ImageData &img,const Search &s)
{
  double sum=0;
  auto norm=[&](double y,double u,double v) {
    return y*y+s.cfg.colorErrorScale*(u*u+v*v);
  };
  for (int y=0;y<r.h;y+=4) for (int x=0;x<r.w;x+=4) {
    double sy=0,su=0,sv=0;
    for (int dy=0;dy<4 && y+dy<r.h;dy+=2) for (int dx=0;dx<4;dx+=2) {
      double ay=0,au=0,av=0;
      int lines=std::min(2,r.h-y-dy);
      for (int v=y+dy;v<y+dy+lines;++v) for (int u=x+dx;u<x+dx+2;++u) {
        const float *p=&r.p[(v*r.w+u)*3];
        int c=img.getPixelColor(u,v);
        if (s.model.tvc) c=tvcIndex(c);
        double a=p[0]-s.py[c], b=p[1]-s.pu[c], d=p[2]-s.pv[c];
        sum+=(0.15+1.5*(edgeWeight(r,u,v)-1))*norm(a,b,d);
        ay+=a; au+=b; av+=d;
      }
      sum+=0.45*norm(ay,au,av)/(2*lines);
      sy+=ay; su+=au; sv+=av;
    }
    sum+=0.4*norm(sy,su,sv)/(4*std::min(4,r.h-y));
  }
  return sum;
}

// Group the programmable inks before fitting the shared character set.
// Leave pinned slots in place, including duplicated background colours.
static void groupInks(Palette &p,int colors,int method,const Search &s,
                      const Raster &r,const Band &band,Progress &progress)
{
  const auto &cfg=s.cfg;
  int free[8],n=0;
  for (int i=0;i<colors;++i)
    if (cfg.paletteColors[i]<0) free[n++]=i;
  if (!n) return;
  if (method<2) {
    auto key=[&](int c) {
      return method ? float(std::atan2(s.pv[c],s.pu[c])) : s.py[c];
    };
    for (int i=1;i<n;i++)
      for (int j=i;j>0 && key(p[free[j]])<key(p[free[j-1]]);--j)
        std::swap(p[free[j]],p[free[j-1]]);
    return;
  }
  // Fit A to the band and B to the half of cells least well covered by A.
  // Cache nearest programmable colours so tall cells only need one pass.
  const int h=s.model.image->cellHeight,cols=r.w/4;
  const int cells=(band.end-band.first)/h*cols;
  const Palette source=p;
  std::vector<unsigned char> samples(size_t(cells)*4*h);
  int hist[8]={};
  for (int y=band.first;y<band.end;++y) {
    if (!(y&31)) progress.at(80);
    for (int x=0;x<r.w;++x) {
      auto a=&r.p[(size_t(y)*r.w+x)*3];
      double best=1e30;
      int slot=0;
      for (int k=0;k<8;++k) {
        int c=source[k];
        double dy=a[0]-s.py[c],du=a[1]-s.pu[c],dv=a[2]-s.pv[c];
        double e=dy*dy+cfg.colorErrorScale*(du*du+dv*dv);
        if (e<best) { best=e; slot=k; }
      }
      ++hist[slot];
      int cell=(y-band.first)/h*cols+x/4;
      samples[cell*4*h+(y-band.first)%h*4+x%4]=slot;
    }
  }
  double loss[8];
  for (int group=0;group<=4;group+=4) {
    std::fill(loss,loss+8,1e30);
    auto include=[&](int c) {
      for (int j=0;j<8;++j)
        loss[j]=std::min(loss[j],s.errors[source[j]*256+c]);
    };
    for (int k=group;k<group+4;++k)
      if (cfg.paletteColors[k]>=0) include(p[k]);
    for (int k=group;k<group+4;++k) {
      if (cfg.paletteColors[k]>=0) continue;
      double best=1e100;
      int ink=p[k];
      for (int i=0;i<8;++i) {
        double sum=0;
        for (int j=0;j<8;++j)
          sum+=hist[j]*std::min(loss[j],s.errors[source[j]*256+source[i]]);
        if (sum<best) { best=sum; ink=source[i]; }
      }
      p[k]=static_cast<unsigned char>(ink);
      include(ink);
    }
    if (group) break;
    std::vector<std::pair<double,int>> ranked(cells);
    for (int i=0;i<cells;++i) {
      double sum=0;
      for (int j=0;j<4*h;++j) sum+=loss[samples[i*4*h+j]];
      ranked[i]={-sum,i};
    }
    if (cells<2) break;
    int half=(cells+1)/2;
    std::nth_element(ranked.begin(),ranked.begin()+half,ranked.end());
    std::fill(hist,hist+8,0);
    for (int i=0;i<half;++i)
      for (int j=0;j<4*h;++j) ++hist[samples[ranked[i].second*4*h+j]];
  }
}

static void adaptCells(const Raster &r,Model &m,Search &s,const std::vector<Hist> &rows,
                       const std::vector<Band> &bands,std::vector<Palette> &pal,
                       int bias,Progress &progress)
{
  const VideoMode v(s.cfg.conversionType);
  const int quality=s.cfg.conversionQuality;
  // Do not touch direct TVC 16-colour pixels or ordinary bitmap modes.
  bool pairs=v.pairs();
  CellEdges edges(r,m.image->cellHeight,s,rows,pairs && quality>1,progress);
  int trials=quality==1 ? 0 : (pairs ? 1+(quality-2)/3 : 1);
  std::vector<std::vector<Palette>> variants;
  if (trials && (pairs || m.attribute || (v.block && m.mode==8))) {
    for (size_t b=0;b<bands.size();++b) {
      progress.at(80);
      Hist histogram=range(rows,bands[b].first,bands[b].end);
      CellPaletteSearch search(s,r,bands[b],histogram,pal[b],pairs,progress,edges);
      if (search.choices.empty()) continue;
      if (!pairs) {
        pal[b]=search.choices.front().second;
        continue;
      }
      int count=std::min(trials,int(search.choices.size()));
      while (int(variants.size())<count)
        variants.push_back(variants.empty() ? pal : variants.front());
      for (size_t i=0;i<variants.size();++i)
        variants[i][b]=search.choices[i<size_t(count) ? i : 0].second;
    }
  }
  if (!v.ch) return;
  // Give shared glyphs a consistent foreground polarity across ALTIND
  // pairs and bands. Keep the original candidate for the raster comparison.
  if (quality>=5 && !variants.empty()) {
    auto aligned=variants.front();
    bool changed=false;
    for (auto &p:aligned) {
      for (int k=0;k<m.colors;k+=2) {
        if (s.cfg.paletteColors[k]>=0 || s.cfg.paletteColors[k+1]>=0) continue;
        if (s.py[p[k]]>s.py[p[k+1]]) {
          std::swap(p[k],p[k+1]);
          changed=true;
        }
      }
    }
    if (changed && std::none_of(variants.begin(),variants.end(),[&](const std::vector<Palette> &a){
          for (size_t j=0;j<a.size();j++)
            if (!std::equal(a[j].begin(),a[j].begin()+m.colors,aligned[j].begin())) return false;
          return true;
        }))
      variants.push_back(std::move(aligned));
  }
  if (v.groups() || (pairs && v.base==2 && quality>=7)) {
    int methods=v.groups() ? (quality>=5 ? 3 : quality>=3 ? 2 : 1) : 2;
    for (int method=0;method<methods;++method) {
      auto candidate=pal;
      for (size_t b=0;b<bands.size();++b)
        groupInks(candidate[b],m.colors,method,s,r,bands[b],progress);
      if (candidate!=pal && std::find(variants.begin(),variants.end(),candidate)==variants.end())
        variants.push_back(std::move(candidate));
    }
  }
  if (variants.empty()) {
    characters(r,m,s,bands,pal,bias,progress,true);
    return;
  }
  // Score the actual encoded raster, including the character budget. Dither
  // targets are palette dependent and cannot be compared between trials.
  double best=1e100;
  ImageData &img=*m.image;
  std::vector<unsigned char> winner, font, screen;
  std::vector<unsigned short> winningSlots;
  int mask=0;
  const ImageConvConfig &cfg=s.cfg;
  for (size_t i=0;i<=variants.size();++i) {
    characters(r,m,s,bands,i ? variants[i-1] : pal,bias,progress,!i);
    double sum=0;
    if (cfg.modernDither()==4) sum=bayerScore(r,img,s);
    else for (int y=0;y<r.h;++y) for (int x=0;x<r.w;++x) {
      int c=m.image->getPixelColor(x,y);
      const float *p=&r.p[(size_t(y)*r.w+x)*3];
      double a=p[0]-s.py[c],b=p[1]-s.pu[c],d=p[2]-s.pv[c];
      float weight=edgeWeight(r,x,y);
      sum+=(weight+0.75*(2-weight))*(a*a+cfg.colorErrorScale*(b*b+d*d));
    }
    // Evaluate the same transitions after the shared font has been fitted.
    // Compare displayed colours since two palette slots can be identical.
    int cols=r.w/8;
    for (size_t cell=0;cell+1<edges.start.size();++cell) {
      if (edges.start[cell]==edges.start[cell+1]) continue;
      int x=int(cell%cols)*8, y=int(cell/cols)*img.cellHeight;
      for (size_t j=edges.start[cell];j<edges.start[cell+1];++j) {
        const auto &e=edges.edges[j];
        if (img.getPixelColor(x+e.a%8,y+e.a/8)==img.getPixelColor(x+e.b%8,y+e.b/8))
          sum+=e.penalty;
      }
    }
    if (sum<best) {
      best=sum;
      winner.assign(&img[0],&img[0]+img.size());
      winningSlots=m.slots;
      font.swap(img.glyphs);
      screen.swap(img.screen);
      mask=img.altMask;
    }
  }
  std::copy(winner.begin(),winner.end(),&img[0]);
  img.glyphs.swap(font);
  img.screen.swap(screen);
  img.altMask=mask;
  m.slots.swap(winningSlots);
}
