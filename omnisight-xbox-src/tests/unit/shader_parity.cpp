// shaders/common.hlsli is a hand transcription of src/render/shading.h. These
// tests read the HLSL as text and fail when a constant, the thermal ramp or a
// struct layout has drifted from the C++ the reference renderer runs.
#include <cstdlib>
#include <regex>
#include <string>

#include "check.h"
#include "core/fileio.h"
#include "render/scene.h"
#include "render/shading.h"

using namespace omni;

namespace {

std::string hlsl(const char* file) {
  std::string text;
  readFile(std::string(OMNISIGHT_SHADERS_DIR) + "/" + file, &text);
  return text;
}

double constant(const std::string& source, const char* name) {
  const std::regex pattern(std::string("static const float ") + name + R"(\s*=\s*([-0-9.eE]+)\s*;)");
  std::smatch match;
  if (!std::regex_search(source, match, pattern)) return NAN;
  return std::strtod(match[1].str().c_str(), nullptr);
}

}  // namespace

TEST(hlsl_constants_match_the_reference_shading) {
  const std::string common = hlsl("common.hlsli");
  CHECK(!common.empty());
  CHECK_NEAR(constant(common, "kEarthRadius"), shading::kEarthRadius, 0.5);
  CHECK_NEAR(constant(common, "kHaloScaleHeight"), shading::kHaloScaleHeight, 0.5);
  CHECK_NEAR(constant(common, "kHaloStrength"), shading::kHaloStrength, 1e-6);
  CHECK_NEAR(constant(common, "kRimPower"), shading::kRimPower, 1e-6);
  CHECK_NEAR(constant(common, "kRimStrength"), shading::kRimStrength, 1e-6);
}

TEST(hlsl_thermal_ramp_matches_the_reference) {
  const std::string common = hlsl("common.hlsli");
  const size_t at = common.find("kThermalRamp[6]");
  CHECK(at != std::string::npos);
  if (at == std::string::npos) return;
  const std::string block = common.substr(at, common.find("};", at) - at);
  // The ramp as the C++ produces it: sample the function at the six knots.
  std::vector<double> expected;
  for (int i = 0; i < 6; ++i) {
    // Luminance that lands exactly on knot i: lum * 1.15 * 5 = i.
    const float lum = static_cast<float>(i) / 5.0f / 1.15f;
    float r = lum, g = lum, b = lum;
    shading::grade(2, 0.5f, 0.5f, 0.0f, 1080.0f, &r, &g, &b);
    expected.insert(expected.end(), {r, g, b});
  }
  const std::regex number(R"(float3\(\s*([-0-9.]+)\s*,\s*([-0-9.]+)\s*,\s*([-0-9.]+)\s*\))");
  std::vector<double> found;
  for (std::sregex_iterator it(block.begin(), block.end(), number), end; it != end; ++it) {
    for (int k = 1; k <= 3; ++k) found.push_back(std::strtod((*it)[k].str().c_str(), nullptr));
  }
  CHECK_EQ(found.size(), 18u);
  if (found.size() != 18) return;
  for (size_t i = 0; i < 18; ++i) CHECK_NEAR(found[i], expected[i], 2e-3);
}

TEST(hlsl_grade_uses_the_same_coefficients) {
  // The style formulas are short; pin the numbers that define each look.
  const std::string common = hlsl("common.hlsli");
  for (const char* needle : {"float3(0.299, 0.587, 0.114)", "pow(lum, 0.8) * 1.35", "0.86 + 0.14 * sin(", "time * 20.0",
                             "float3(k * 0.16, k, k * 0.22)", "lum * 1.15", "(lum - 0.5) * 1.6 + 0.5", "1.0 - 0.9 * dot(d, d)"}) {
    CHECK_MSG(common.find(needle) != std::string::npos, needle);
  }
  // And the C++ side really computes with those numbers.
  float r = 0.5f, g = 0.5f, b = 0.5f;
  shading::grade(3, 0.5f, 0.5f, 0, 1080, &r, &g, &b);
  CHECK_NEAR(r, 0.5, 1e-6);  // mid grey stays mid grey at the centre in noir
  r = g = b = 0.25f;
  shading::grade(1, 0.5f, 0.5f, 0, 1080, &r, &g, &b);
  CHECK(g > r * 5 && g > b * 4);
  CHECK_NEAR(shading::luminance(1, 0, 0), 0.299, 1e-6);
}

TEST(every_pass_has_a_shader_and_the_documented_inputs) {
  // Input semantics the Direct3D 12 input layouts name (src/render/d3d12/d3d12_renderer.cpp).
  struct Expect {
    const char* file;
    std::vector<const char*> semantics;
  };
  const Expect passes[] = {
      {"background.hlsl", {"SV_VertexID"}},
      {"globe.hlsl", {": POSITION", ": TEXCOORD0"}},
      {"lines.hlsl", {": POSITION0", ": POSITION1", ": COLOR0", ": COLOR1", ": WIDTH"}},
      {"sprites.hlsl", {": POSITION", ": SIZE", ": ROTATION", ": TEXCOORD0", ": COLOR0"}},
      {"grade.hlsl", {"SV_VertexID"}},
      {"ui.hlsl", {": POSITION", ": TEXCOORD0", ": COLOR0"}},
  };
  for (const Expect& pass : passes) {
    const std::string source = hlsl(pass.file);
    CHECK_MSG(source.find("VSMain") != std::string::npos && source.find("PSMain") != std::string::npos, pass.file);
    for (const char* semantic : pass.semantics) CHECK_MSG(source.find(semantic) != std::string::npos, std::string(pass.file) + " " + semantic);
  }
  // Vertex structs the layouts assume.
  CHECK_EQ(sizeof(GlobeVertex), 20u);
  CHECK_EQ(sizeof(UiVertex), 20u);
  CHECK_EQ(static_cast<int>(VisualStyle::Count), 4);
}
