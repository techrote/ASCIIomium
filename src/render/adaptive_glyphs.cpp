#include "render/adaptive_glyphs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace asciiomium::render {
namespace {
constexpr std::size_t kMissing = std::numeric_limits<std::size_t>::max();
constexpr std::array<unsigned, 8> kBrailleBits{1, 8, 2, 16, 4, 32, 64, 128};
// A useful motion subset comes first. Measured complementary glyphs need not
// have complementary coverage and therefore remain separate candidates.
constexpr std::array<char32_t, 29> kBlockOrder{
    0x2580, 0x258c, 0x2584, 0x2590, 0x2598, 0x259d,
    0x2596, 0x2597, 0x259a, 0x259e, 0x2582, 0x2586,
    0x258e, 0x258a, 0x2594, 0x2595, 0x2581, 0x2583,
    0x2585, 0x2587, 0x2589, 0x258b, 0x258d, 0x258f,
    0x2599, 0x259b, 0x259c, 0x259f, 0x2588};
std::size_t Slot(char32_t glyph) noexcept {
  if (glyph >= 32 && glyph <= 126) return static_cast<std::size_t>(glyph - 32);
  if (glyph >= 0x2580 && glyph <= 0x259f) return 95u + static_cast<std::size_t>(glyph - 0x2580);
  if (glyph >= 0x2800 && glyph <= 0x28ff) return 127u + static_cast<std::size_t>(glyph - 0x2800);
  return kMissing;
}
std::uint8_t Channel(double value) noexcept {
  return static_cast<std::uint8_t>(std::clamp(std::lround(value), 0l, 255l));
}
unsigned Luma(Rgb8 value) noexcept {
  return (54u * value.r + 183u * value.g + 19u * value.b + 128u) >> 8;
}
unsigned ColorError(Rgb8 a, Rgb8 b) noexcept {
  const int r = int(a.r) - b.r, g = int(a.g) - b.g, blue = int(a.b) - b.b;
  return static_cast<unsigned>(2*r*r + 4*g*g + blue*blue);
}
unsigned EdgeWeight(AdaptiveStyle style) noexcept {
  switch (style) {
    case AdaptiveStyle::Ui: return 8;
    case AdaptiveStyle::Detail: return 2;
    case AdaptiveStyle::Motion: return 3;
  }
  return 8;
}
// Fixed confidence margin, not temporal blending. Low-contrast source is still
// sampled, but it must justify a structured glyph against the flat candidate.
unsigned StructurePenalty(AdaptiveStyle style, AdaptiveGlyphFamily family, unsigned transitions) noexcept {
  unsigned base = style == AdaptiveStyle::Detail ? 112u : style == AdaptiveStyle::Motion ? 3584u : 896u;
  const unsigned multiplier = family == AdaptiveGlyphFamily::Braille ? 3u : family == AdaptiveGlyphFamily::Printable ? 2u : 1u;
  return base*multiplier + (base/16u)*std::min(transitions,52u);
}
// Box-constrained least squares per RGB channel. Independent clipping of the
// unconstrained endpoints is not optimal when either endpoint saturates. The
// optimum is interior or on one of these four one-dimensional box edges.
std::pair<std::uint8_t,std::uint8_t> FitChannel(double alpha_sum, double alpha_square,
    double value_sum, double alpha_value_sum, bool optimized) noexcept {
  const double a=alpha_square, b=alpha_sum-alpha_square;
  const double c=kAtlasSamples-2.0*alpha_sum+alpha_square;
  const double u=alpha_value_sum,v=value_sum-alpha_value_sum,det=a*c-b*b;
  double best=std::numeric_limits<double>::infinity();
  double best_fg=value_sum/kAtlasSamples,best_bg=best_fg;
  const auto consider=[&](double fg,double bg) {
    if(fg<0 || fg>255 || bg<0 || bg>255) return;
    const double cost=a*fg*fg+2.0*b*fg*bg+c*bg*bg-2.0*(u*fg+v*bg);
    if(cost<best) {best=cost;best_fg=fg;best_bg=bg;}
  };
  if(det>1e-10) {
    const double fg=(u*c-v*b)/det,bg=(v*a-u*b)/det;
    // An interior optimum of this positive-definite quadratic is globally
    // optimal on the box too. Keep the edge enumeration in the oracle.
    if(optimized && fg>=0 && fg<=255 && bg>=0 && bg<=255)
      return {Channel(fg),Channel(bg)};
    consider(fg,bg);
  }
  if(c>1e-10) {
    consider(0,std::clamp(v/c,0.0,255.0));
    consider(255,std::clamp((v-b*255.0)/c,0.0,255.0));
  }
  if(a>1e-10) {
    consider(std::clamp(u/a,0.0,255.0),0);
    consider(std::clamp((u-b*255.0)/a,0.0,255.0),255);
  }
  return {Channel(best_fg),Channel(best_bg)};
}
std::uint64_t Score(const std::array<Rgb8,kAtlasSamples>& source,
    const std::array<unsigned,kAtlasSamples>& source_luma,const GlyphMask* mask,
    const TerminalCell& cell,unsigned edge_weight,unsigned penalty,
    std::uint64_t stop_after=std::numeric_limits<std::uint64_t>::max()) noexcept {
  std::array<unsigned,kAtlasSamples> predicted_luma{};
  std::uint64_t value=penalty;
  for(std::size_t i=0;i<source.size();++i) {
    const auto p=mask ? BlendCoverage(cell.foreground.rgb,cell.background.rgb,mask->coverage[i]) : cell.background.rgb;
    value+=4ull*ColorError(source[i],p);
    if(value>stop_after) return value;
    predicted_luma[i]=Luma(p);
  }
  for(int y=0;y<kAtlasRows;++y) for(int x=0;x<kAtlasColumns;++x) {
    const auto i=static_cast<std::size_t>(y*kAtlasColumns+x);
    const auto edge=[&](std::size_t j) {
      const int error=int(source_luma[i])-int(source_luma[j])-int(predicted_luma[i])+int(predicted_luma[j]);
      value+=static_cast<std::uint64_t>(edge_weight)*static_cast<unsigned>(error*error);
    };
    if(x+1<kAtlasColumns) edge(i+1);
    if(y+1<kAtlasRows) edge(i+kAtlasColumns);
  }
  return value;
}
char32_t BrailleGlyph(unsigned mask) noexcept {
  unsigned bits=0;
  for(unsigned i=0;i<kBrailleBits.size();++i) if(mask&(1u<<i)) bits|=kBrailleBits[i];
  return static_cast<char32_t>(0x2800u+bits);
}
GlyphMask GeometricBlock(char32_t glyph) {
  GlyphMask mask;mask.glyph=glyph;
  // Exact area on a normalized 4x8 cell; a model, not font measurement.
  const auto rectangle=[&](double left,double top,double right,double bottom) {
    for(int y=0;y<kAtlasRows;++y) for(int x=0;x<kAtlasColumns;++x) {
      const double area=std::max(0.0,std::min(right,(x+1.0)/kAtlasColumns)-std::max(left,double(x)/kAtlasColumns))*
                        std::max(0.0,std::min(bottom,(y+1.0)/kAtlasRows)-std::max(top,double(y)/kAtlasRows));
      const auto i=static_cast<std::size_t>(y*kAtlasColumns+x);
      mask.coverage[i]=Channel(mask.coverage[i]+area*kAtlasSamples*255.0);
    }
  };
  if(glyph==U' ') return mask;
  if(glyph==0x2580) rectangle(0,0,1,0.5);
  else if(glyph>=0x2581 && glyph<=0x2588) rectangle(0,1.0-double(glyph-0x2580)/8.0,1,1);
  else if(glyph>=0x2589 && glyph<=0x258f) rectangle(0,0,double(0x2590-glyph)/8.0,1);
  else if(glyph==0x2590) rectangle(0.5,0,1,1);
  else if(glyph==0x2594) rectangle(0,0,1,0.125);
  else if(glyph==0x2595) rectangle(0.875,0,1,1);
  else {
    constexpr std::array<unsigned,10> quadrants{4,8,1,13,9,7,11,2,6,14};
    const unsigned occupancy=quadrants[static_cast<std::size_t>(glyph-0x2596)];
    for(unsigned q=0;q<4;++q) if(occupancy&(1u<<q)) {
      const double x=double(q&1u)*0.5,y=double(q>>1)*0.5;
      rectangle(x,y,x+0.5,y+0.5);
    }
  }
  return mask;
}
}  // namespace

