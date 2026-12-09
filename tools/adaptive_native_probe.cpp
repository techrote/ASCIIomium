#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "render/halfblock_renderer.h"
#include "render/ppm_loader.h"

#if __has_include("asciiomium_build_identity.h")
#include "asciiomium_build_identity.h"
#else
#define ASCIIOMIUM_SOURCE_REVISION "unavailable"
#define ASCIIOMIUM_SOURCE_TREE "unavailable"
#define ASCIIOMIUM_SOURCE_IDENTITY_AVAILABLE 0
#define ASCIIOMIUM_SOURCE_DIRTY 1
#endif

namespace {
using namespace asciiomium::render;
using asciiomium::geometry::ViewportTransform;
using Clock = std::chrono::steady_clock;

struct Options {
  std::filesystem::path input, report, cells, svg, atlas_tsv;
  int columns = 120, rows = 40, samples = 30, warmup = 3;
  unsigned quality = 1;
  double aspect = 0.5;
  GlyphMode mode = GlyphMode::HalfBlock;
  SamplingFilter filter = SamplingFilter::BoxAverage;
  ColorMode colors = ColorMode::TrueColor;
  FitMode fit = FitMode::Contain;
  bool incremental = false;
};

int Integer(std::string_view text, int low, int high) {
  int result = 0;
  const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
  if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() ||
      result < low || result > high) throw std::invalid_argument("integer option outside its bounds");
  return result;
}

Options Parse(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg(argv[i]);
    if (arg == "--help") {
      std::cout
          << "asciiomium_adaptive_probe --input source.bmp|source.ppm [options]\n"
          << "  --glyph halfblock|quadrant|braille|atlas|adaptive-ui|adaptive-detail|adaptive-motion\n"
          << "  --columns N --rows N --cell-aspect F --fit contain|stretch\n"
          << "  --filter nearest|box|linear-box --colors true|16|256|512|1024 --quality 0..2\n"
          << "  --atlas-tsv FILE   decimal codepoint then 32 coverage bytes per line\n"
          << "  --samples 1..1000 --warmup 0..100 --incremental\n"
          << "  --report FILE --cells FILE --evidence-svg FILE\n"
          << "A frozen-source renderer benchmark, not live CEF or terminal throughput.\n";
      std::exit(0);
    }
    if (arg == "--incremental") { options.incremental = true; continue; }
    if (++i >= argc) throw std::invalid_argument("missing option value");
    const std::string_view value(argv[i]);
    if (arg == "--input") options.input = argv[i];
    else if (arg == "--report") options.report = argv[i];
    else if (arg == "--cells") options.cells = argv[i];
    else if (arg == "--evidence-svg") options.svg = argv[i];
    else if (arg == "--atlas-tsv") options.atlas_tsv = argv[i];
    else if (arg == "--columns") options.columns = Integer(value, 1, 4096);
    else if (arg == "--rows") options.rows = Integer(value, 1, 2048);
    else if (arg == "--samples") options.samples = Integer(value, 1, 1000);
    else if (arg == "--warmup") options.warmup = Integer(value, 0, 100);
    else if (arg == "--quality") options.quality = static_cast<unsigned>(Integer(value, 0, 2));
    else if (arg == "--glyph") {
      if (!TryParseGlyphMode(value, &options.mode)) throw std::invalid_argument("unknown glyph mode");
    } else if (arg == "--colors") {
      if (!TryParseColorMode(value, &options.colors)) throw std::invalid_argument("unknown colour mode");
    } else if (arg == "--fit") {
      if (!asciiomium::geometry::TryParseFitMode(value, &options.fit)) throw std::invalid_argument("unknown fit");
    } else if (arg == "--cell-aspect") {
      if (!asciiomium::geometry::TryParseCellAspect(value, &options.aspect)) throw std::invalid_argument("invalid cell aspect");
    } else if (arg == "--filter") {
      if (value == "nearest") options.filter = SamplingFilter::Nearest;
      else if (value == "box") options.filter = SamplingFilter::BoxAverage;
      else if (value == "linear-box") options.filter = SamplingFilter::LinearBox;
      else throw std::invalid_argument("unknown sampling filter");
    } else throw std::invalid_argument("unknown option");
  }
  if (options.input.empty()) throw std::invalid_argument("--input is required");
  if (static_cast<std::uint64_t>(options.columns) * options.rows > 250000)
    throw std::invalid_argument("probe output is limited to 250000 cells");
  if (options.mode == GlyphMode::Atlas && options.atlas_tsv.empty())
    throw std::invalid_argument("legacy atlas mode requires supplied measured masks");
  return options;
}

