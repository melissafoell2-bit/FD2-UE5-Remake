# Third-Party Notices

This repository (`FD2-UE5-Remake` / Dragon Swords) contains original C++ source code, Unreal Engine configuration files, and documentation licensed under the [MIT License](LICENSE).

It builds against or integrates with the following third-party technologies and open-source components (none of their proprietary binaries or SDKs are redistributed in this Git repository):

1. **Unreal Engine 5.8** — © Epic Games, Inc. Used under the Unreal Engine EULA.
2. **Opus Audio Codec (`libOpus`)** — © Xiph.Org Foundation and contributors. Linked from Unreal Engine's built-in third-party library under the BSD 3-Clause License for 48 kHz OggOpus BGM decoding.
3. **FreeType** — Portions of compiled builds use the FreeType Project (http://www.freetype.org) bundled with Unreal Engine.
4. **Optional Platform Upscaling / Latency SDKs (Compiled Release Builds Only)**:
   - **Apple Metal / MetalFX** — Weak-linked system frameworks on macOS Apple Silicon.
   - **NVIDIA DLSS / Streamline / Reflex** — Official NVIDIA SDK plugins (not included in this Git repository; obtain from NVIDIA Developer if building Windows with DLSS).
   - **AMD FidelityFX™ Super Resolution (FSR) / Anti-Lag 2** — Official AMD GPUOpen plugins (not included in this Git repository; obtain from AMD GPUOpen if building Windows with FSR).