AdaptiveCandidateBudget AdaptiveBudget(AdaptiveStyle style,unsigned quality) noexcept {
  quality=std::min(quality,2u);
  if(style==AdaptiveStyle::Motion) {
    constexpr std::array<AdaptiveCandidateBudget,3> b{{{6,0,0},{12,2,2},{16,4,4}}};return b[quality];
  }
  if(style==AdaptiveStyle::Detail) {
    constexpr std::array<AdaptiveCandidateBudget,3> b{{{29,12,12},{29,24,24},{29,48,48}}};return b[quality];
  }
  constexpr std::array<AdaptiveCandidateBudget,3> b{{{20,4,6},{29,8,12},{29,16,20}}};return b[quality];
}
AdaptiveGlyphFamily AdaptiveFamily(char32_t glyph) noexcept {
  if(glyph==U' ') return AdaptiveGlyphFamily::Flat;
  if(glyph>=33 && glyph<=126) return AdaptiveGlyphFamily::Printable;
  if((glyph>=0x2580 && glyph<=0x2590)||(glyph>=0x2594 && glyph<=0x259f)) return AdaptiveGlyphFamily::Block;
  if(glyph>=0x2801 && glyph<=0x28ff) return AdaptiveGlyphFamily::Braille;
  return AdaptiveGlyphFamily::Unsupported;
}
bool IsAdaptiveSingleCellGlyph(char32_t glyph) noexcept {return AdaptiveFamily(glyph)!=AdaptiveGlyphFamily::Unsupported;}