std::string Quote(std::string_view text) {
  std::ostringstream stream;
  stream << '"';
  for (const unsigned char c : text) {
    if (c == '"' || c == '\\') stream << '\\' << static_cast<char>(c);
    else if (c < 32) stream << "\\u" << std::hex << std::setw(4) << std::setfill('0') << unsigned(c) << std::dec;
    else stream << static_cast<char>(c);
  }
  stream << '"';
  return stream.str();
}

std::uint16_t U16(const std::vector<std::uint8_t>& bytes, std::size_t offset) {
  if (offset > bytes.size() || bytes.size() - offset < 2) throw std::runtime_error("truncated BMP header");
  return static_cast<std::uint16_t>(unsigned(bytes[offset]) | (unsigned(bytes[offset + 1]) << 8));
}
std::uint32_t U32(const std::vector<std::uint8_t>& bytes, std::size_t offset) {
  if (offset > bytes.size() || bytes.size() - offset < 4) throw std::runtime_error("truncated BMP header");
  return std::uint32_t(bytes[offset]) | (std::uint32_t(bytes[offset + 1]) << 8) |
         (std::uint32_t(bytes[offset + 2]) << 16) | (std::uint32_t(bytes[offset + 3]) << 24);
}

ImageBuffer LoadBmp32(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary | std::ios::ate);
  if (!input) throw std::runtime_error("cannot open BMP source");
  const auto length = input.tellg();
  constexpr std::uint64_t limit = 64u * 1024u * 1024u;
  if (length < 54 || static_cast<std::uint64_t>(length) > limit) throw std::runtime_error("unsafe BMP file size");
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
  input.seekg(0);
  input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  if (!input || U16(bytes, 0) != 0x4d42 || U32(bytes, 14) != 40 ||
      U16(bytes, 26) != 1 || U16(bytes, 28) != 32 || U32(bytes, 30) != 0)
    throw std::runtime_error("probe accepts only BITMAPINFOHEADER, 32-bit uncompressed BGRA BMP");
  // BMP dimensions are little-endian two's-complement fields. Decode the
  // sign bit and magnitude as unsigned wire data, and retain orientation
  // independently of the normalized positive allocation height.
  const std::uint32_t width_field = U32(bytes, 18);
  const std::uint32_t height_field = U32(bytes, 22);
  const bool top_down = (height_field & 0x80000000u) != 0;
  const std::uint32_t height_magnitude = top_down ? 0u - height_field : height_field;
  if (width_field < 1u || width_field > 16384u || height_magnitude < 1u ||
      height_magnitude > 16384u) throw std::runtime_error("unsafe BMP dimensions");
  const int width = static_cast<int>(width_field);
  const int height = static_cast<int>(height_magnitude);
  const std::uint64_t pixel_bytes = std::uint64_t(width) * std::uint64_t(height) * 4u;
  const auto offset = U32(bytes, 10);
  if (offset < 54 || offset > bytes.size() || pixel_bytes > limit ||
      pixel_bytes != bytes.size() - offset || U32(bytes, 2) != bytes.size() ||
      (U32(bytes, 34) != 0 && U32(bytes, 34) != pixel_bytes))
    throw std::runtime_error("BMP extent/inventory mismatch");
  std::vector<std::uint8_t> rgba(static_cast<std::size_t>(pixel_bytes));
  for (int y = 0; y < height; ++y) {
    const int source_y = top_down ? y : height - y - 1;
    for (int x = 0; x < width; ++x) {
      const auto src = offset + (static_cast<std::size_t>(source_y) * width + x) * 4u;
      const auto dst = (static_cast<std::size_t>(y) * width + x) * 4u;
      rgba[dst] = bytes[src + 2]; rgba[dst + 1] = bytes[src + 1];
      rgba[dst + 2] = bytes[src]; rgba[dst + 3] = bytes[src + 3];
    }
  }
  return ImageBuffer(width, height, std::move(rgba));
}

