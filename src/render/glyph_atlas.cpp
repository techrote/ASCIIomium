#include "render/glyph_atlas.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace asciiomium::render {
namespace {
constexpr std::array<double, 3> kWeight{2,4,1};
unsigned Error(Rgb8 a, Rgb8 b) noexcept {
  const int r=int(a.r)-b.r,g=int(a.g)-b.g,bl=int(a.b)-b.b;
  return static_cast<unsigned>(2*r*r+4*g*g+bl*bl);
}
std::uint8_t Channel(double v) noexcept {
  return static_cast<std::uint8_t>(std::clamp(std::lround(v),0l,255l));
}
}
Rgb8 BlendCoverage(Rgb8 fg, Rgb8 bg, std::uint8_t mask) noexcept {
  const auto mix = [mask](unsigned f,unsigned b) {
    return static_cast<std::uint8_t>((f*mask+b*(255u-mask)+127u)/255u);
  };
  return {mix(fg.r,bg.r),mix(fg.g,bg.g),mix(fg.b,bg.b)};
}
GlyphAtlas::GlyphAtlas(std::vector<GlyphMask> masks) : masks_(std::move(masks)) {
  if (masks_.size()<2 || masks_.size()>kMaxAtlasGlyphs)
    throw std::invalid_argument("invalid atlas glyph count");
  std::array<bool,128> seen{};
  bool blank=false, structured=false;
  for (const auto& m:masks_) {
    if (m.glyph<32 || m.glyph>126 || seen[static_cast<std::size_t>(m.glyph)])
      throw std::invalid_argument("atlas requires unique safe ASCII glyphs");
    seen[static_cast<std::size_t>(m.glyph)]=true;
    double sum=0,square=0;
    for(auto c:m.coverage) { const double a=c/255.0; sum+=a; square+=a*a; }
    const double variance=std::max(0.0,square-sum*sum/kAtlasSamples);
    stats_.push_back({sum/kAtlasSamples,variance});
    if(m.glyph==U' ') {
      if(sum!=0) throw std::invalid_argument("atlas space must be blank");
      blank=true;
    }
    structured |= variance>1e-8;
  }
  if(!blank || !structured) throw std::invalid_argument("atlas requires blank and structured coverage");
}
const GlyphMask* GlyphAtlas::Find(char32_t glyph) const noexcept {
  for(const auto& m:masks_) if(m.glyph==glyph) return &m;
  return nullptr;
}
std::uint64_t GlyphAtlas::fingerprint() const noexcept {
  // FNV-1a identity aid for derived coverage only, not cryptographic custody.
  std::uint64_t v=14695981039346656037ull;
  for(const auto& m:masks_) {
    v^=static_cast<std::uint8_t>(m.glyph); v*=1099511628211ull;
    for(auto c:m.coverage) { v^=c; v*=1099511628211ull; }
  }
  return v;
}
TerminalCell GlyphAtlas::Fit(const std::array<Rgb8,kAtlasSamples>& p,
                            const ColorQuantizer& quantizer) const noexcept {
  std::array<double,3> sum{};
  for(auto c:p) { sum[0]+=c.r;sum[1]+=c.g;sum[2]+=c.b; }
  const auto flat=quantizer.Quantize({Channel(sum[0]/kAtlasSamples),
      Channel(sum[1]/kAtlasSamples),Channel(sum[2]/kAtlasSamples)});
  TerminalCell best{U' ',flat,flat};
  unsigned best_error=0;
  for(auto c:p) best_error+=Error(c,flat.rgb);
  if(!best_error) return best;
  // PNG2ANSI-inspired projected-variance shortlist; unlike the donor,
  // fit independently clipped true-colour endpoints per candidate and
  // evaluate the actual selected palette colours and coverage.
  struct Candidate { std::size_t index=0; double score=-1; std::array<double,3> cov{}; };
  std::array<Candidate,8> shortlist{};
  for(auto& c:shortlist) c.score=-1;
  for(std::size_t g=0;g<masks_.size();++g) {
    const auto st=stats_[g];
    if(st.variance<=1e-8) continue;
    std::array<double,3> dot{};
    for(int i=0;i<kAtlasSamples;++i) {
      const double a=masks_[g].coverage[static_cast<std::size_t>(i)]/255.0;
      dot[0]+=a*p[i].r; dot[1]+=a*p[i].g; dot[2]+=a*p[i].b;
    }
    Candidate c; c.index=g; c.score=0;
    for(int k=0;k<3;++k) {
      c.cov[k]=dot[k]-st.mean*sum[k];
      c.score+=kWeight[k]*c.cov[k]*c.cov[k]/st.variance;
    }
    for(std::size_t j=0;j<shortlist.size();++j) {
      if(c.score>shortlist[j].score) {
        for(std::size_t k=shortlist.size()-1;k>j;--k) shortlist[k]=shortlist[k-1];
        shortlist[j]=c; break;
      }
    }
  }
  for(const auto& c:shortlist) {
    if(c.score<0) break;
    const auto st=stats_[c.index];
    std::array<std::uint8_t,3> fg{},bg{};
    for(int k=0;k<3;++k) {
      const double slope=c.cov[k]/st.variance;
      const double mean=sum[k]/kAtlasSamples;
      bg[k]=Channel(mean-st.mean*slope);
      fg[k]=Channel(mean+(1-st.mean)*slope);
    }
    const auto f=quantizer.Quantize({fg[0],fg[1],fg[2]});
    const auto b=quantizer.Quantize({bg[0],bg[1],bg[2]});
    unsigned cost=0;
    for(int i=0;i<kAtlasSamples && cost<best_error;++i)
      cost+=Error(p[i],BlendCoverage(f.rgb,b.rgb,masks_[c.index].coverage[i]));
    if(cost<best_error) {
      best_error=cost; best={masks_[c.index].glyph,f,b};
      if(!cost) break;
    }
  }
  return best;
}
}  // namespace asciiomium::render