AdaptiveGlyphAtlas::AdaptiveGlyphAtlas(std::vector<GlyphMask> masks):masks_(std::move(masks)) {
  if(masks_.size()<2 || masks_.size()>kMaxAdaptiveGlyphs) throw std::invalid_argument("invalid adaptive atlas glyph count");
  std::sort(masks_.begin(),masks_.end(),[](const auto&a,const auto&b){return a.glyph<b.glyph;});
  indices_.fill(-1);stats_.reserve(masks_.size());
  bool blank=false,structured=false;
  for(std::size_t index=0;index<masks_.size();++index) {
    const auto& mask=masks_[index];
    if(!IsAdaptiveSingleCellGlyph(mask.glyph)) throw std::invalid_argument("adaptive atlas requires an allowed one-cell glyph");
    const auto slot=Slot(mask.glyph);
    if(slot==kMissing || indices_[slot]>=0) throw std::invalid_argument("adaptive atlas requires unique glyphs");
    indices_[slot]=static_cast<std::int16_t>(index);
    MaskStats stats;
    for(std::size_t i=0;i<mask.coverage.size();++i) {
      const double alpha=mask.coverage[i]/255.0;stats.alpha[i]=alpha;stats.sum+=alpha;stats.square+=alpha*alpha;
      const auto x=static_cast<int>(i%kAtlasColumns),y=static_cast<int>(i/kAtlasColumns);
      stats.coarse[static_cast<std::size_t>((y/2)*2+x/2)]+=alpha*0.25;
      if(x+1<kAtlasColumns && std::abs(int(mask.coverage[i])-int(mask.coverage[i+1]))>32) ++stats.transitions;
      if(y+1<kAtlasRows && std::abs(int(mask.coverage[i])-int(mask.coverage[i+kAtlasColumns]))>32) ++stats.transitions;
    }
    const double mean=stats.sum/kAtlasSamples;
    for(double alpha:stats.coarse) stats.coarse_variance+=(alpha-mean)*(alpha-mean);
    if(mask.glyph==U' ') {
      if(stats.sum!=0) throw std::invalid_argument("adaptive atlas space must be blank");
      blank=true;
    }
    structured|=stats.square-stats.sum*stats.sum/kAtlasSamples>1e-8;
    if(AdaptiveFamily(mask.glyph)==AdaptiveGlyphFamily::Printable) printable_.push_back(index);
    stats_.push_back(stats);
  }
  if(!blank || !structured) throw std::invalid_argument("adaptive atlas requires blank and structured masks");
}
std::size_t AdaptiveGlyphAtlas::Index(char32_t glyph) const noexcept {
  const auto slot=Slot(glyph);
  if(slot==kMissing || indices_[slot]<0) return kMissing;
  return static_cast<std::size_t>(indices_[slot]);
}
const GlyphMask* AdaptiveGlyphAtlas::Find(char32_t glyph) const noexcept {
  const auto index=Index(glyph);return index==kMissing?nullptr:&masks_[index];
}
std::uint64_t AdaptiveGlyphAtlas::fingerprint() const noexcept {
  std::uint64_t value=14695981039346656037ull;
  for(const auto& mask:masks_) {
    for(unsigned shift=0;shift<32;shift+=8) {value^=static_cast<std::uint8_t>(static_cast<std::uint32_t>(mask.glyph)>>shift);value*=1099511628211ull;}
    for(auto alpha:mask.coverage) {value^=alpha;value*=1099511628211ull;}
  }
  return value;
}