std::string PpmToken(std::istream& input) {
  std::string token;
  while (input >> token) {
    if (!token.empty() && token.front() == '#') { std::string ignored; std::getline(input, ignored); continue; }
    const auto comment = token.find('#');
    if (comment != std::string::npos) { std::string ignored; std::getline(input, ignored); token.resize(comment); }
    return token;
  }
  throw std::runtime_error("truncated PPM header");
}

ImageBuffer LoadSource(const std::filesystem::path& path) {
  if (std::filesystem::file_size(path) > 64u * 1024u * 1024u) throw std::runtime_error("source file exceeds 64 MiB");
  std::ifstream header(path, std::ios::binary);
  char magic[2]{};
  if (!header.read(magic, 2)) throw std::runtime_error("source is unreadable");
  if (magic[0] == 'B' && magic[1] == 'M') return LoadBmp32(path);
  if (magic[0] == 'P' && magic[1] == '3') {
    const int width = Integer(PpmToken(header), 1, 16384);
    const int height = Integer(PpmToken(header), 1, 16384);
    (void)Integer(PpmToken(header), 1, 65535);
    if (static_cast<std::uint64_t>(width) * height > 16u * 1024u * 1024u)
      throw std::runtime_error("PPM pixel buffer exceeds 64 MiB");
    return LoadPpmP3(path);
  }
  throw std::runtime_error("source must be validated BMP32 or PPM P3");
}

std::vector<GlyphMask> LoadMasks(const std::filesystem::path& path) {
  if (std::filesystem::file_size(path) > 512u * 1024u) throw std::runtime_error("calibration file too large");
  std::ifstream input(path);
  if (!input) throw std::runtime_error("cannot open calibration TSV");
  std::vector<GlyphMask> masks;
  std::string line;
  while (std::getline(input, line)) {
    if (line.empty() || line.front() == '#') continue;
    std::istringstream values(line);
    unsigned glyph = 0;
    if (!(values >> glyph) || !IsAdaptiveSingleCellGlyph(static_cast<char32_t>(glyph)))
      throw std::runtime_error("unsafe calibration glyph");
    GlyphMask mask; mask.glyph = static_cast<char32_t>(glyph);
    for (auto& alpha : mask.coverage) {
      unsigned value = 0;
      if (!(values >> value) || value > 255) throw std::runtime_error("calibration requires 32 coverage bytes");
      alpha = static_cast<std::uint8_t>(value);
    }
    std::string trailing;
    if (values >> trailing) throw std::runtime_error("trailing calibration data");
    masks.push_back(mask);
    if (masks.size() > kMaxAdaptiveGlyphs) throw std::runtime_error("too many calibration masks");
  }
  return masks;
}

std::ofstream Output(const std::filesystem::path& path) {
  if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path());
  std::ofstream output(path, std::ios::binary);
  if (!output) throw std::runtime_error("cannot create requested output");
  return output;
}

std::string Hex(std::uint64_t value) {
  std::ostringstream out;
  out << std::hex << std::setfill('0') << std::setw(16) << value;
  return out.str();
}

std::uint64_t SourceFingerprint(const ImageBuffer& image) {
  std::uint64_t value = 14695981039346656037ull;
  for (const auto byte : image.bytes()) { value ^= byte; value *= 1099511628211ull; }
  return value; // identity aid only; use independent SHA-256 for custody.
}

std::vector<GlyphMask> EvidenceMasks(const TerminalFrame& frame, const Options& options,
                                     const AdaptiveGlyphAtlas& adaptive, const GlyphAtlas* legacy) {
  if (IsAdaptiveGlyphMode(options.mode)) return adaptive.masks();
  if (options.mode == GlyphMode::Atlas) return legacy->masks();
  std::vector<char32_t> glyphs;
  for (const auto& cell : frame.cells()) glyphs.push_back(cell.glyph);
  std::sort(glyphs.begin(), glyphs.end());
  glyphs.erase(std::unique(glyphs.begin(), glyphs.end()), glyphs.end());
  std::vector<GlyphMask> masks;
  constexpr std::array<unsigned, 8> dots{1, 8, 2, 16, 4, 32, 64, 128};
  for (const auto glyph : glyphs) {
    if (const auto* block = AdaptiveFallbackAtlas().Find(glyph)) { masks.push_back(*block); continue; }
    if (options.mode != GlyphMode::Braille || glyph < 0x2800 || glyph > 0x28ff)
      throw std::runtime_error("unrecognised evidence glyph");
    GlyphMask mask; mask.glyph = glyph;
    const unsigned bits = static_cast<unsigned>(glyph - 0x2800);
    for (int y = 0; y < 8; ++y) for (int x = 0; x < 4; ++x)
      mask.coverage[static_cast<std::size_t>(y * 4 + x)] = (bits & dots[static_cast<std::size_t>((y / 2) * 2 + x / 2)]) ? 255 : 0;
    masks.push_back(mask);
  }
  return masks;
}

