# Controlled photographic fixture

This additive fixture supplies an actual photograph alongside the preserved
synthetic raster controls. It does not replace or alter the earlier fixture
bytes. All image data is embedded in photograph.html; the page requires no
network resource.

## Original image and permission

The source is the NASA portrait of astronaut Eileen Collins distributed as
[skimage/data/astronaut.png in scikit-image v0.19.3](https://github.com/scikit-image/scikit-image/blob/v0.19.3/skimage/data/astronaut.png).
The official [scikit-image dataset documentation](https://scikit-image.org/docs/0.21.x/api/skimage.data.html#skimage.data.astronaut)
identifies the NASA Great Images source and states that the image is public
domain with no known copyright restrictions. The fixture credits NASA and
scikit-image; it does not imply their endorsement.

| Original asset authority | Value |
| --- | --- |
| Dimensions | 512 × 512 RGB pixels |
| Byte length | 791,555 |
| Upstream Git blob | 834cda0012478c5edc8d43bade96d315dedeaab4 |
| SHA-256 | 88431cd9653ccd539741b555fb0a46b61558b301d4110412b5bc28b5e3ea6cb5 |

The embedded PNG is an exact byte copy of that asset. The page displays a
resized full portrait and a CSS crop from the same image. A local button changes
the presentation; the initial state is static and accepts the existing freeze
query. No image-generation model or prerecorded webpage capture supplies these
source pixels. CEF still loads the HTML, decodes the PNG and paints the live page.

## Qualification scope

The original six-scene comparison protocol is preserved. This seventh scene
adds photographic hair, fabric, skin and tonal variation before final candidate
selection. It uses the same seven renderer variants and three grids, plus explicit
structural-fallback detail and motion controls, since these are the new modes'
default policies when font identity is unknown. A separate matched set at
120 × 40 uses true colour, linear-light box sampling and quality 2 for all nine
variants; it is explicitly identified as a different configuration.

The fixture verifier independently decodes its one literal PNG data URI and
checks the original byte length and SHA-256. The fixture manifest binds the
complete HTML. Native rendering consumes a single real CEF capture for all
variants in a configuration. Physical terminal appearance remains an owner gate.

For a controlled interactive evaluation from the extracted package:

    .\asciiomium_live.exe --private --fixture photograph --render-profile detail --filter linear-box

Use the ordinary render controls to compare reference, adaptive and motion
policies on the live page. Search budget is not a guaranteed readability ranking.
Explicit font calibration remains experimental; inspect its actual coverage and
texture before preferring it over the structural fallback.
