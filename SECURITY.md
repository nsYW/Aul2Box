# Security Policy

## Supported Versions

Security fixes are released for the latest minor release line of Aul2Box for AviUtl ExEdit2 (AviUtl2):

| Version | Supported |
|---|---|
| `2.1.x` | Yes |
| `2.0.x` | Security backports on a best-effort basis |
| `< 2.0.0` | No |

---

## Attack Surface & Hardening Posture

Aul2Box includes native C++20 parsers for untrusted media/asset files (`.exr`, `.hdr`, `.pfm`, `.glb`/`.gltf`, `.obj`/`.mtl`, `.pmd`/`.pmx`, `.svg`, Lottie `.json`, `.vmd`, `.cube` 3D LUTs) as well as optional runtime probing of local ONNX Runtime / DirectML libraries.

Every official release binary is built cleanly in CI with:
- **Memory & Control-Flow Hardening**: `/GS` (stack cookies), `/sdl` (SDL security checks), `/guard:cf` + `/GUARD:CF` (Control Flow Guard), `/CETCOMPAT` (Intel CET Shadow Stack compatibility), `/DYNAMICBASE /HIGHENTROPYVA` (64-bit ASLR), and `/NXCOMPAT` (DEP).
- **Minimal Trusted Computing Base**: Static CRT (`/MT`), Windows system DLLs only in the Import Address Table, explicit `LOAD_LIBRARY_SEARCH_SYSTEM32` for optional Windows system DLLs, zero binary hooks/injection, and zero telemetry or outbound network calls.
- **Parser Fuzz Regression**: All native parsers enforce strict bounds checks, allocation caps, integer-overflow guards, and malformed-input fuzz tests in CTest.
- **Verifiable Releases**: Official `.au2pkg.zip` installers are built directly from tagged commits by GitHub Actions and distributed alongside `SHA256SUMS.txt`.

---

## Reporting a Vulnerability

**Please do not report security vulnerabilities in public GitHub Issues.**

If you discover a memory-safety issue, crash-on-malformed-asset bug (`.exr`, `.glb`, `.svg`, `.json`, `.pmd`/`.pmx`, `.vmd`, etc.), DLL hijacking vector, or privilege/path-traversal issue in Aul2Box or its packaging/installer scripts:

1. Use **GitHub Private Vulnerability Reporting** on this repository (`Security` tab -> `Report a vulnerability`), or contact the maintainer directly via GitHub.
2. Include:
   - Affected Aul2Box version and component (`.aux2` / `.mod2` / Script2 / installer).
   - AviUtl2 version and OS build.
   - Minimal proof-of-concept file or reproduction steps (and crash dump / log excerpt if available).
3. You can expect an acknowledgment within **72 hours** and coordinated disclosure once a fix and verified release build are available.
