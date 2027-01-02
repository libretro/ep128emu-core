// SPDX-License-Identifier: GPL-2.0-or-later
// F2: refine the fitted one-bit font without changing its size or ALTIND.
// Use the same rounded, displayable samples as the interactive comparison.
static void refineCharacterPairs(const Raster &r, ImageData &im,
    const ImageConvConfig &cfg, const VideoMode &v,
    const std::vector<std::array<unsigned char,16>> &pal,
    const std::vector<unsigned char> &codes, const int *group, Progress &progress)
{
  using Byte=unsigned char;
  using Triple=std::array<double,3>;
  const int W=r.w,H=r.h,h=im.cellHeight,N=v.count,C=W/8,L=8*h;
  const int M=int(im.screen.size()),step=v.fields?2:1;
  auto &map=im.screen;
  auto &font=im.glyphs;
  std::vector<int> pairs,rows(h),band(M);
  std::vector<std::vector<int>> legal;
  int bank[256]={};
  for(int k:codes){
    auto it=std::find(pairs.begin(),pairs.end(),group[k]);
    int b=int(it-pairs.begin());
    if(it==pairs.end()){pairs.push_back(group[k]);legal.emplace_back();}
    legal[b].push_back(k);
    bank[k]=b;
  }
  const int P=int(pairs.size());
  for(int j=0;j<h;j++)rows[j]=(v.fields?VideoMode::fontLine(h,j):j)*N;
  auto pixel=[&](int k,int j){return (font[rows[j/8]+k%N]>>(7-j%8))&1;};
  auto pos=[&](int i,int j){return (i/C*h+j/8)*W+i%C*8+j%8;};
  // Keep contiguous rows with identical palette entries together.
  for(int i=1;i<M;i++){
    int y=i/C*h;
    band[i]=band[i-1]+((i%C==0 && !std::equal(pal[y].begin(),pal[y].begin()+8,
                                               pal[y-h].begin()))?P:0);
  }
  std::vector<Byte> flip(band.back()+P,0);
  auto yuv=[](const Triple &p)->Triple {
    double y=.299*p[0]+.587*p[1]+.114*p[2];
    return {{y,.492*(p[2]-y),.877*(p[0]-y)}};
  };
  auto dist=[&](const Triple &a,const Triple &b){
    double y=a[0]-b[0],u=a[1]-b[1],v=a[2]-b[2];
    return y*y+cfg.colorErrorScale*(u*u+v*v);
  };
  Triple rgb[256],inks[256];
  for(int i=0;i<256;i++){
    int a,b,c;
    convertEPColorToRGB(i,a,b,c);
    rgb[i]={{double((a*255+3)/7),double((b*255+3)/7),double(c*85)}};
    inks[i]=yuv(rgb[i]);
  }
  const size_t stride=size_t(W)*H;
  std::vector<double> delta(P*stride),zero(P*M),ideal(P*M);
  auto offset=[&](int i,int b){return b*stride+size_t(i)*L;};
  {
    std::vector<std::array<Byte,3>> src(stride);
    std::vector<Byte> base(stride);
    auto channel=[](float x){return Byte(std::max(0.f,std::min(255.f,x*255.f+.5f)));};
    for(int p=0;p<W*H;p++){
      float y=r.p[3*p],u=r.p[3*p+1],v=r.p[3*p+2];
      src[p]={{channel(y+1.14f*v),channel(y-.395f*u-.581f*v),channel(y+2.033f*u)}};
      int k=map[p/W/h*C+p%W/8];
      base[p]=pal[p/W][group[k]+pixel(k,p/W%h*8+p%8)];
    }
    const double strength=cfg.modernDither()?0.59*cfg.ditherDiffusion:0.42;
    for(int i=0;i<M;i++){
      if(!(i&63))progress.at(99);
      for(int j=0;j<L;j++){
        int p=pos(i,j),x=p%W,y=p/W;
        Triple target=yuv({{double(src[p][0]),double(src[p][1]),double(src[p][2])}});
        const Triple &old=inks[base[p]];
        // Protect exact fills. Preserve dither on shallow gradients by
        // measuring the local mean residual separately in each field.
        double keep=dist(target,old)<5?1000:.025;
        int edge=0;
        for(int q:{x?p-1:p,x+1<W?p+1:p,y?p-W:p,y+1<H?p+W:p})
          for(int k=0;k<3;k++)edge=std::max(edge,std::abs(src[q][k]-src[p][k]));
        Triple mean={};
        for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){
          int yy=y+dy*step,xx=x+dx;
          int t=(yy<0||yy>=H?y:yy)*W+(xx<0||xx>=W?x:xx);
          for(int k=0;k<3;k++)
            mean[k]+=(src[t][k]-rgb[base[t]][k])*(dx?1:2)*(dy?1:2)/16;
        }
        Triple blur=yuv(mean);
        for(int k=0;k<3;k++)target[k]+=strength/(1+edge/340.)*(old[k]-target[k]+blur[k]);
        for(int b=0;b<P;b++){
          auto error=[&](int k){
            const auto &a=inks[pal[y][pairs[b]+k]];
            return dist(a,target)+keep*dist(a,old);
          };
          double a=error(0),d=error(1);
          zero[b*M+i]+=a;
          ideal[b*M+i]+=std::min(a,d);
          delta[offset(i,b)+j]=d-a;
        }
      }
    }
  }

  // Two nibble lookups per glyph row, reused by every compatible code.
  std::vector<std::array<double,32>> lut(h);
  std::vector<double> best(M),other(M);
  std::vector<int> next(M);
  auto evaluate=[&](int i,int b,bool invert,int &winner,double &value,
                    int &runner,double &second){
    const double *d=&delta[offset(i,b)];
    int mask=invert?255:0;
    for(int j=0;j<h;j++,d+=8){
      auto &a=lut[j];
      for(int bit=0;bit<4;bit++)for(int x=0;x<(1<<bit);x++){
        a[x+(1<<bit)]=a[x]+d[7-bit];
        a[x+16+(1<<bit)]=a[x+16]+d[3-bit];
      }
    }
    for(int k:legal[b]){
      double e=zero[b*M+i];
      for(int j=0;j<h;j++){
        int bits=font[rows[j]+k%N]^mask;
        e+=lut[j][bits&15]+lut[j][16+(bits>>4)];
      }
      if(e<value-1.e-5){
        if(winner%N!=k%N){second=value;runner=winner;}
        value=e;winner=k;
      }else if(k%N!=winner%N && e<second){second=e;runner=k;}
    }
  };
  auto match=[&](){
    for(int i=0;i<M;i++){
      if(!(i&63))progress.at(99);
      int k=map[i],b=bank[k],f=flip[band[i]+b];
      double value=zero[b*M+i];
      for(int j=0;j<L;j++)if(pixel(k,j)^f)value+=delta[offset(i,b)+j];
      other[i]=1.e100;
      for(int t=0;t<P;t++)evaluate(i,t,flip[band[i]+t],k,value,next[i],other[i]);
      map[i]=Byte(k);best[i]=value;
    }
  };
  match();
  std::vector<std::vector<int>> users(flip.size()),uses(N);
  std::vector<double> acc(L),loss(N);
  std::vector<int> replacement(M);
  struct Candidate {int cell,pair;double gain;};
  std::vector<Candidate> candidates;
  for(int round=0;round<=cfg.conversionQuality/2;round++){
    // Reverse a pair only when its users together benefit. A fixed ink
    // also locks its repeated copy in a two-pair ALTIND palette.
    for(auto &u:users)u.clear();
    for(int i=0;i<M;i++)users[band[i]+bank[map[i]]].push_back(i);
    bool changed=false;
    for(size_t q=0;q<users.size();q++){
      int b=int(q%P),g=pairs[b];
      auto fixed=[&](int n){
        return cfg.paletteColors[n]>=0 ||
               (v.base==2 && n>=4 && cfg.paletteColors[n-2]>=0);
      };
      if(users[q].empty() || fixed(g) || fixed(g+1))continue;
      double gain=0;
      for(int i:users[q]){
        if(!(i&63))progress.at(99);
        double value=1.e100,second=1.e100;
        int k=-1,runner=-1;
        evaluate(i,b,!flip[q],k,value,runner,second);
        replacement[i]=k;
        gain+=best[i]-value;
      }
      if(gain>1.e-4){
        flip[q]^=1;changed=true;
        for(int i:users[q])map[i]=Byte(replacement[i]);
      }
    }
    if(changed)match();
    auto collect=[&](){
      for(auto &u:uses)u.clear();
      for(int i=0;i<M;i++)uses[map[i]%N].push_back(i);
    };
    collect();
    changed=false;
    for(int g=0;g<N;g++)if(!uses[g].empty()){
      std::fill(acc.begin(),acc.end(),0.);
      for(int i:uses[g]){
        int b=bank[map[i]];
        const double *d=&delta[offset(i,b)];
        double sign=flip[band[i]+b]?-1.:1.;
        for(int j=0;j<L;j++)acc[j]+=sign*d[j];
      }
      for(int j=0;j<L;j++)if(std::abs(acc[j])>1.e-5 && pixel(g,j)!=(acc[j]<0)){
        font[rows[j/8]+g]^=Byte(128>>(j%8));changed=true;
      }
    }
    if(changed){match();collect();}
    // A replacement may not itself be evicted during the same round.
    // Charge all of a glyph's users before allocating it to a new shape.
    std::fill(loss.begin(),loss.end(),0.);
    candidates.clear();
    for(int i=0;i<M;i++){
      loss[map[i]%N]+=other[i]-best[i];
      for(int b=0;b<P;b++){
        double gain=best[i]-ideal[b*M+i];
        if(gain>1.e-3)candidates.push_back({i,b,gain});
      }
    }
    std::stable_sort(candidates.begin(),candidates.end(),
      [](const Candidate &a,const Candidate &b){return a.gain>b.gain;});
    std::vector<Byte> frozen(N),assigned(M);
    bool moved=false;
    for(const auto &candidate:candidates){
      int i=candidate.cell,b=candidate.pair;
      if(assigned[i])continue;
      int pick=-1;
      double price=candidate.gain;
      for(int k:legal[b]){
        int g=k%N;
        if(frozen[g] || g==map[i]%N || loss[g]>=price)continue;
        if(std::any_of(uses[g].begin(),uses[g].end(),[&](int t){
          return assigned[t] || frozen[next[t]%N];
        }))continue;
        pick=k;price=loss[g];
        if(!price)break;
      }
      if(pick<0)continue;
      int g=pick%N;
      for(int t:uses[g]){
        map[t]=Byte(next[t]);assigned[t]=1;frozen[map[t]%N]=1;
      }
      frozen[g]=frozen[map[i]%N]=assigned[i]=1;
      map[i]=Byte(pick);
      for(int j=0;j<L;j++){
        int bit=int(delta[offset(i,b)+j]<0)^flip[band[i]+b];
        if(pixel(g,j)!=bit)font[rows[j/8]+g]^=Byte(128>>(j%8));
      }
      moved=true;
    }
    if(moved)match();
    else if(round>0)break;
  }
  for(int y=0;y<H;y++)for(int b=0;b<P;b++)if(flip[band[y/h*C]+b]){
    int g=pairs[b];
    im.setPaletteColor(y,g,pal[y][g+1]);
    im.setPaletteColor(y,g+1,pal[y][g]);
  }
  for(int i=0;i<M;i++){
    int k=map[i];
    for(int j=0;j<L;j++){
      int p=pos(i,j);
      if(!(j%8))im.setAttributes(p%W,p/W,group[k],group[k]+1);
      im.setPixel(p%W,p/W,pixel(k,j));
    }
  }
}

