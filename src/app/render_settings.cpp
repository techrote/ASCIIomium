#include "app/render_settings.h"
#include <charconv>
#include <iomanip>
#include <set>
#include <sstream>

namespace asciiomium::app {
namespace {
std::string_view Trim(std::string_view v) {
  while (!v.empty() && (v.front()==' ' || v.front()=='\r')) v.remove_prefix(1);
  while (!v.empty() && (v.back()==' ' || v.back()=='\r')) v.remove_suffix(1);
  return v;
}
bool Integer(std::string_view text, int low, int high, int* out) {
  int v=0; const auto p=std::from_chars(text.data(),text.data()+text.size(),v);
  if(p.ec!=std::errc{} || p.ptr!=text.data()+text.size() || v<low || v>high) return false;
  *out=v; return true;
}
bool Toggle(std::string_view v, bool* out) {
  if(v=="on") *out=true; else if(v=="off") *out=false; else return false;
  return true;
}
std::string_view Filter(render::SamplingFilter f) {
  if(f==render::SamplingFilter::Nearest) return "nearest";
  if(f==render::SamplingFilter::LinearBox) return "linear-box";
  return "box";
}
std::string Glyph(const RenderSettings& s) {
  if(s.glyph_mode==render::GlyphMode::HalfBlock) return "halfblock";
  if(s.glyph_mode==render::GlyphMode::Quadrant) return "quadrant";
  if(s.glyph_mode==render::GlyphMode::Braille) return "braille";
  if(s.glyph_mode==render::GlyphMode::Atlas) return "atlas";
  std::string name(render::GlyphModeName(s.glyph_mode));
  if(name.ends_with("-v1")) name.resize(name.size()-3);
  return name;
}
const char* On(bool v) { return v ? "on" : "off"; }
std::string_view Emitter(const RenderSettings& s) { return s.compact_output ? "compact" : s.differential_output ? "differential" : "full"; }
bool Set(std::string_view key, std::string_view v, RenderSettings* s) {
  if(key=="glyph") return render::TryParseGlyphMode(v,&s->glyph_mode);
  if(key=="colors") return render::TryParseColorMode(v,&s->color_mode);
  if(key=="filter") {
    if(v=="box") s->filter=render::SamplingFilter::BoxAverage;
    else if(v=="nearest") s->filter=render::SamplingFilter::Nearest;
    else if(v=="linear-box") s->filter=render::SamplingFilter::LinearBox;
    else return false;
    return true;
  }
  if(key=="fit") return geometry::TryParseFitMode(v,&s->fit_mode);
  if(key=="aspect") return geometry::TryParseCellAspect(v,&s->cell_aspect);
  if(key=="fps") return Integer(v,1,60,&s->fps);
  if(key=="quality") return Integer(v,0,2,&s->adaptive_quality);
  if(key=="dither") return Integer(v,0,32,&s->dither_strength);
  if(key=="incremental") return Toggle(v,&s->incremental_render);
  if(key=="repaint-ms") { int n=0; if(!Integer(v,0,3600000,&n)||(n>0&&n<100)) return false; s->full_repaint_ms=n; return true; }
  if(key=="emitter") { if(v!="full"&&v!="differential"&&v!="compact") return false; s->differential_output=v!="full"; s->compact_output=v=="compact"; return true; }
  if(key=="pacing") { if(v!="completion"&&v!="deadline") return false; s->deadline_pacing=v=="deadline"; return true; }
  if(key=="quantizer") { if(v!="baseline"&&v!="oklab") return false; s->perceptual_quantizer=v=="oklab"; return true; }
  if(key=="font") {
    if(v.empty()||v.size()>63) return false;
    for(unsigned char c:v) if(c<0x20||c>0x7e||c=='=') return false;
    s->atlas_font_explicit=v!="auto"; s->atlas_font=s->atlas_font_explicit ? std::string(v) : "Consolas"; return true;
  }
  return false;
}
}
bool ApplyRenderProfile(std::string_view p, RenderSettings* settings) {
  if(!settings) return false;
  auto s=*settings;
  if(p=="reference") s=RenderSettings{};
  else if(p=="text"||p=="photo"||p=="motion"||p=="art") {
    s.glyph_mode=p=="text"?render::GlyphMode::Quadrant:p=="art"?render::GlyphMode::Braille:render::GlyphMode::HalfBlock;
    s.color_mode=p=="text"||p=="photo"?render::ColorMode::TrueColor:render::ColorMode::Rgb1024;
    s.fps=p=="motion"?30:20; s.filter=render::SamplingFilter::BoxAverage; s.differential_output=true; s.compact_output=false;
  } else if(p=="ui"||p=="detail"||p=="smooth") {
    s=RenderSettings{};
    if(p!="smooth"&&!render::TryParseGlyphMode(p=="ui"?"adaptive-ui":"adaptive-detail",&s.glyph_mode)) return false;
    s.color_mode=p=="detail"?render::ColorMode::TrueColor:render::ColorMode::Rgb1024;
    s.adaptive_quality=p=="detail"?2:1; s.fps=p=="smooth"?60:30;
    s.deadline_pacing=s.differential_output=s.compact_output=s.incremental_render=true;
  } else return false;
  s.render_profile=std::string(p); *settings=std::move(s); return true;
}
SettingsAction ParseRenderCommand(const RenderSettings& current,std::string_view command,RenderSettings* result,std::string* message) {
  if(!result||!message) return SettingsAction::Invalid;
  *result=current; message->clear(); command=Trim(command);
  if(command.empty()||command=="show"||command=="help") { *message=DescribeRenderSettings(current); return SettingsAction::Inspect; }
  if(command=="save") return SettingsAction::Save;
  if(command=="defaults") { *result=RenderSettings{}; *message="Reference rendering defaults restored."; return SettingsAction::Changed; }
  const auto split=command.find(' '), key_end=split;
  const auto key=command.substr(0,key_end), v=split==std::string_view::npos?std::string_view{}:Trim(command.substr(split+1));
  auto next=current;
  if(command.size()>256||v.empty()||!(key=="profile"?ApplyRenderProfile(v,&next):Set(key,v,&next))) {
    *message="Invalid render setting; use glyph, colors, filter, fit, aspect, fps, pacing, emitter, quality, incremental, quantizer, dither, font, repaint-ms or profile."; return SettingsAction::Invalid;
  }
  if(key!="profile") next.render_profile="custom";
  *result=std::move(next); *message=DescribeRenderSettings(*result); return SettingsAction::Changed;
}
std::string DescribeRenderSettings(const RenderSettings& s) {
  std::ostringstream out; out<<Glyph(s)<<' '<<render::ColorModeName(s.color_mode)<<' '<<Filter(s.filter)<<" q"<<s.adaptive_quality<<' '<<Emitter(s)<<' '<<s.fps<<"fps cap/"<<(s.deadline_pacing?"deadline":"completion")<<" reuse="<<On(s.incremental_render)<<" font="<<(s.atlas_font_explicit||s.glyph_mode==render::GlyphMode::Atlas?s.atlas_font:"unknown/structural")<<" | render help; perf; render defaults"; return out.str();
}
std::string SerializeRenderSettings(const RenderSettings& s) {
  std::ostringstream out; out<<kRenderSettingsVersion<<'\n'<<std::setprecision(17)
    <<"glyph="<<Glyph(s)<<"\ncolors="<<render::ColorModeName(s.color_mode)<<"\nfilter="<<Filter(s.filter)<<"\nfit="<<geometry::FitModeName(s.fit_mode)<<"\naspect="<<s.cell_aspect<<"\nfps="<<s.fps<<"\npacing="<<(s.deadline_pacing?"deadline":"completion")<<"\nemitter="<<Emitter(s)<<"\nquality="<<s.adaptive_quality<<"\nincremental="<<On(s.incremental_render)<<"\nquantizer="<<(s.perceptual_quantizer?"oklab":"baseline")<<"\ndither="<<s.dither_strength<<"\nfont="<<(s.atlas_font_explicit?s.atlas_font:"auto")<<"\nrepaint-ms="<<s.full_repaint_ms<<'\n'; return out.str();
}
bool ParseRenderSettings(std::string_view bytes,RenderSettings* result,std::string* error) {
  if(!result||!error) return false;
  error->clear();
  if(bytes.empty()||bytes.size()>kMaximumSettingsBytes) { *error="Settings file is empty or exceeds 4096 bytes."; return false; }
  for(unsigned char c:bytes) if((c<0x20&&c!='\n'&&c!='\r')||c>0x7e) { *error="Settings require printable ASCII lines."; return false; }
  auto first=bytes.find('\n');
  if(first==std::string_view::npos||Trim(bytes.substr(0,first))!=kRenderSettingsVersion) { *error="Unsupported rendering settings version."; return false; }
  bytes.remove_prefix(first+1); RenderSettings next; std::set<std::string_view> seen;
  while(!bytes.empty()) {
    const auto end=bytes.find('\n'); const auto line=Trim(bytes.substr(0,end));
    if(end==std::string_view::npos) bytes={}; else bytes.remove_prefix(end+1);
    if(line.empty()) continue;
    const auto equals=line.find('='); const auto key=line.substr(0,equals), value=equals==std::string_view::npos?std::string_view{}:line.substr(equals+1);
    if(!seen.insert(key).second||!Set(key,value,&next)) { *error="Unknown, duplicate or invalid render setting: "+std::string(key); return false; }
  }
  if(seen.empty()) { *error="Rendering settings contain no values."; return false; }
  next.render_profile="custom"; *result=std::move(next); return true;
}
}  // namespace asciiomium::app
