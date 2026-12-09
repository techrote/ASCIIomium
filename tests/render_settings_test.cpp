#include <iostream>
#include <stdexcept>
#include <string>
#include "app/render_settings.h"
namespace { void Check(bool value,const char* message) { if(!value) throw std::runtime_error(message); } }
int main() {
  using namespace asciiomium::app;
  try {
    RenderSettings current, next; std::string message;
    for(const std::string command : {"fps 60","emitter compact","pacing deadline","glyph adaptive-ui","quality 2","colors 16","filter linear-box","fit stretch","aspect 0.6","incremental on","quantizer oklab","dither 32","font Courier New","repaint-ms 100"}) {
      Check(ParseRenderCommand(current,command,&next,&message)==SettingsAction::Changed,"valid setting failed"); current=next;
    }
    for(const std::string bad : {"fps 0","fps 61","fps 60x","fps -1","fps 999999999999999999999","quality 3","aspect nan","aspect 0","fit crop","emitter pretend","pacing burst","repaint-ms 99","glyph wide-emoji","font x=y","downloads on"}) {
      Check(ParseRenderCommand(current,bad,&next,&message)==SettingsAction::Invalid,"invalid setting accepted");
      Check(next==current,"invalid setting mutated state");
    }
    const auto bytes=SerializeRenderSettings(current); RenderSettings loaded;
    Check(ParseRenderSettings(bytes,&loaded,&message)&&loaded==current,"settings roundtrip changed values");
    for(const auto& bad : {bytes+"fps=20\n",bytes+"url=https://untrusted.invalid/\n",std::string("asciiomium-render-settings-v2\nfps=20\n"),std::string("asciiomium-render-settings-v1\n"),std::string(4097,'x'),std::string("asciiomium-render-settings-v1\nfont=\x1b[31m\n")}) {
      loaded=current; Check(!ParseRenderSettings(bad,&loaded,&message)&&loaded==current,"invalid file modified state");
    }
    Check(ParseRenderCommand(current,"defaults",&next,&message)==SettingsAction::Changed&&next==RenderSettings{},"defaults changed reference");
    Check(ApplyRenderProfile("smooth",&next)&&next.glyph_mode==asciiomium::render::GlyphMode::HalfBlock&&next.deadline_pacing&&next.compact_output&&next.incremental_render,"smooth changed legacy glyph semantics");
    Check(ParseRenderCommand(current,"save",&next,&message)==SettingsAction::Save&&next==current,"save mutated settings");
    Check(ParseRenderCommand(current,"show",&next,&message)==SettingsAction::Inspect&&next==current&&!message.empty(),"inspect mutated settings");
    std::cout<<"Rendering settings transactional, bounds, persistence and defaults passed\n"; return 0;
  } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