// The two four-ink groups may share a physical dictionary (CH64).
// Work on local slots only: the caller has already excluded reserved glyphs.
static void reuseFourInkShapes(
    ImageData &im,const ImageConvConfig &cfg,const std::vector<Band> &bands,
    const std::vector<int> &cells,const std::vector<int> &group,int cols,
    int limit,std::vector<int> &slot,std::vector<unsigned char> &font,
    std::vector<unsigned char> &ideal,std::vector<float> &costs,
    const std::vector<std::array<unsigned char,16>> &pal,Progress &progress)
{
  using Byte=unsigned char;
  using Shape=std::vector<Byte>;
  using Perm=std::array<int,4>;
  const int h=im.cellHeight,L=4*h,M=int(cells.size());
  if(M<2 || int(font.size())<limit*L)return; // All ideal shapes already fit.
  auto shape=[&](int g){return Shape(font.begin()+g*L,font.begin()+(g+1)*L);};
  std::map<Shape,int> dictionary;
  std::vector<int> uses(limit);
  for(int &g:slot){
    if(!uses[g])g=dictionary.emplace(shape(g),g).first->second;
    ++uses[g];
  }
  // An ink permutation must be common to the entire requested band.
  // Never split a band or change an explicitly pinned ink.
  int first=0;
  for(const Band &band:bands){
    progress.at(99);
    int end=first;
    while(end<M && cells[end]/cols<band.end/h)++end;
    for(int base:{0,4}){
      std::vector<int> local(limit),unique;
      for(int q=first;q<end;q++)if(group[cells[q]]==base){
        if(!local[slot[q]]++)unique.push_back(slot[q]);
      }
      int alone=0;
      for(int g:unique)alone+=local[g]==uses[g];
      if(!alone || int(unique.size())==int(dictionary.size()))continue;
      Perm perm={{0,1,2,3}},best=perm;
      int minimum=alone;
      Shape key(L);
      while(std::next_permutation(perm.begin(),perm.end())){
        bool pinned=false;
        for(int k=0;k<4;k++)
          if(perm[k]!=k && cfg.paletteColors[base+k]>=0)pinned=true;
        if(pinned)continue;
        int need=0;
        for(int g:unique){
          for(int j=0;j<L;j++)key[j]=Byte(perm[font[g*L+j]]);
          auto it=dictionary.find(key);
          if(it==dictionary.end() || uses[it->second]==local[it->second])++need;
          if(need>=minimum)break;
        }
        if(need<minimum){minimum=need;best=perm;if(!need)break;}
      }
      if(minimum>=alone)continue;
      // Snapshot every transformed shape before recycling its old slot.
      std::vector<Shape> moved(limit);
      for(int g:unique){
        moved[g]=shape(g);
        for(auto &k:moved[g])k=Byte(best[k]);
        uses[g]-=local[g];
        if(!uses[g])dictionary.erase(shape(g));
      }
      std::vector<int> remap(limit);
      for(int g:unique){
        auto it=dictionary.find(moved[g]);
        int dest;
        if(it!=dictionary.end())dest=it->second;
        else{
          dest=int(std::find(uses.begin(),uses.end(),0)-uses.begin());
          std::copy(moved[g].begin(),moved[g].end(),font.begin()+dest*L);
          dictionary.emplace(std::move(moved[g]),dest);
        }
        uses[dest]+=local[g];remap[g]=dest;
      }
      for(int y=band.first;y<band.end;y++)
        for(int k=0;k<4;k++)im.setPaletteColor(y,base+best[k],pal[y][base+k]);
      for(int q=first;q<end;q++){
        int i=cells[q];
        if(group[i]!=base)continue;
        slot[q]=remap[slot[q]];
        for(int j=i*L;j<(i+1)*L;j++){
          ideal[j]=Byte(best[ideal[j]]);
          float old[4];
          std::copy_n(&costs[j*4],4,old);
          for(int k=0;k<4;k++)costs[j*4+best[k]]=old[k];
        }
      }
    }
    first=end;
  }
  // Rank by aggregate improvement across all users, then re-evaluate
  // after each change. Keep flat areas flat and never evict a live glyph.
  auto loss=[&](int q,const Byte *bits,float stop){
    const float *c=&costs[cells[q]*L*4];
    float sum=0;
    for(int j=0;j<L && sum<stop;j++)sum+=c[4*j+bits[j]];
    return sum;
  };
  for(int pass=0;pass<cfg.conversionQuality;pass++){
    int dest=int(std::find(uses.begin(),uses.end(),0)-uses.begin());
    if(dest==limit)break;
    progress.at(99);
    std::vector<float> error(M);
    std::vector<int> hot;
    for(int q=0;q<M;q++){
      const Byte *bits=&font[slot[q]*L];
      if(std::all_of(bits+1,bits+L,[&](Byte k){return k==bits[0];}))continue;
      error[q]=loss(q,bits,1.e30f);
      if(error[q]>1.e-5f)hot.push_back(q);
    }
    int take=std::min(int(hot.size()),4*cfg.conversionQuality);
    std::partial_sort(hot.begin(),hot.begin()+take,hot.end(),[&](int a,int b){
      return error[a]!=error[b]?error[a]>error[b]:a<b;
    });
    float gain=0;
    const Byte *winner=nullptr;
    for(int n=0;n<take;n++){
      progress.at(99);
      const Byte *bits=&ideal[cells[hot[n]]*L];
      if(std::all_of(bits+1,bits+L,[&](Byte k){return k==bits[0];}))continue;
      float sum=0;int hits=0;
      for(int q:hot){
        float delta=error[q]-loss(q,bits,error[q]);
        if(delta>1.e-5f){sum+=delta;++hits;}
      }
      if(hits>=2 && sum>gain){gain=sum;winner=bits;}
    }
    if(!winner)break;
    std::copy_n(winner,L,&font[dest*L]);
    for(int q:hot)if(error[q]-loss(q,winner,error[q])>1.e-5f){
      --uses[slot[q]];slot[q]=dest;++uses[dest];
    }
  }
}

