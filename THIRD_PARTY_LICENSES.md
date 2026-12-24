# Third-Party Licenses & Notices

Aul2Box itself is licensed under the [MIT License](LICENSE).

All 10 native C++20 binaries (`aul2box_core.mod2` and the 9 `.aux2` plugins) use **clean-room, zero-external-IAT C++20 implementations** for binary format parsing (`.exr`, `.hdr`, `.pfm`, `.glb`/`.gltf`, `.obj`/`.mtl`, `.pmd`/`.pmx`, `.svg`, Lottie `.json`, `.vmd`, `.cube` 3D LUTs) and geometry/DSP kernels, linking strictly against Windows system DLLs and the static MSVC runtime (`/MT`).

Below are the third-party software components vendored in this repository or referenced via official C-ABI contracts, along with algorithmic attributions.

---

## 1. Vendored Third-Party Software

### AviUtl ExEdit2 Plugin SDK (`ThirdParty/aviutl2_sdk/`)

- **Author / Copyright**: Copyright (c) 2025 Kenkun
- **License**: MIT License (verbatim copy preserved at [`ThirdParty/aviutl2_sdk/license.txt`](ThirdParty/aviutl2_sdk/license.txt))
- **Files**: `cache2.h`, `config2.h`, `filter2.h`, `input2.h`, `logger2.h`, `module2.h`, `output2.h`, `plugin2.h`, `aviutl2_plugin_sdk.txt`, `credits.txt`, `license.txt`, and official SDK sample sources.

```text
MIT License

Copyright (c) 2025 Kenkun

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```

### DirectXMath (Referenced by AviUtl ExEdit2 Plugin SDK)

- **Author / Copyright**: Copyright (c) Microsoft Corporation
- **License**: MIT License (verbatim copy preserved at [`ThirdParty/aviutl2_sdk/credits.txt`](ThirdParty/aviutl2_sdk/credits.txt))
- **Usage**: Forward-declared (`DirectX::XMMATRIX`) in `ThirdParty/aviutl2_sdk/filter2.h` and bundled with the Windows 10/11 SDK.

---

## 2. Optional Runtime Dynamic C-ABI Interfaces (Not Vendored)

Aul2Box does **not** statically link or bundle the following runtimes; when optionally present on a user's machine, `SmartFX.aux2` probes their public C-ABI entry points dynamically at runtime:

- **ONNX Runtime** (MIT License, Microsoft Corporation) — optional local `.onnx` inference execution when the user provides an ONNX model and runtime DLL.
- **DirectML** (Microsoft Windows / Redistributable) — optional GPU execution provider paired with ONNX Runtime.
- **Windows System Components** (`d3d11.dll`, `dxgi.dll`, `d3dcompiler_47.dll`, `dwrite.dll`, `d2d1.dll`, `windowscodecs.dll`, etc.) — loaded strictly via `LOAD_LIBRARY_SEARCH_SYSTEM32` or standard Windows system import tables.

---

## 3. Clean-Room Parsers & Published Algorithm Attributions

Aul2Box implements its geometry, color science, image/video, and DSP pipelines from published specifications and open research papers without vendoring external third-party source trees (no `tinygltf`, `tinyobjloader`, `OpenEXR`, or `earcut.hpp` code is copied):

| Domain | Published Specification / Research Reference |
|---|---|
| **Color Science & Tone Mapping** | Björn Ottosson — *Oklab / Oklch* perceptual color space; Troy Sobotka — *AgX* inset/outset display transform; Khronos Group — *Khronos PBR Neutral* tone mapper; Academy Color Encoding System — *ACES 2.0* & cinema Log IDTs; ITU-R BT.709 / BT.2020 / PQ (ST 2084) / HLG |
| **Rendering & Post-Processing** | Alexander Sannikov — *2D Radiance Cascades* global illumination; Jorge Jimenez — *Dual Kawase / 13-Tap 6-Mip Bloom* & *Interleaved Gradient Noise*; NVIDIA — *Spatiotemporal Blue Noise (STBN)* & *SVGF* spatiotemporal variance-guided filtering; Intel — *XeGTAO* ground-truth ambient occlusion; AMD — *FidelityFX Contrast Adaptive Sharpening (CAS)*; bloc97 — *Anime4K-v4* perceptual upscaling; Burt & Adelson — *Laplacian Pyramid Blending* |
| **Geometry, Physics & Typography** | Jonathan Richard Shewchuk — *Adaptive Precision Floating-Point Arithmetic and Fast Robust Geometric Predicates*; Mapbox *Earcut* ear-clipping triangulation algorithm; Viktor Chlumský — *Multi-Channel Signed Distance Field (MTSDF)* typography; Wang et al. — *Double-Reflection Rotation-Minimizing (Bishop) Frames*; Bertolazzi & Frego — *G1 Clothoid Fitting*; Stomakhin et al. / Klar et al. — *MLS-MPM* & Drucker-Prager continuum mechanics; Martin Roberts — *R2* quasi-random low-discrepancy sequences |
| **Audio DSP & Loudness** | ITU-R BS.1770-4 — *Algorithms to measure audio programme loudness and true-peak audio level*; Linkwitz-Riley 4th-order (`LR4`) phase-coherent crossover; Hadamard Feedback Delay Network (FDN) reverberation; Verhelst & Roelands — *WSOLA* time-scale modification |
| **Container & Asset Formats** | Khronos *glTF 2.0 / GLB*; Wavefront *OBJ / MTL*; ILM *OpenEXR* (clean-room scanline reader/writer + zlib inflate/deflate); Radiance *RGBE (.hdr)*; *PFM*; *W3C SVG 1.1/2* path/paint subset; *Lottie JSON* schema; *PMD / PMX / VMD* specifications; Adobe *.cube* 3D LUT format |

---

## 4. Development & CI Tooling (Not Shipped in Runtime Plugins)

- **Python 3** (PSF License) — build verification, packaging, and sync tooling under `Tools/`.
- **`pefile`** (MIT License, Ero Carrera) — optional development-time PE hardening inspection used by `Tools/perfopt_cli.py audit-binaries` in CI.