std::uint64_t MaskFingerprint(const std::vector<GlyphMask>& masks) {
  std::uint64_t value = 14695981039346656037ull;
  for (const auto& mask : masks) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
      value ^= static_cast<std::uint8_t>(static_cast<std::uint32_t>(mask.glyph) >> shift);
      value *= 1099511628211ull;
    }
    for (const auto alpha : mask.coverage) { value ^= alpha; value *= 1099511628211ull; }
  }
  return value;
}

const GlyphMask& MaskFor(const std::vector<GlyphMask>& masks, char32_t glyph) {
  const auto it = std::find_if(masks.begin(), masks.end(), [&](const auto& mask) { return mask.glyph == glyph; });
  if (it == masks.end()) throw std::runtime_error("missing evidence mask");
  return *it;
}

void CellsJson(const std::filesystem::path& path, const TerminalFrame& frame,
               const std::vector<GlyphMask>& masks, std::string_view coverage, std::string_view encoder) {
  auto out = Output(path);
  out << "{\"schema\":\"asciiomium-cells-v1\",\"columns\":" << frame.columns()
      << ",\"rows\":" << frame.rows() << ",\"cell_width\":4,\"cell_height\":8,\"coverage\":"
      << Quote(coverage) << ",\"mask_model\":" << Quote(coverage) << ",\"glyph_encoder\":" << Quote(encoder) << ",\"masks\":[";
  bool comma = false;
  for (const auto& mask : masks) {
    if (comma) out << ',';
    comma = true; out << '[' << static_cast<std::uint32_t>(mask.glyph);
    for (auto alpha : mask.coverage) out << ',' << unsigned(alpha);
    out << ']';
  }
  out << "],\"cells\":[";
  comma = false;
  for (const auto& c : frame.cells()) {
    if (comma) out << ',';
    comma = true;
    out << '[' << static_cast<std::uint32_t>(c.glyph) << ','
        << unsigned(c.foreground.rgb.r) << ',' << unsigned(c.foreground.rgb.g) << ',' << unsigned(c.foreground.rgb.b) << ','
        << unsigned(c.background.rgb.r) << ',' << unsigned(c.background.rgb.g) << ',' << unsigned(c.background.rgb.b) << ','
        << (c.foreground.is_indexed() ? int(c.foreground.index) : -1) << ','
        << (c.background.is_indexed() ? int(c.background.index) : -1) << ']';
  }
  out << "]}\n";
  if (!out) throw std::runtime_error("cell export failed");
}

void Svg(const std::filesystem::path& path, const TerminalFrame& frame, const std::vector<GlyphMask>& masks) {
  auto out = Output(path);
  out << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " << frame.columns() * 4 << ' ' << frame.rows() * 8
      << "\" shape-rendering=\"crispEdges\"><title>Logical coverage reconstruction; not a physical terminal capture</title>\n";
  for (int row = 0; row < frame.rows(); ++row) for (int col = 0; col < frame.columns(); ++col) {
    const auto& cell = frame.at(col, row);
    const auto& mask = MaskFor(masks, cell.glyph);
    for (int y = 0; y < 8; ++y) for (int x = 0; x < 4; ++x) {
      const auto rgb = BlendCoverage(cell.foreground.rgb, cell.background.rgb, mask.coverage[static_cast<std::size_t>(y * 4 + x)]);
      out << "<rect x=\"" << col * 4 + x << "\" y=\"" << row * 8 + y << "\" width=\"1\" height=\"1\" fill=\"rgb("
          << unsigned(rgb.r) << ',' << unsigned(rgb.g) << ',' << unsigned(rgb.b) << ")\"/>\n";
    }
  }
  out << "</svg>\n";
  if (!out) throw std::runtime_error("SVG export failed");
}