// First CH pass. Keep the winning palette, ALTIND layout and band plan.
// Only the error reducible by a different glyph should consume a font slot.
static void fitCharacterBanks(const Raster &r,Model &m,Search &s,int bias,
                              const std::vector<Band> &bands,Progress &progress)
{
  using B=unsigned char;
  auto &im=*m.image;
  const auto &cfg=s.cfg;
  VideoMode v(cfg.conversionType);
  const int w=v.samples(),h=im.cellHeight,W=r.w,H=r.h,N=v.count,cols=W/w;
  // A uniform Bayer field needs no dictionary search. The initial pair
  // solver fits the perceived mixture, whereas nearest-ink error alone
  // may prefer a tinted solid over the correct two-ink shade.
  if(v.samples()==8 && cfg.modernDither()==4 && r.p.size()>=3 &&
     std::equal(r.p.begin()+3,r.p.end(),r.p.begin()))return;
  const float chroma=float(cfg.colorErrorScale);
  auto sq=[&](float a,float b,float c){return a*a+chroma*(b*b+c*c);};
  std::vector<std::array<B,16>> pal(H);
  for(int y=0;y<H;y++){
    int row=v.fields?y/2:y;
    size_t off=im.getPaletteDataOffset((v.fields && (y&1) && (im[5]&4))?1:0);
    if(im[4])off+=size_t(row/im[4])*im.paletteSize();
    for(int k=0;k<16;k++)pal[y][k]=k>=8 ? bias*8+(k&7) : k<im.paletteSize()?im[off+k]:0;
  }
  std::vector<B> codes;
  int groups[256];
  for(int c=0;c<256;c++){
    int pair=((im.altMask&64)&&(c&128)?2:0)|((im.altMask&128)&&(c&64)?4:0);
    groups[c]=pair;
    bool dup=false;
    for(int j=c-N;j>=0;j-=N)if(groups[j]==pair)dup=true;
    if(!dup && !v.reserved(c%N,cfg.characterReserve,im.altMask))codes.push_back(B(c));
  }
  const int len=w*h,cells=cols*(H/h),depth=8/w;
  const int K=std::min(1<<depth,m.colors);
  const int rounds=2+cfg.conversionQuality/2;
  const int dt=cfg.modernDither(),step=v.fields?2:1;
  const float strength=float(cfg.ditherDiffusion);
  auto err=[&](const float *p,int ink){
    return sq(p[0]-s.py[ink],p[1]-s.pu[ink],p[2]-s.pv[ink]);
  };
  auto pos=[&](int i,int j){return (i/cols*h+j/w)*W+i%cols*w+j%w;};
  // ALTIND selects ink offsets. Two offsets can address the same physical
  // dictionary on CH64/128. Share those slots, never borrow another bank.
  std::map<int,std::vector<int>> slots;
  for(int c:codes)slots[groups[c]].push_back(c%N);
  std::map<std::vector<int>,std::vector<int>> banks;
  std::vector<int> offset(cells);
  for(int i=0;i<cells;i++){
    if(!(i&63))progress.at(98);
    float best=1e30f;
    for(const auto &item:slots){
      float sum=0;
      for(int j=0;j<len && sum<best;j++){
        int p=pos(i,j);
        const auto &inks=pal[p/W];
        float low=1e30f;
        for(int k=0;k<K;k++)low=std::min(low,err(&r.p[3*p],inks[item.first+k]));
        sum+=low;
      }
      if(sum<best){best=sum;offset[i]=item.first;}
    }
    banks[slots.at(offset[i])].push_back(i);
  }
  std::vector<float> costs(size_t(W)*H*K);
  std::vector<B> ideal(W*H);
  using Vec=std::array<float,3>;
  std::vector<Vec> diffusion(dt>=1 && dt<=3 ? W*H:0,Vec{});
  std::vector<B> protect(cells,1);
  const bool refine=v.base==3 && cfg.conversionQuality>=3;
  std::vector<Vec> targets(refine?W*H:0);
  unsigned seed=7919;
  auto rnd=[](unsigned &a){
    unsigned t=(a+=0x6d2b79f5U);
    t=(t^(t>>15))*(t|1U);
    t^=t+(t^(t>>7))*(t|61U);
    return double(t^(t>>14))/4294967296.0;
  };
  unsigned noise=13;
  for(int y=0;y<H;y++){
    if(!(y&15))progress.at(98);
    int phase=y/step,dir=(phase&1)&&dt>=1&&dt<=3?-1:1;
    for(int xx=0;xx<W;xx++){
      int x=dir<0?W-1-xx:xx,p=y*W+x,i=y/h*cols+x/w,j=y%h*w+x%w;
      const B *inks=pal[y].data()+offset[i];
      Vec target={r.p[3*p],r.p[3*p+1],r.p[3*p+2]};
      // Dither only the residual. An exactly representable sample is an
      // error barrier in any colour, independently of position or background.
      float nearest=1e30f;
      for(int k=0;k<K;k++)nearest=std::min(nearest,err(target.data(),inks[k]));
      const float tolerance=2.25f/(255.f*255.f);
      bool solid=nearest<=tolerance;
      if(!solid)protect[i]=0;
      if(dt==4 || dt==5){
        float t=dt==5?float(rnd(noise)):cfg.bayerSize?
          bayerThreshold(x,phase,cfg.bayerSize):characterThreshold(x,phase,w,(h+step-1)/step);
        // Fade the perturbation close to a real ink. Cap the offset by
        // the residual instead of adding constant noise on flat colours.
        float amplitude=std::min(110.f/255.f,2.f*std::sqrt(nearest));
        if(!solid && strength>0){
          float add=(t-.5f)*strength*amplitude;
          auto clip=[](float f){return std::max(0.f,std::min(1.f,f));};
          float Y=target[0]+add,u=target[1],v0=target[2];
          float R=clip(Y+1.14f*v0),G=clip(Y-.395f*u-.581f*v0),B0=clip(Y+2.033f*u);
          Y=.299f*R+.587f*G+.114f*B0;target={Y,.492f*(B0-Y),.877f*(R-Y)};
        }
      }else if(dt && !solid){
        Vec drive=target;
        for(int a=0;a<3;a++){
          drive[a]+=diffusion[p][a];
          target[a]+=strength*diffusion[p][a];
        }
        int ink=inks[0];
        for(int k=1;k<K;k++)if(err(drive.data(),inks[k])<err(drive.data(),ink))ink=inks[k];
        // Project onto a realizable mixture. With a fixed pair, components
        // perpendicular to its colour axis can never be paid back and would
        // accumulate across scanlines at full diffusion strength.
        Vec delta={drive[0]-s.py[ink],drive[1]-s.pu[ink],drive[2]-s.pv[ink]};
        Vec e={};
        float gain=0;
        for(int k=0;k<K;k++){
          int b=inks[k];
          if(b==ink)continue;
          float y0=s.py[b]-s.py[ink],u0=s.pu[b]-s.pu[ink],v1=s.pv[b]-s.pv[ink];
          float dot=y0*delta[0]+chroma*(u0*delta[1]+v1*delta[2]);
          float norm=sq(y0,u0,v1);
          if(dot<=0 || norm<=1e-12f)continue;
          float part=std::min(.5f,dot/norm);
          float improvement=part*(2*dot-part*norm);
          if(improvement>gain){gain=improvement;e={part*y0,part*u0,part*v1};}
        }
        auto send=[&](int dx,int dy,float scale){
          int nx=x+dir*dx,ny=y+dy*step;
          if(nx<0||nx>=W||ny>=H)return;
          for(int a=0;a<3;a++)diffusion[ny*W+nx][a]+=scale*strength*e[a];
        };
        if(dt==1){
          send(1,0,7.f/16);send(-1,1,3.f/16);send(0,1,5.f/16);send(1,1,1.f/16);
        }else{
          static const int weights[2][15]={
            {0,0,0,8,4,2,4,8,4,2,1,2,4,2,1},
            {0,0,0,7,5,3,5,7,5,3,1,3,5,3,1}};
          for(int z=3;z<15;z++)send(z%5-2,z/5,weights[dt-2][z]/(dt==2?42.f:48.f));
        }
      }
      if(refine)targets[p]=target;
      float *dst=&costs[size_t(i*len+j)*K];
      for(int k=0;k<K;k++)dst[k]=err(target.data(),inks[k]);
      int slot=int(std::min_element(dst,dst+K)-dst);
      ideal[i*len+j]=B(slot);

      // Only reducible error can be improved by spending a glyph here.
      float floor=dst[slot];
      for(int k=0;k<K;k++)dst[k]-=floor;
    }
  }
  for(int i=0;i<cells;i++)if(protect[i]){
    const B *b=&ideal[i*len];
    protect[i]=std::all_of(b+1,b+len,[&](B k){return k==b[0];});
  }
  std::fill(im.glyphs.begin(),im.glyphs.end(),0);

  for(const auto &bank:banks){
    const auto &ids=bank.first,&bl=bank.second;
    const int limit=int(ids.size()),count=int(bl.size());
    std::vector<int> assign(count);
    std::vector<B> font;
    std::map<std::vector<B>,int> uniq;
    for(int q=0;q<count;q++){
      const B *b=&ideal[bl[q]*len];
      auto a=uniq.emplace(std::vector<B>(b,b+len),int(uniq.size()));
      if(a.second)font.insert(font.end(),b,b+len);
      assign[q]=a.first->second;
      if(int(uniq.size())>limit)break;
    }
    if(int(uniq.size())>limit){
      font.resize(limit*len);
      std::vector<float> D(count,1e30f);
      auto dist=[&](int q,int g,float cutoff){
        const float *c=&costs[size_t(bl[q])*len*K];
        const B *glyph=&font[g*len];
        float sum=0;
        for(int j=0;j<len && sum<cutoff;j++)sum+=c[j*K+glyph[j]];
        return sum;
      };
      auto seedGlyph=[&](int g,int q){
        std::copy_n(&ideal[bl[q]*len],len,&font[g*len]);
      };
      // Reserve flat fills once per required slot. An exact fill must not
      // acquire speckles when other clusters move their centroids.
      std::vector<int> pinned;
      int seen=0;
      for(int q=0;q<count;q++)if(protect[bl[q]]){
        int bit=1<<ideal[bl[q]*len];
        if(!(seen&bit)){seen|=bit;pinned.push_back(q);}
      }
      for(int g=0;g<limit;g++){
        if(!(g&7))progress.at(99);
        double total=0;
        for(float d:D)total+=d;
        double pick=rnd(seed)*total;
        int q=0;
        while(q<count-1 && (pick-=D[q])>0)q++;
        seedGlyph(g,g<int(pinned.size())?pinned[g]:q);
        for(int b=0;b<count;b++){
          float d=dist(b,g,D[b]);
          if(d<D[b]){D[b]=d;assign[b]=g;}
        }
      }
      std::vector<float> acc(size_t(limit)*len*K);
      std::vector<int> used(limit);
      for(int it=0;it<rounds;it++){
        std::fill(acc.begin(),acc.end(),0.f);
        std::fill(used.begin(),used.end(),0);
        for(int q=0;q<count;q++){
          int g=assign[q];used[g]++;
          float *a=&acc[size_t(g)*len*K];
          const float *b=&costs[size_t(bl[q])*len*K];
          for(int j=0;j<len*K;j++)a[j]+=b[j];
        }
        auto before=font;
        for(int g=0;g<limit;g++){
          if(g<int(pinned.size()))continue;
          if(!used[g]){
            int b=int(std::max_element(D.begin(),D.end())-D.begin());
            seedGlyph(g,b);D[b]=0;continue;
          }
          for(int j=0;j<len;j++){
            const float *a=&acc[size_t(g*len+j)*K];
            font[g*len+j]=B(std::min_element(a,a+K)-a);
          }
        }

        if(before==font)break;
        for(int q=0;q<count;q++){
          if(!(q&63))progress.at(99);
          D[q]=1e30f;
          for(int g=0;g<limit;g++){
            float d=dist(q,g,D[q]);
            if(d<D[q]){D[q]=d;assign[q]=g;}
          }
        }
      }
    }
    if(v.groups() && cfg.conversionQuality>=3)
      reuseFourInkShapes(im,cfg,bands,bl,offset,cols,limit,assign,font,ideal,costs,pal,progress);
    int first[8]={};
    for(int c:codes)if(c%N==ids.front())first[groups[c]]=c-ids.front();
    for(int q=0;q<count;q++){
      int i=bl[q],g=ids[assign[q]],code=g+first[offset[i]];
      im.screen[i]=B(code);
      for(int j=0;j<len;j++){
        int p=pos(i,j),x=p%W,y=p/W,k=font[assign[q]*len+j];
        if(v.pairs() && j%w==0)im.setAttributes(x,y,offset[i],offset[i]+1);
        im.setPixel(x,y,k);
        B &bits=im.glyphs[(v.fields?VideoMode::fontLine(h,j/w):j/w)*N+g];
        for(int z=0;z<depth;z++){
          int plane=depth==4?((z&1)*2+(z>>1)):z;
          bits|=B(((k>>z)&1)<<(7-j%w-plane*w));
        }
      }
    }
  }
  // A pair selected before clustering may have no matching shape left.
  // Compare the actual legal glyphs using the same dither target and keep
  // the original choice on a tie. Never reassign a protected solid.
  if(refine){
    std::vector<B> shape(size_t(N)*len);
    for(int g=0;g<N;g++)for(int j=0;j<len;j++){
      int row=v.fields?VideoMode::fontLine(h,j/w):j/w;
      shape[g*len+j]=(im.glyphs[row*N+g]>>(7-j%w))&1;
    }
    std::vector<float> lookup(size_t(len)*8);
    for(int i=0;i<cells;i++){
      if(!(i&63))progress.at(99);
      if(protect[i])continue;
      int winner=im.screen[i];
      for(int j=0;j<len;j++){
        int p=pos(i,j);
        for(int k=0;k<8;k++)
          lookup[j*8+k]=err(targets[p].data(),pal[p/W][k]);
      }
      auto score=[&](int code,float best){
        const B *glyph=&shape[(code%N)*len];
        int pair=groups[code];
        float sum=0;
        for(int j=0;j<len && sum<best;j++)sum+=lookup[j*8+pair+glyph[j]];
        return sum;
      };
      float best=score(winner,1e30f);
      for(int code:codes){
        if(code==winner)continue;
        float sum=score(code,best);
        if(sum<best){best=sum;winner=code;}
      }
      if(winner==im.screen[i])continue;
      im.screen[i]=B(winner);
      for(int j=0;j<len;j++){
        int p=pos(i,j);
        if(j%w==0)im.setAttributes(p%W,p/W,groups[winner],groups[winner]+1);
        im.setPixel(p%W,p/W,shape[(winner%N)*len+j]);
      }
    }
  }
  if(v.pairs())
    refineCharacterPairs(r,im,cfg,v,pal,codes,groups,progress);
}