TerminalCell AdaptiveGlyphAtlas::Fit(const std::array<Rgb8,kAtlasSamples>& samples,
    const ColorQuantizer& quantizer,AdaptiveStyle style,unsigned quality,AdaptiveFitStats* output_stats) const noexcept {
  return FitImpl(samples,quantizer,style,quality,output_stats,true);
}
TerminalCell AdaptiveGlyphAtlas::FitReference(const std::array<Rgb8,kAtlasSamples>& samples,
    const ColorQuantizer& quantizer,AdaptiveStyle style,unsigned quality,AdaptiveFitStats* output_stats) const noexcept {
  return FitImpl(samples,quantizer,style,quality,output_stats,false);
}
TerminalCell AdaptiveGlyphAtlas::FitImpl(const std::array<Rgb8,kAtlasSamples>& samples,
    const ColorQuantizer& quantizer,AdaptiveStyle style,unsigned quality,AdaptiveFitStats* output_stats,
    bool optimized) const noexcept {
  AdaptiveFitStats fit_stats;
  std::array<double,3> sum{};
  std::array<double,3> square_sum{};
  std::array<unsigned,kAtlasSamples> luminance{};
  std::array<std::array<double,3>,8> coarse{};
  for(std::size_t i=0;i<samples.size();++i) {
    const auto p=samples[i];sum[0]+=p.r;sum[1]+=p.g;sum[2]+=p.b;luminance[i]=Luma(p);
    square_sum[0]+=unsigned(p.r)*p.r; square_sum[1]+=unsigned(p.g)*p.g; square_sum[2]+=unsigned(p.b)*p.b;
    const auto x=static_cast<int>(i%kAtlasColumns),y=static_cast<int>(i/kAtlasColumns);
    auto& c=coarse[static_cast<std::size_t>((y/2)*2+x/2)];c[0]+=p.r*0.25;c[1]+=p.g*0.25;c[2]+=p.b*0.25;
  }
  const Rgb8 mean{Channel(sum[0]/kAtlasSamples),Channel(sum[1]/kAtlasSamples),Channel(sum[2]/kAtlasSamples)};
  const auto flat=quantizer.Quantize(mean);
  TerminalCell best{U' ',flat,flat};
  const auto edge_weight=EdgeWeight(style);
  std::uint64_t best_score=Score(samples,luminance,nullptr,best,edge_weight,0);
  const bool uniform=std::all_of(samples.begin()+1,samples.end(),[&](Rgb8 p){return p==samples.front();});
  if(uniform || best_score<=StructurePenalty(style,AdaptiveGlyphFamily::Block,0)) {
    fit_stats.flat_early_out=true;if(output_stats)*output_stats=fit_stats;return best;
  }
  const auto budget=AdaptiveBudget(style,quality);
  std::array<std::size_t,kMaxAdaptiveCandidates> candidates{};std::size_t count=0;
  const auto add=[&](std::size_t index) {
    if(index==kMissing || count==candidates.size() || stats_[index].square-stats_[index].sum*stats_[index].sum/kAtlasSamples<=1e-8) return false;
    for(std::size_t i=0;i<count;++i) if(candidates[i]==index) return false;
    candidates[count++]=index;
    switch(AdaptiveFamily(masks_[index].glyph)) {
      case AdaptiveGlyphFamily::Block:++fit_stats.block_candidates;break;
      case AdaptiveGlyphFamily::Braille:++fit_stats.braille_candidates;break;
      case AdaptiveGlyphFamily::Printable:++fit_stats.printable_candidates;break;
      default:break;
    }
    return true;
  };
  for(const auto glyph:kBlockOrder) {if(fit_stats.block_candidates>=budget.blocks)break;(void)add(Index(glyph));}
  // Source-derived occupancy chooses the strongest contrast-weighted RGB
  // channel, so isoluminant colour edges are eligible. Try both orientations
  // and threshold-near dot variants; score only actual measured masks.
  if(budget.braille) {
    std::array<double,3> variance{};
    for(const auto& c:coarse) for(std::size_t k=0;k<3;++k) {const double d=c[k]-sum[k]/kAtlasSamples;variance[k]+=d*d;}
    variance[0]*=2;variance[1]*=4;
    const auto channel=static_cast<std::size_t>(std::max_element(variance.begin(),variance.end())-variance.begin());
    const double threshold=sum[channel]/kAtlasSamples;unsigned occupancy=0;
    std::array<std::pair<double,unsigned>,8> uncertainty{};
    for(unsigned i=0;i<8;++i) {if(coarse[i][channel]>threshold)occupancy|=1u<<i;uncertainty[i]={std::abs(coarse[i][channel]-threshold),i};}
    std::sort(uncertainty.begin(),uncertainty.end());
    const auto add_braille=[&](unsigned mask){if(fit_stats.braille_candidates<budget.braille)(void)add(Index(BrailleGlyph(mask)));};
    add_braille(occupancy);add_braille(occupancy^255u);
    for(const auto& u:uncertainty){add_braille(occupancy^(1u<<u.second));add_braille(occupancy^255u^(1u<<u.second));}
    for(unsigned i=0;i<8 && fit_stats.braille_candidates<budget.braille;++i)
      for(unsigned j=i+1;j<8 && fit_stats.braille_candidates<budget.braille;++j) {
        const unsigned changed=(1u<<uncertainty[i].second)|(1u<<uncertainty[j].second);
        add_braille(occupancy^changed);add_braille(occupancy^255u^changed);
      }
  }
  if(budget.printable && !printable_.empty()) {
    // Coarse sufficient-statistics ranking avoids 95 full-resolution fits.
    // A mask invisible to the coarse lattice uses full-resolution covariance
    // instead, preserving thin periodic strokes in measured glyphs.
    struct Ranked{std::size_t index=kMissing;double improvement=-1;};
    std::array<Ranked,48> shortlist{};
    for(const auto index:printable_) {
      const auto& st=stats_[index];std::array<double,3> covariance{};
      const double alpha_mean=st.sum/kAtlasSamples;
      double variance=st.coarse_variance;
      if(variance>1e-8) {
        for(std::size_t i=0;i<coarse.size();++i) for(std::size_t k=0;k<3;++k)
          covariance[k]+=(st.coarse[i]-alpha_mean)*coarse[i][k];
      } else {
        variance=(st.square-st.sum*st.sum/kAtlasSamples)/4.0;
        if(variance<=1e-8)continue;
        for(std::size_t i=0;i<samples.size();++i) {
          const double a=(st.alpha[i]-alpha_mean)*0.25;
          covariance[0]+=a*samples[i].r;covariance[1]+=a*samples[i].g;covariance[2]+=a*samples[i].b;
        }
      }
      const double improvement=(2*covariance[0]*covariance[0]+4*covariance[1]*covariance[1]+covariance[2]*covariance[2])/variance;
      for(std::size_t position=0;position<budget.printable;++position) if(improvement>shortlist[position].improvement) {
        for(std::size_t j=budget.printable-1;j>position;--j)shortlist[j]=shortlist[j-1];
        shortlist[position]={index,improvement};break;
      }
    }
    for(unsigned i=0;i<budget.printable;++i)(void)add(shortlist[i].index);
  }
  fit_stats.candidate_masks=static_cast<unsigned>(count);
  for(std::size_t candidate=0;candidate<count;++candidate) {
    const auto index=candidates[candidate];const auto& mask=masks_[index];const auto& st=stats_[index];
    std::array<double,3> dot{};
    for(std::size_t i=0;i<samples.size();++i) {dot[0]+=st.alpha[i]*samples[i].r;dot[1]+=st.alpha[i]*samples[i].g;dot[2]+=st.alpha[i]*samples[i].b;}
    const auto red=FitChannel(st.sum,st.square,sum[0],dot[0],optimized);
    const auto green=FitChannel(st.sum,st.square,sum[1],dot[1],optimized);
    const auto blue=FitChannel(st.sum,st.square,sum[2],dot[2],optimized);
    const auto fg=quantizer.Quantize({red.first,green.first,blue.first});
    const auto bg=quantizer.Quantize({red.second,green.second,blue.second});
    ++fit_stats.scored_masks;if(fg==bg)continue;
    const TerminalCell cell{mask.glyph,fg,bg};
    const unsigned penalty=StructurePenalty(style,AdaptiveFamily(mask.glyph),st.transitions);
    if(optimized) {
      // Continuous coverage residual from sufficient statistics. Integer
      // reconstruction can move each channel by at most half a code value.
      // Cauchy-Schwarz gives a conservative rounded-color lower bound:
      // max(0,E-sqrt(32*(2+4+1)*E)). The omitted positive roundoff-square term,
      // omitted nonnegative gradient error, and extra 64-unit margin all make
      // this bound looser, never a visual-quality shortcut.
      const std::array<double,3> foreground{double(fg.rgb.r),double(fg.rgb.g),double(fg.rgb.b)};
      const std::array<double,3> background{double(bg.rgb.r),double(bg.rgb.g),double(bg.rgb.b)};
      constexpr std::array<double,3> weight{2,4,1};
      double error=0;
      for(std::size_t k=0;k<3;++k) {
        const double b=background[k],d=foreground[k]-b;
        const double channel_error=square_sum[k]+kAtlasSamples*b*b+st.square*d*d+
            2*b*d*st.sum-2*b*sum[k]-2*d*dot[k];
        error+=weight[k]*std::max(0.0,channel_error);
      }
      const double lower_bound=4*std::max(0.0,error-std::sqrt(224.0*error))+penalty-64.0;
      if(lower_bound>=static_cast<double>(best_score)) {++fit_stats.lower_bound_rejections;continue;}
    }
    const auto score=Score(samples,luminance,&mask,cell,edge_weight,penalty,
        optimized?best_score:std::numeric_limits<std::uint64_t>::max());
    if(score<best_score){best_score=score;best=cell;}
  }
  if(output_stats) *output_stats=fit_stats;
  return best;
}
const AdaptiveGlyphAtlas& AdaptiveFallbackAtlas() {
  static const AdaptiveGlyphAtlas atlas=[] {
    std::vector<GlyphMask> masks;masks.reserve(kBlockOrder.size()+1);masks.push_back(GeometricBlock(U' '));
    for(const auto glyph:kBlockOrder)masks.push_back(GeometricBlock(glyph));
    return AdaptiveGlyphAtlas(std::move(masks));
  }();
  return atlas;
}
}  // namespace asciiomium::render