std::optional<double> ProcessCpuMilliseconds() {
#ifdef _WIN32
  // MSVC clock() measures elapsed wall time, not CPU time. Use the process
  // kernel+user FILETIME counters, each in 100 ns units.
  FILETIME created{}, exited{}, kernel{}, user{};
  if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return std::nullopt;
  const auto ticks = [](const FILETIME& time) {
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
  };
  return static_cast<double>(ticks(kernel) + ticks(user)) / 10000.0;
#else
  const auto value = std::clock();
  if (value == std::clock_t{-1}) return std::nullopt;
  return 1000.0 * static_cast<double>(value) / CLOCKS_PER_SEC;
#endif
}

double Milliseconds(Clock::duration value) { return std::chrono::duration<double, std::milli>(value).count(); }
double Percentile(std::vector<double> values, double percentile) {
  std::sort(values.begin(), values.end());
  const auto rank = static_cast<std::size_t>(std::ceil(percentile * values.size()));
  return values[std::min(values.size() - 1, std::max(std::size_t{1}, rank) - 1)];
}

int Run(const Options& options) {
  const auto load_start = Clock::now();
  const auto image = LoadSource(options.input);
  const auto source_load_ms = Milliseconds(Clock::now() - load_start);
  std::optional<AdaptiveGlyphAtlas> measured;
  std::optional<GlyphAtlas> legacy;
  if (!options.atlas_tsv.empty()) {
    auto masks = LoadMasks(options.atlas_tsv);
    measured.emplace(masks);
    if (options.mode == GlyphMode::Atlas) {
      std::erase_if(masks, [](const auto& m) { return m.glyph < 32 || m.glyph > 126; });
      legacy.emplace(std::move(masks));
    }
  }
  const auto& atlas = measured ? *measured : AdaptiveFallbackAtlas();
  const auto transform = ViewportTransform::Create({options.columns, options.rows, 0,
      image.width(), image.height(), options.aspect, options.fit});
  ModeQuantizer quantizer(options.colors);
  RenderConfig config;
  config.filter = options.filter; config.quantizer = &quantizer;
  config.adaptive_quality = options.quality; config.adaptive_atlas = measured ? &*measured : nullptr;
  config.atlas = legacy ? &*legacy : nullptr;
  IncrementalGlyphRenderer cache;
  const auto render = [&] {
    return options.incremental ? cache.Render(image.view(), transform, options.mode, config)
                               : RenderGlyphs(image.view(), transform, options.mode, config);
  };
  TerminalFrame frame;
  for (int i = 0; i < options.warmup; ++i) frame = render();
  std::vector<double> elapsed; elapsed.reserve(static_cast<std::size_t>(options.samples));
  std::uint64_t reused = 0, sampled = 0;
  const auto cpu_start = ProcessCpuMilliseconds();
  const auto wall_start = Clock::now();
  for (int i = 0; i < options.samples; ++i) {
    const auto start = Clock::now();
    frame = render();
    elapsed.push_back(Milliseconds(Clock::now() - start));
    if (options.incremental) { reused += cache.stats().reused_cells; sampled += cache.stats().sampled_cells; }
    else sampled += frame.size();
  }
  const double wall_ms = Milliseconds(Clock::now() - wall_start);
  const auto cpu_finish = ProcessCpuMilliseconds();
  // This oracle is outside both renderer-sample and process-CPU intervals.
  // Adaptive output is compared with unpruned full per-pixel scoring of the
  // exact same bounded candidate set, source, masks and sampling policy.
  auto reference_config = config;
  reference_config.adaptive_reference = IsAdaptiveGlyphMode(options.mode);
  const auto reference = RenderGlyphs(image.view(), transform, options.mode, reference_config);
  if (frame != reference) throw std::runtime_error("frozen-source full-reference inequality");
  const auto masks = EvidenceMasks(frame, options, atlas, legacy ? &*legacy : nullptr);
  const std::string coverage = IsAdaptiveGlyphMode(options.mode)
      ? measured ? "supplied-grayscale-calibration-v1" : "geometric-block-fallback-v1"
      : options.mode == GlyphMode::Atlas ? "supplied-grayscale-calibration-v1" : "legacy-ideal-spatial-v1";
  if (!options.cells.empty()) CellsJson(options.cells, frame, masks, coverage, GlyphModeName(options.mode));
  if (!options.svg.empty()) Svg(options.svg, frame, masks);
  std::array<std::uint64_t, 5> families{};
  for (const auto& cell : frame.cells()) ++families[static_cast<std::size_t>(AdaptiveFamily(cell.glyph))];
  const auto budget = IsAdaptiveGlyphMode(options.mode)
      ? AdaptiveBudget(AdaptiveStyleForMode(options.mode), options.quality) : AdaptiveCandidateBudget{};
  double sum = 0;
  for (double value : elapsed) sum += value;
  const char* filter = options.filter == SamplingFilter::Nearest ? "nearest" : options.filter == SamplingFilter::LinearBox ? "linear-box" : "box";
  std::ostringstream out;
  out << std::setprecision(12)
      << "{\"schema\":\"asciiomium-adaptive-native-probe-v1\",\"source_revision\":" << Quote(ASCIIOMIUM_SOURCE_REVISION)
      << ",\"source_tree\":" << Quote(ASCIIOMIUM_SOURCE_TREE)
      << ",\"source_identity_available\":" << (ASCIIOMIUM_SOURCE_IDENTITY_AVAILABLE ? "true" : "false")
      << ",\"source_dirty\":" << (ASCIIOMIUM_SOURCE_DIRTY ? "true" : "false")
      << ",\"scope\":\"frozen-source renderer only; no CEF acquisition, scheduling, VT encoding, terminal writes or physical FPS\""
      << ",\"input\":" << Quote(options.input.filename().string())
      << ",\"source_width\":" << image.width() << ",\"source_height\":" << image.height()
      << ",\"rgba_fnv1a64\":" << Quote(Hex(SourceFingerprint(image))) << ",\"source_load_ms\":" << source_load_ms
      << ",\"columns\":" << options.columns << ",\"rows\":" << options.rows
      << ",\"encoder\":" << Quote(GlyphModeName(options.mode)) << ",\"quality\":" << options.quality
      << ",\"filter\":" << Quote(filter) << ",\"colors\":" << Quote(ColorModeName(options.colors))
      << ",\"fit\":" << Quote(asciiomium::geometry::FitModeName(options.fit)) << ",\"cell_aspect\":" << options.aspect
      << ",\"coverage\":" << Quote(coverage) << ",\"mask_fingerprint\":" << Quote(Hex(MaskFingerprint(masks)))
      << ",\"incremental\":" << (options.incremental ? "true" : "false") << ",\"warmup_frames\":" << options.warmup
      << ",\"samples\":" << elapsed.size() << ",\"wall_ms\":" << wall_ms << ",\"process_cpu_ms\":";
  if (!cpu_start || !cpu_finish || *cpu_finish < *cpu_start) out << "null";
  else out << *cpu_finish - *cpu_start;
  out << ",\"average_ms\":" << sum / elapsed.size() << ",\"p50_ms\":" << Percentile(elapsed, 0.5)
      << ",\"p95_ms\":" << Percentile(elapsed, 0.95) << ",\"p99_ms\":" << Percentile(elapsed, 0.99)
      << ",\"equivalent_renderer_fps\":" << 1000.0 * elapsed.size() / sum
      << ",\"sampled_cells\":" << sampled << ",\"reused_cells\":" << reused
      << ",\"final_full_reference_equal\":true,\"full_reference_kind\":"
      << Quote(IsAdaptiveGlyphMode(options.mode) ? "unpruned-adaptive-fit-v1" : "legacy-full-render")
      << ",\"working_set_bytes\":null"
      << ",\"candidate_budget\":{\"blocks\":" << budget.blocks << ",\"braille\":" << budget.braille << ",\"printable\":" << budget.printable << "}"
      << ",\"final_glyph_families\":{\"unsupported\":" << families[0] << ",\"flat\":" << families[1]
      << ",\"block\":" << families[2] << ",\"braille\":" << families[3] << ",\"printable\":" << families[4] << "}"
      << ",\"renderer_samples_ms\":[";
  for (std::size_t i = 0; i < elapsed.size(); ++i) { if (i) out << ','; out << elapsed[i]; }
  out << "]}\n";
  if (!options.report.empty()) { auto file = Output(options.report); file << out.str(); if (!file) throw std::runtime_error("report write failed"); }
  std::cout << out.str();
  return 0;
}
}  // namespace

int main(int argc, char** argv) {
  try { return Run(Parse(argc, argv)); }
  catch (const std::exception& error) { std::cerr << "adaptive native probe failed: " << error.what() << '\n'; return 1; }
}
