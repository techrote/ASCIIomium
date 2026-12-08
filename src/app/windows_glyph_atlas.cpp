#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "app/windows_glyph_atlas.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace asciiomium {
namespace {
struct Surface {
  HDC dc=nullptr;
  HFONT font=nullptr;
  HBITMAP bitmap=nullptr;
  HGDIOBJ old_font=nullptr,old_bitmap=nullptr;
  ~Surface() {
    if(dc && old_bitmap && old_bitmap!=HGDI_ERROR) SelectObject(dc,old_bitmap);
    if(dc && old_font && old_font!=HGDI_ERROR) SelectObject(dc,old_font);
    if(bitmap) DeleteObject(bitmap);
    if(font) DeleteObject(font);
    if(dc) DeleteDC(dc);
  }
  Surface()=default;
  Surface(const Surface&)=delete;
  Surface& operator=(const Surface&)=delete;
};
void Require(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }
struct CapturedMasks {
  std::vector<render::GlyphMask> masks;
  std::string face;
  int width = 0, height = 0;
  unsigned requested = 0, missing = 0, rejected_width = 0;
};
CapturedMasks CaptureFontMasks(std::string_view face, bool adaptive) {
  if(face.empty() || face.size()>=LF_FACESIZE ||
      std::any_of(face.begin(),face.end(),[](unsigned char c){return c<32 || c>126;}))
    throw std::invalid_argument("atlas font must be 1..31 printable ASCII characters");
  const std::wstring requested(face.begin(),face.end());
  Surface surface;
  surface.dc=CreateCompatibleDC(nullptr);
  Require(surface.dc!=nullptr,"cannot create atlas memory DC");
  surface.font=CreateFontW(-24,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
      OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,
      FIXED_PITCH|FF_MODERN,requested.c_str());
  Require(surface.font!=nullptr,"cannot create atlas font");
  surface.old_font=SelectObject(surface.dc,surface.font);
  Require(surface.old_font && surface.old_font!=HGDI_ERROR,"cannot select atlas font");
  wchar_t actual[LF_FACESIZE]{};
  Require(GetTextFaceW(surface.dc,LF_FACESIZE,actual)>0 &&
      CompareStringOrdinal(actual,-1,requested.c_str(),-1,TRUE)==CSTR_EQUAL,
      "requested atlas font unavailable (no substitution)");
  TEXTMETRICW tm{};
  SIZE size{};
  Require(GetTextMetricsW(surface.dc,&tm)!=FALSE &&
      GetTextExtentPoint32W(surface.dc,L"M",1,&size)!=FALSE,
      "cannot measure atlas font");
  const int width=size.cx,height=tm.tmHeight;
  Require(width>=1 && width<=128 && height>=1 && height<=128,"unsafe atlas cell geometry");
  BITMAPINFO info{};
  info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth=width;
  info.bmiHeader.biHeight=-height;
  info.bmiHeader.biPlanes=1; info.bmiHeader.biBitCount=32;
  info.bmiHeader.biCompression=BI_RGB;
  void* raw=nullptr;
  surface.bitmap=CreateDIBSection(surface.dc,&info,DIB_RGB_COLORS,&raw,nullptr,0);
  Require(surface.bitmap && raw,"cannot allocate atlas bitmap");
  surface.old_bitmap=SelectObject(surface.dc,surface.bitmap);
  Require(surface.old_bitmap && surface.old_bitmap!=HGDI_ERROR,"cannot select atlas bitmap");
  Require(SetTextColor(surface.dc,RGB(255,255,255))!=CLR_INVALID &&
      SetBkColor(surface.dc,RGB(0,0,0))!=CLR_INVALID &&
      SetBkMode(surface.dc,OPAQUE)!=0 &&
      SetTextAlign(surface.dc,TA_LEFT|TA_TOP|TA_NOUPDATECP)!=GDI_ERROR,
      "cannot configure atlas rasterizer");
  auto* pixels=static_cast<const std::uint8_t*>(raw);
  std::vector<render::GlyphMask> masks;
  std::vector<wchar_t> glyphs;
  for (wchar_t glyph = 32; glyph <= 126; ++glyph) glyphs.push_back(glyph);
  if (adaptive) {
    for (wchar_t glyph = 0x2580; glyph <= 0x259f; ++glyph)
      if (render::IsAdaptiveSingleCellGlyph(static_cast<char32_t>(glyph))) glyphs.push_back(glyph);
    for (wchar_t glyph = 0x2801; glyph <= 0x28ff; ++glyph) glyphs.push_back(glyph);
  }
  unsigned missing = 0, rejected_width = 0;
  for(const auto glyph : glyphs) {
    WORD index=0xffff;
    Require(GetGlyphIndicesW(surface.dc,&glyph,1,&index,GGI_MARK_NONEXISTING_GLYPHS)!=GDI_ERROR,
            "cannot query atlas glyph index");
    if(index==0xffff) { ++missing; continue; }
    SIZE advance{};
    Require(GetTextExtentPoint32W(surface.dc,&glyph,1,&advance)!=FALSE,"cannot measure atlas glyph");
    if (adaptive && advance.cx != width) { ++rejected_width; continue; }
    Require(advance.cx==width,"atlas requires fixed-width ASCII font");
    std::memset(raw,0,static_cast<std::size_t>(width)*height*4u);
    Require(TextOutW(surface.dc,0,0,&glyph,1)!=FALSE && GdiFlush()!=FALSE,"atlas glyph rasterization failed");
    render::GlyphMask m; m.glyph=static_cast<char32_t>(glyph);
    for(int y=0;y<render::kAtlasRows;++y) for(int x=0;x<render::kAtlasColumns;++x) {
      const double x0=double(x)*width/render::kAtlasColumns,x1=double(x+1)*width/render::kAtlasColumns;
      const double y0=double(y)*height/render::kAtlasRows,y1=double(y+1)*height/render::kAtlasRows;
      double sum=0,weight=0;
      for(int sy=static_cast<int>(std::floor(y0));sy<std::min(height,static_cast<int>(std::ceil(y1)));++sy)
        for(int sx=static_cast<int>(std::floor(x0));sx<std::min(width,static_cast<int>(std::ceil(x1)));++sx) {
          const double w=std::max(0.0,std::min(x1,double(sx+1))-std::max(x0,double(sx)))*
                         std::max(0.0,std::min(y1,double(sy+1))-std::max(y0,double(sy)));
          const auto* p=pixels+(static_cast<std::size_t>(sy)*width+sx)*4u;
          sum+=w*(double(p[0])+p[1]+p[2])/3.0; weight+=w;
        }
      m.coverage[static_cast<std::size_t>(y*render::kAtlasColumns+x)]=
          static_cast<std::uint8_t>(std::clamp(std::lround(sum/weight),0l,255l));
    }
    masks.push_back(m);
  }
  return {std::move(masks),std::string(face),width,height,
          static_cast<unsigned>(glyphs.size()),missing,rejected_width};
}
}  // namespace
WindowsGlyphAtlas CaptureWindowsGlyphAtlas(std::string_view face) {
  auto captured = CaptureFontMasks(face, false);
  return {render::GlyphAtlas(std::move(captured.masks)),std::move(captured.face),captured.width,captured.height};
}
WindowsAdaptiveGlyphAtlas CaptureWindowsAdaptiveGlyphAtlas(std::string_view face) {
  auto captured = CaptureFontMasks(face, true);
  return {render::AdaptiveGlyphAtlas(std::move(captured.masks)),std::move(captured.face),
          captured.width,captured.height,captured.requested,captured.missing,captured.rejected_width};
}
}  // namespace asciiomium
