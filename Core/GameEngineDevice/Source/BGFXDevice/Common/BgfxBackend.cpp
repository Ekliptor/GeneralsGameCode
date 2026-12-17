/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include <Precompiled/CppMacros.h>
#include "BGFXDevice/Common/BgfxBackend.h"
#include "BGFXDevice/Common/BgfxScreenshotCallback.h"
#if defined(__APPLE__)
#include "BGFXDevice/Common/BgfxMacOSLayer.h"
// Cached NSWindow handle so End_Scene can re-probe the layer at render
// time without threading it through IRenderBackend. Non-null between
// Init and Shutdown.
static void* s_cached_nwh = nullptr;
#elif defined(__linux__) && defined(RTS_PLATFORM_SDL)
#include "SDLDevice/Common/SDLGlobals.h"
#endif
#include "WW3D2/RenderBackendRuntime.h"
#include "vector4.h"

#include <bgfx/bgfx.h>
// The shader-compile pipeline (see ../CMakeLists.txt) only emits the profiles
// bgfxToolUtils.cmake selects for this platform — metal/glsl/essl on macOS,
// glsl/essl on Linux. Disable SPIRV, WGSL, and (on non-Windows) DXBC/DXIL so
// BGFX_EMBEDDED_SHADER only references headers we actually generate.
#define BGFX_PLATFORM_SUPPORTS_SPIRV 0
#define BGFX_PLATFORM_SUPPORTS_WGSL  0
#define BGFX_PLATFORM_SUPPORTS_DXIL  0
#if !defined(_WIN32)
#define BGFX_PLATFORM_SUPPORTS_DXBC  0
#endif
#include <bgfx/embedded_shader.h>
#include <bgfx/platform.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

// Phase 5e — embedded shader bytes produced at build time by shaderc via the
// bgfx_compile_shaders(AS_HEADERS) helper. One header per (shader, profile)
// pair, each declaring a byte array named `<shader>_<profile_ext>` (e.g.
// `vs_triangle_mtl`, `fs_triangle_glsl`). BGFX_EMBEDDED_SHADER picks the
// array matching the runtime renderer type. The set of profiles compiled is
// platform-driven by bgfxToolUtils.cmake — on macOS: metal, glsl, essl;
// on Linux: glsl, essl; on Windows: dx11, glsl, essl.
#if defined(__APPLE__)
#include <vs_triangle/metal/vs_triangle.sc.bin.h>
#include <fs_triangle/metal/fs_triangle.sc.bin.h>
#include <vs_solid/metal/vs_solid.sc.bin.h>
#include <fs_solid/metal/fs_solid.sc.bin.h>
#include <vs_vcolor/metal/vs_vcolor.sc.bin.h>
#include <fs_vcolor/metal/fs_vcolor.sc.bin.h>
#include <vs_tex_lit/metal/vs_tex_lit.sc.bin.h>
#include <fs_tex_lit/metal/fs_tex_lit.sc.bin.h>
#include <vs_tex2/metal/vs_tex2.sc.bin.h>
#include <fs_tex2/metal/fs_tex2.sc.bin.h>
#include <vs_tex_mlit/metal/vs_tex_mlit.sc.bin.h>
#include <fs_tex_mlit/metal/fs_tex_mlit.sc.bin.h>
#include <vs_terrain/metal/vs_terrain.sc.bin.h>
#include <fs_terrain/metal/fs_terrain.sc.bin.h>
#elif defined(_WIN32)
#include <vs_triangle/dx11/vs_triangle.sc.bin.h>
#include <fs_triangle/dx11/fs_triangle.sc.bin.h>
#include <vs_solid/dx11/vs_solid.sc.bin.h>
#include <fs_solid/dx11/fs_solid.sc.bin.h>
#include <vs_vcolor/dx11/vs_vcolor.sc.bin.h>
#include <fs_vcolor/dx11/fs_vcolor.sc.bin.h>
#include <vs_tex_lit/dx11/vs_tex_lit.sc.bin.h>
#include <fs_tex_lit/dx11/fs_tex_lit.sc.bin.h>
#include <vs_tex2/dx11/vs_tex2.sc.bin.h>
#include <fs_tex2/dx11/fs_tex2.sc.bin.h>
#include <vs_tex_mlit/dx11/vs_tex_mlit.sc.bin.h>
#include <fs_tex_mlit/dx11/fs_tex_mlit.sc.bin.h>
#include <vs_terrain/dx11/vs_terrain.sc.bin.h>
#include <fs_terrain/dx11/fs_terrain.sc.bin.h>
#endif

#include <vs_triangle/glsl/vs_triangle.sc.bin.h>
#include <vs_triangle/essl/vs_triangle.sc.bin.h>
#include <fs_triangle/glsl/fs_triangle.sc.bin.h>
#include <fs_triangle/essl/fs_triangle.sc.bin.h>

// Phase 5f uber-shader permutations.
#include <vs_solid/glsl/vs_solid.sc.bin.h>
#include <vs_solid/essl/vs_solid.sc.bin.h>
#include <fs_solid/glsl/fs_solid.sc.bin.h>
#include <fs_solid/essl/fs_solid.sc.bin.h>
#include <vs_vcolor/glsl/vs_vcolor.sc.bin.h>
#include <vs_vcolor/essl/vs_vcolor.sc.bin.h>
#include <fs_vcolor/glsl/fs_vcolor.sc.bin.h>
#include <fs_vcolor/essl/fs_vcolor.sc.bin.h>
#include <vs_tex_lit/glsl/vs_tex_lit.sc.bin.h>
#include <vs_tex_lit/essl/vs_tex_lit.sc.bin.h>
#include <fs_tex_lit/glsl/fs_tex_lit.sc.bin.h>
#include <fs_tex_lit/essl/fs_tex_lit.sc.bin.h>

// Phase 5k multi-stage modulate pair.
#include <vs_tex2/glsl/vs_tex2.sc.bin.h>
#include <vs_tex2/essl/vs_tex2.sc.bin.h>
#include <fs_tex2/glsl/fs_tex2.sc.bin.h>
#include <fs_tex2/essl/fs_tex2.sc.bin.h>

// Phase 5l 4-slot directional-lighting pair.
#include <vs_tex_mlit/glsl/vs_tex_mlit.sc.bin.h>
#include <vs_tex_mlit/essl/vs_tex_mlit.sc.bin.h>
#include <fs_tex_mlit/glsl/fs_tex_mlit.sc.bin.h>
#include <fs_tex_mlit/essl/fs_tex_mlit.sc.bin.h>

// Phase D5 single-pass terrain (base atlas + alpha-edge mix * vColor).
#include <vs_terrain/glsl/vs_terrain.sc.bin.h>
#include <vs_terrain/essl/vs_terrain.sc.bin.h>
#include <fs_terrain/glsl/fs_terrain.sc.bin.h>
#include <fs_terrain/essl/fs_terrain.sc.bin.h>

namespace
{
	const bgfx::EmbeddedShader s_embeddedShaders[] =
	{
		BGFX_EMBEDDED_SHADER(vs_triangle),
		BGFX_EMBEDDED_SHADER(fs_triangle),
		BGFX_EMBEDDED_SHADER(vs_solid),
		BGFX_EMBEDDED_SHADER(fs_solid),
		BGFX_EMBEDDED_SHADER(vs_vcolor),
		BGFX_EMBEDDED_SHADER(fs_vcolor),
		BGFX_EMBEDDED_SHADER(vs_tex_lit),
		BGFX_EMBEDDED_SHADER(fs_tex_lit),
		BGFX_EMBEDDED_SHADER(vs_tex2),
		BGFX_EMBEDDED_SHADER(fs_tex2),
		BGFX_EMBEDDED_SHADER(vs_tex_mlit),
		BGFX_EMBEDDED_SHADER(fs_tex_mlit),
		BGFX_EMBEDDED_SHADER(vs_terrain),
		BGFX_EMBEDDED_SHADER(fs_terrain),
		BGFX_EMBEDDED_SHADER_END()
	};

	// 4×4 identity matrix reused as view/projection/model for the smoke tests
	// so the quad vertices (already in clip-space NDC) render at their
	// hardcoded screen quadrant regardless of any DX8Wrapper state.
	const float kIdentity4x4[16] = {
		1.f, 0.f, 0.f, 0.f,
		0.f, 1.f, 0.f, 0.f,
		0.f, 0.f, 1.f, 0.f,
		0.f, 0.f, 0.f, 1.f,
	};

	// Shared bgfx::CallbackI instance (lives for process lifetime; bgfx holds
	// the pointer across frames and invokes screenShot during bgfx::frame()).
	BgfxScreenshotCallback s_screenshotCallback;
}

BgfxBackend::~BgfxBackend()
{
	if (m_initialized)
		Shutdown();
}

bool BgfxBackend::Init(void* windowHandle, int width, int height, bool windowed)
{
	if (m_initialized)
		return true;
	if (!windowHandle)
		return false;

	// Single-threaded mode: call renderFrame before init so bgfx doesn't
	// spawn its own render thread.
	bgfx::renderFrame();

	bgfx::Init init;
#if defined(__linux__) && !BGFX_PLATFORM_SUPPORTS_SPIRV
	// Embedded Linux shaders are GLSL/ESSL (SPIR-V disabled); prefer OpenGL so
	// bgfx doesn't auto-select Vulkan and fail embedded shader lookup.
	init.type = bgfx::RendererType::OpenGL;
#else
	init.type = bgfx::RendererType::Count; // auto-detect
#endif
	init.resolution.width = static_cast<uint32_t>(width);
	init.resolution.height = static_cast<uint32_t>(height);
	init.resolution.reset = windowed ? BGFX_RESET_NONE : BGFX_RESET_FULLSCREEN;
	init.platformData.nwh = windowHandle;
	init.callback = &s_screenshotCallback;
#if defined(__APPLE__)
	init.platformData.ndt = nullptr;
#elif defined(__linux__) && defined(RTS_PLATFORM_SDL)
	init.platformData.ndt = SDLDevice::getNativeDisplayHandle();
	if (SDLDevice::isWayland())
		init.platformData.type = bgfx::NativeWindowHandleType::Wayland;
#elif defined(__linux__)
	init.platformData.ndt = nullptr;
#endif

	if (!bgfx::init(init))
	{
		fprintf(stderr, "BgfxBackend::Init: bgfx::init failed\n");
		fflush(stderr);
		return false;
	}

	m_width = width;
	m_height = height;
	m_initialized = true;

#if defined(__APPLE__)
	// With SDL_WINDOW_HIGH_PIXEL_DENSITY we get a bgfx drawable at the
	// real pixel count (e.g. 6016x3384) but SDL/bgfx leave the
	// CAMetalLayer at contentsScale=1.0. CAMetalLayer's expected drawable
	// size is `bounds * contentsScale`; a 2x mismatch makes Metal present
	// only half the drawable. Align contentsScale with the window's
	// backingScaleFactor so drawable pixels == layer points × scale.
	BgfxMacOSLayer::Fit_Layer_To_View(windowHandle);
	s_cached_nwh = windowHandle;
#endif

	{
		// Phase D part 4 — configure both backbuffer views. kView3D owns
		// the 3D scene + clear; kView2D is the HUD/menu overlay (sequential
		// submission order for layered alpha overdraw, no clear).
		// Phase D17 — kView3DPart is the particle overlay between them;
		// inherits the 3D viewport but uses its own (identity) view transform
		// so PointGroupClass::Render's CPU-pretransformed verts don't poke
		// kView3D's matrix and zero-out the camera retroactively.
		const uint16_t w16 = static_cast<uint16_t>(width);
		const uint16_t h16 = static_cast<uint16_t>(height);
		bgfx::setViewRect(kView3D,     0, 0, w16, h16);
		bgfx::setViewRect(kView3DPart, 0, 0, w16, h16);
		bgfx::setViewRect(kView2D,     0, 0, w16, h16);
		bgfx::setViewClear(kView3DPart, BGFX_CLEAR_NONE);
		bgfx::setViewMode(kView3DPart, bgfx::ViewMode::Sequential);
		bgfx::setViewMode(kView2D, bgfx::ViewMode::Sequential);
		bgfx::setViewClear(kView2D, BGFX_CLEAR_NONE);
		// Phase D17 — explicit view order: kView3D → kView3DPart → kView2D.
		// Default bgfx order is ascending view ID (0,1,2) which would
		// submit kView2D=1 before kView3DPart=2, putting particles on top
		// of the HUD. UpdateViewOrder reasserts this when RTs are added.
		const bgfx::ViewId kBackbufferOrder[3] = { kView3D, kView3DPart, kView2D };
		bgfx::setViewOrder(0, 3, kBackbufferOrder);
	}

	const bgfx::RendererType::Enum rendererType = bgfx::getRendererType();
	fprintf(stderr, "BgfxBackend::Init: %s (%dx%d, %s)\n",
	        bgfx::getRendererName(rendererType), width, height,
	        windowed ? "windowed" : "fullscreen");
	fflush(stderr);

	// Phase 5h.1 — publish ourselves as the active backend so production
	// DX8 call sites (once they're wired up) can route through the interface.
	RenderBackendRuntime::Set_Active(this);

	return true;
}

void BgfxBackend::Shutdown()
{
	if (!m_initialized)
		return;

	if (m_smokeInit)
	{
		if (bgfx::isValid(m_smokeProgram)) bgfx::destroy(m_smokeProgram);
		if (bgfx::isValid(m_smokeTexture)) bgfx::destroy(m_smokeTexture);
		if (bgfx::isValid(m_smokeSampler)) bgfx::destroy(m_smokeSampler);
		m_smokeProgram = BGFX_INVALID_HANDLE;
		m_smokeTexture = BGFX_INVALID_HANDLE;
		m_smokeSampler = BGFX_INVALID_HANDLE;
		m_smokeInit = false;
	}

	if (m_solidInit)
	{
		if (bgfx::isValid(m_solidProgram))      bgfx::destroy(m_solidProgram);
		if (bgfx::isValid(m_solidColorUniform)) bgfx::destroy(m_solidColorUniform);
		m_solidProgram      = BGFX_INVALID_HANDLE;
		m_solidColorUniform = BGFX_INVALID_HANDLE;
		m_solidInit = false;
	}

	if (m_vcolorInit)
	{
		if (bgfx::isValid(m_vcolorProgram)) bgfx::destroy(m_vcolorProgram);
		m_vcolorProgram = BGFX_INVALID_HANDLE;
		m_vcolorInit = false;
	}

	if (m_litInit)
	{
		if (bgfx::isValid(m_litProgram))    bgfx::destroy(m_litProgram);
		if (bgfx::isValid(m_litTexture))    bgfx::destroy(m_litTexture);
		if (bgfx::isValid(m_litSampler))    bgfx::destroy(m_litSampler);
		if (bgfx::isValid(m_litLightDir))   bgfx::destroy(m_litLightDir);
		if (bgfx::isValid(m_litLightColor)) bgfx::destroy(m_litLightColor);
		m_litProgram    = BGFX_INVALID_HANDLE;
		m_litTexture    = BGFX_INVALID_HANDLE;
		m_litSampler    = BGFX_INVALID_HANDLE;
		m_litLightDir   = BGFX_INVALID_HANDLE;
		m_litLightColor = BGFX_INVALID_HANDLE;
		m_litInit = false;
	}

	DestroyPipelineResources();

	// Flush any queued pre-frame GPU uploads (updateTexture2D / dynamic buffers)
	// and pending resource destroys before bgfx::shutdown() appends
	// RendererShutdownBegin. On Metal, leaving a pre-frame blit command in the
	// same frame as RendererShutdownBegin skips submit() (which closes
	// m_blitCommandEncoder), triggering an abort in -[_MTLCommandEncoder dealloc].
	bgfx::frame(BGFX_FRAME_NONE);

	bgfx::shutdown();
	m_initialized = false;
#if defined(__APPLE__)
	s_cached_nwh = nullptr;
#endif

	// Phase 5h.1 — clear the runtime pointer before we vanish so any
	// production call sites that race with teardown see `nullptr` and
	// fall back to their DX8 path (or no-op) rather than dereferencing
	// a destroyed backend.
	if (RenderBackendRuntime::Get_Active() == this)
		RenderBackendRuntime::Set_Active(nullptr);

	fprintf(stderr, "BgfxBackend::Shutdown: complete\n");
}

bool BgfxBackend::Reset(int width, int height, bool windowed)
{
	if (!m_initialized)
		return false;
	m_width = width;
	m_height = height;
	bgfx::reset(static_cast<uint32_t>(width), static_cast<uint32_t>(height),
	            windowed ? BGFX_RESET_NONE : BGFX_RESET_FULLSCREEN);
	{
		// ViewMode and ClearMask survive bgfx::reset, so only re-issue rects.
		const uint16_t w16 = static_cast<uint16_t>(width);
		const uint16_t h16 = static_cast<uint16_t>(height);
		bgfx::setViewRect(kView3D,     0, 0, w16, h16);
		bgfx::setViewRect(kView3DPart, 0, 0, w16, h16);
		bgfx::setViewRect(kView2D,     0, 0, w16, h16);
	}
	return true;
}

void BgfxBackend::Begin_Scene()
{
	// Touch both backbuffer views so they always render even with zero
	// submits — guards against frames where the HUD is hidden producing a
	// stale 2D layer, and against frames with no 3D content (loading
	// screens) producing no clear.
	if (m_currentView == 0)
	{
		bgfx::touch(kView3D);
		bgfx::touch(kView3DPart);
		bgfx::touch(kView2D);
	}
	else
	{
		bgfx::touch(m_currentView);
	}
}

static BgfxBackend::FrameEndDiagnosticHook s_frameEndDiagnosticHook = nullptr;

void BgfxBackend::Set_Frame_End_Diagnostic_Hook(FrameEndDiagnosticHook hook)
{
	s_frameEndDiagnosticHook = hook;
}

void BgfxBackend::End_Scene(bool flip)
{
#if defined(__APPLE__)
	// Re-apply the layer fit every frame. Cheap, idempotent, and insures
	// against any path — AppKit relayout, fullscreen transition,
	// HIGH_PIXEL_DENSITY late binding — that might reset contentsScale or
	// the layer frame after bgfx::init.
	if (s_cached_nwh)
		BgfxMacOSLayer::Fit_Layer_To_View(s_cached_nwh);
#endif

	// [PhaseD13c] per-frame draw-call + triangle counts (diagnostic opt-in).
	{
		++m_phaseD13cFrameIndex;
		const unsigned f = m_phaseD13cFrameIndex;
#ifdef BGFX_PHASE_DIAGNOSTICS
		if (f == 1 || f == 30 || f == 60 || f == 120 || f == 300 ||
		    f == 600 || f == 1200 || f == 1800 || f == 2400 || f == 3000) {
			std::fprintf(stderr,
				"[PhaseD13c:framedraw] frame=%u drawCalls=%u tris=%u "
				"|mesh=%u/%u terrain=%u/%u particle=%u/%u tracks=%u/%u "
				"roads=%u/%u bibs=%u/%u extraBlend=%u/%u ui2d=%u/%u unknown=%u/%u "
				"(calls/tris)\n",
				f, m_phaseD13cFrameDrawCalls, m_phaseD13cFrameTris,
				m_phaseD13cSourceCalls[kSrcMeshDirect], m_phaseD13cSourceTris[kSrcMeshDirect],
				m_phaseD13cSourceCalls[kSrcTerrain],    m_phaseD13cSourceTris[kSrcTerrain],
				m_phaseD13cSourceCalls[kSrcParticle],   m_phaseD13cSourceTris[kSrcParticle],
				m_phaseD13cSourceCalls[kSrcTracks],     m_phaseD13cSourceTris[kSrcTracks],
				m_phaseD13cSourceCalls[kSrcRoads],      m_phaseD13cSourceTris[kSrcRoads],
				m_phaseD13cSourceCalls[kSrcBibs],       m_phaseD13cSourceTris[kSrcBibs],
				m_phaseD13cSourceCalls[kSrcExtraBlend], m_phaseD13cSourceTris[kSrcExtraBlend],
				m_phaseD13cSourceCalls[kSrcUI2D],       m_phaseD13cSourceTris[kSrcUI2D],
				m_phaseD13cSourceCalls[kSrcUnknown],    m_phaseD13cSourceTris[kSrcUnknown]);
		}
#endif
		if (s_frameEndDiagnosticHook) {
			s_frameEndDiagnosticHook(f);
		}
		m_phaseD13cFrameDrawCalls = 0;
		m_phaseD13cFrameTris      = 0;
		for (unsigned i = 0; i < kPhaseD13cSrcCount; ++i) {
			m_phaseD13cSourceCalls[i] = 0;
			m_phaseD13cSourceTris[i]  = 0;
		}
	}

	// bgfx::frame takes BGFX_FRAME_* flags (not a bool): passing `true` (1)
	// was BGFX_FRAME_DEBUG_CAPTURE on every frame.
	bgfx::frame(flip ? BGFX_FRAME_NONE : BGFX_FRAME_FLUSH);
}

void BgfxBackend::Clear(bool color, bool depth, const Vector4& clearColor, float z)
{
	uint16_t flags = 0;
	if (color) flags |= BGFX_CLEAR_COLOR;
	if (depth) flags |= BGFX_CLEAR_DEPTH;

	auto toByte = [](float c) -> uint8_t {
		return static_cast<uint8_t>(std::clamp(c, 0.0f, 1.0f) * 255.0f + 0.5f);
	};
	uint8_t r = toByte(clearColor.X);
	uint8_t g = toByte(clearColor.Y);
	uint8_t b = toByte(clearColor.Z);
	uint8_t a = toByte(clearColor.W);
	uint32_t rgba = (uint32_t(r) << 24) | (uint32_t(g) << 16) | (uint32_t(b) << 8) | uint32_t(a);

	// kView3D owns the backbuffer color/depth clear; kView2D was set to
	// BGFX_CLEAR_NONE in Init so it never clears (alpha-blends over 3D).
	// When an RT is bound, that RT's view does the clear.
	if (m_currentView == 0)
		bgfx::setViewClear(kView3D, flags, rgba, z, 0);
	else
		bgfx::setViewClear(m_currentView, flags, rgba, z, 0);
}

// --- Phase 5g — IRenderBackend production path -------------------------------
//
// All of the methods below were empty stubs from Phase 5a. In 5g they become
// real: transforms + shader/material/light state are cached, vertex + index
// buffers are created as persistent bgfx handles, and Draw_Indexed picks one
// of the four uber programs compiled in Phase 5f based on the vertex layout's
// attribute mask, the material's lighting flag, and the shader's texturing
// flag.
//
// Still deferred:
//   * DX8Wrapper → IRenderBackend adapter (populate descriptors from
//     ShaderClass / VertexMaterialClass / FVFInfoClass) — 5h / 7.
//   * Real TextureBaseClass integration — 5i (DDS via bimg).
//   * Persistent VB/IB cache keyed on `VertexBufferClass*` — 5h.
//   * Multi-stage textures, detail color/alpha, specular — 5h.

#include "WW3D2/BackendDescriptors.h"

#include <bimg/decode.h>
#include <bx/allocator.h>

namespace
{

uint64_t TranslateDepthCmp(ShaderStateDesc::DepthCmp c)
{
	switch (c)
	{
	case ShaderStateDesc::DEPTH_NEVER:    return BGFX_STATE_DEPTH_TEST_NEVER;
	case ShaderStateDesc::DEPTH_LESS:     return BGFX_STATE_DEPTH_TEST_LESS;
	case ShaderStateDesc::DEPTH_EQUAL:    return BGFX_STATE_DEPTH_TEST_EQUAL;
	case ShaderStateDesc::DEPTH_LEQUAL:   return BGFX_STATE_DEPTH_TEST_LEQUAL;
	case ShaderStateDesc::DEPTH_GREATER:  return BGFX_STATE_DEPTH_TEST_GREATER;
	case ShaderStateDesc::DEPTH_NOTEQUAL: return BGFX_STATE_DEPTH_TEST_NOTEQUAL;
	case ShaderStateDesc::DEPTH_GEQUAL:   return BGFX_STATE_DEPTH_TEST_GEQUAL;
	case ShaderStateDesc::DEPTH_ALWAYS:   return BGFX_STATE_DEPTH_TEST_ALWAYS;
	}
	return BGFX_STATE_DEPTH_TEST_LEQUAL;
}

uint64_t TranslateBlendFactor(ShaderStateDesc::BlendFactor b, bool isSrc)
{
	switch (b)
	{
	case ShaderStateDesc::BLEND_ZERO:           return BGFX_STATE_BLEND_ZERO;
	case ShaderStateDesc::BLEND_ONE:            return BGFX_STATE_BLEND_ONE;
	case ShaderStateDesc::BLEND_SRC_COLOR:      return BGFX_STATE_BLEND_SRC_COLOR;
	case ShaderStateDesc::BLEND_INV_SRC_COLOR:  return BGFX_STATE_BLEND_INV_SRC_COLOR;
	case ShaderStateDesc::BLEND_SRC_ALPHA:      return BGFX_STATE_BLEND_SRC_ALPHA;
	case ShaderStateDesc::BLEND_INV_SRC_ALPHA:  return BGFX_STATE_BLEND_INV_SRC_ALPHA;
	case ShaderStateDesc::BLEND_DST_COLOR:      return BGFX_STATE_BLEND_DST_COLOR;
	case ShaderStateDesc::BLEND_INV_DST_COLOR:  return BGFX_STATE_BLEND_INV_DST_COLOR;
	case ShaderStateDesc::BLEND_DST_ALPHA:      return BGFX_STATE_BLEND_DST_ALPHA;
	case ShaderStateDesc::BLEND_INV_DST_ALPHA:  return BGFX_STATE_BLEND_INV_DST_ALPHA;
	case ShaderStateDesc::BLEND_SRC_ALPHA_SAT:  return BGFX_STATE_BLEND_SRC_ALPHA_SAT;
	}
	return isSrc ? BGFX_STATE_BLEND_ONE : BGFX_STATE_BLEND_ZERO;
}

uint64_t TranslateBlendOp(ShaderStateDesc::BlendOp op)
{
	switch (op)
	{
	case ShaderStateDesc::BLEND_OP_ADD:         return BGFX_STATE_BLEND_EQUATION_ADD;
	case ShaderStateDesc::BLEND_OP_SUBTRACT:    return BGFX_STATE_BLEND_EQUATION_SUB;
	case ShaderStateDesc::BLEND_OP_REVSUBTRACT: return BGFX_STATE_BLEND_EQUATION_REVSUB;
	case ShaderStateDesc::BLEND_OP_MIN:         return BGFX_STATE_BLEND_EQUATION_MIN;
	case ShaderStateDesc::BLEND_OP_MAX:         return BGFX_STATE_BLEND_EQUATION_MAX;
	}
	return BGFX_STATE_BLEND_EQUATION_ADD;
}

uint64_t BuildStateMask(const ShaderStateDesc& s)
{
	uint64_t state = BGFX_STATE_MSAA;
	if (s.colorWrite) state |= BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A;
	if (s.depthWrite) state |= BGFX_STATE_WRITE_Z;
	state |= TranslateDepthCmp(s.depthCmp);
	// EA's W3D pipeline uses D3D's clockwise = front winding. bgfx's
	// default is CCW = front, so without an explicit BGFX_STATE_CULL_CW
	// every 3D triangle gets back-face culled. Render2D quads with
	// CULL_MODE_DISABLE on their shader skip via the (cullEnable) gate.
	if (s.cullEnable)
		state |= s.cullCCW ? BGFX_STATE_CULL_CCW : BGFX_STATE_CULL_CW;
	// Blend: only encode when enabled and not the opaque default (ONE / ZERO / ADD).
	if (s.blendEnable
	    && !(s.srcBlend == ShaderStateDesc::BLEND_ONE
	         && s.dstBlend == ShaderStateDesc::BLEND_ZERO
	         && s.blendOp == ShaderStateDesc::BLEND_OP_ADD))
	{
		const uint64_t src = TranslateBlendFactor(s.srcBlend, true);
		const uint64_t dst = TranslateBlendFactor(s.dstBlend, false);
		state |= BGFX_STATE_BLEND_FUNC(src, dst);
		if (s.blendOp != ShaderStateDesc::BLEND_OP_ADD)
			state |= BGFX_STATE_BLEND_EQUATION(TranslateBlendOp(s.blendOp));
	}
	return state;
}

// Attribute-presence mask: one bit per VertexAttributeDesc::Semantic.
uint32_t AttrMaskFromLayout(const VertexLayoutDesc& d)
{
	uint32_t mask = 0;
	for (uint16_t i = 0; i < d.attrCount; ++i)
		mask |= (1u << d.attrs[i].semantic);
	return mask;
}

bool LayoutColor0IsBGRA(const VertexLayoutDesc& d)
{
	for (uint16_t i = 0; i < d.attrCount; ++i)
	{
		if (d.attrs[i].semantic == VertexAttributeDesc::SEM_COLOR0)
			return (d.attrs[i].type == VertexAttributeDesc::TYPE_UINT8_BGRA_NORMALIZED);
	}
	return false;
}

void TranslateLayout(const VertexLayoutDesc& d, bgfx::VertexLayout& out)
{
	out.begin();
	uint16_t cursor = 0;
	for (uint16_t i = 0; i < d.attrCount; ++i)
	{
		const VertexAttributeDesc& a = d.attrs[i];
		if (a.offset > cursor)
			out.skip(static_cast<uint8_t>(a.offset - cursor));

		bgfx::Attrib::Enum bgfxAttr = bgfx::Attrib::Position;
		switch (a.semantic)
		{
		case VertexAttributeDesc::SEM_POSITION:  bgfxAttr = bgfx::Attrib::Position;  break;
		case VertexAttributeDesc::SEM_NORMAL:    bgfxAttr = bgfx::Attrib::Normal;    break;
		case VertexAttributeDesc::SEM_COLOR0:    bgfxAttr = bgfx::Attrib::Color0;    break;
		case VertexAttributeDesc::SEM_TEXCOORD0: bgfxAttr = bgfx::Attrib::TexCoord0; break;
		case VertexAttributeDesc::SEM_TEXCOORD1: bgfxAttr = bgfx::Attrib::TexCoord1; break;
		default: break;
		}
		const bool normalized = (a.type == VertexAttributeDesc::TYPE_UINT8_NORMALIZED
		                      || a.type == VertexAttributeDesc::TYPE_UINT8_BGRA_NORMALIZED);
		const bgfx::AttribType::Enum bgfxType =
			normalized ? bgfx::AttribType::Uint8 : bgfx::AttribType::Float;
		out.add(bgfxAttr, a.count, bgfxType, normalized);
		const uint16_t attrBytes = static_cast<uint16_t>(a.count * (normalized ? 1u : 4u));
		cursor = static_cast<uint16_t>((a.offset > cursor ? a.offset : cursor) + attrBytes);
	}
	if (d.stride > cursor)
		out.skip(static_cast<uint8_t>(d.stride - cursor));
	out.end();
}

} // namespace

void BgfxBackend::InitPipelineResources()
{
	if (m_pipelineInit)
		return;

	const bgfx::RendererType::Enum t = bgfx::getRendererType();
	m_progSolid  = bgfx::createProgram(
		bgfx::createEmbeddedShader(s_embeddedShaders, t, "vs_solid"),
		bgfx::createEmbeddedShader(s_embeddedShaders, t, "fs_solid"), true);
	m_progVColor = bgfx::createProgram(
		bgfx::createEmbeddedShader(s_embeddedShaders, t, "vs_vcolor"),
		bgfx::createEmbeddedShader(s_embeddedShaders, t, "fs_vcolor"), true);
	m_progTex    = bgfx::createProgram(
		bgfx::createEmbeddedShader(s_embeddedShaders, t, "vs_triangle"),
		bgfx::createEmbeddedShader(s_embeddedShaders, t, "fs_triangle"), true);
	m_progTexMLit = bgfx::createProgram(
		bgfx::createEmbeddedShader(s_embeddedShaders, t, "vs_tex_mlit"),
		bgfx::createEmbeddedShader(s_embeddedShaders, t, "fs_tex_mlit"), true);
	m_progTex2   = bgfx::createProgram(
		bgfx::createEmbeddedShader(s_embeddedShaders, t, "vs_tex2"),
		bgfx::createEmbeddedShader(s_embeddedShaders, t, "fs_tex2"), true);
	m_progTerrain = bgfx::createProgram(
		bgfx::createEmbeddedShader(s_embeddedShaders, t, "vs_terrain"),
		bgfx::createEmbeddedShader(s_embeddedShaders, t, "fs_terrain"), true);

	m_uSolidColor    = bgfx::createUniform("u_solidColor",    bgfx::UniformType::Vec4);
	m_uSampler       = bgfx::createUniform("s_texture",       bgfx::UniformType::Sampler);
	m_uSampler1      = bgfx::createUniform("s_texture1",      bgfx::UniformType::Sampler);
	m_uLightDirArr   = bgfx::createUniform("u_lightDirArr",   bgfx::UniformType::Vec4, kMaxLights);
	m_uLightColorArr = bgfx::createUniform("u_lightColorArr", bgfx::UniformType::Vec4, kMaxLights);
	m_uLightPosArr   = bgfx::createUniform("u_lightPosArr",   bgfx::UniformType::Vec4, kMaxLights);
	m_uLightSpotArr  = bgfx::createUniform("u_lightSpotArr",  bgfx::UniformType::Vec4, kMaxLights);
	m_uLightSpecArr  = bgfx::createUniform("u_lightSpecArr",  bgfx::UniformType::Vec4, kMaxLights);
	m_uMaterialSpec  = bgfx::createUniform("u_materialSpec",  bgfx::UniformType::Vec4);
	m_uCutoutRef     = bgfx::createUniform("u_cutoutRef",     bgfx::UniformType::Vec4);
	m_uFogColor      = bgfx::createUniform("u_fogColor",      bgfx::UniformType::Vec4);
	m_uFogRange      = bgfx::createUniform("u_fogRange",      bgfx::UniformType::Vec4);
	// Phase D6 — terrain cloud / lightmap overlay (stages 2/3 + uv params).
	m_uSampler2      = bgfx::createUniform("s_texture2",      bgfx::UniformType::Sampler);
	m_uSampler3      = bgfx::createUniform("s_texture3",      bgfx::UniformType::Sampler);
	m_uCloudParams   = bgfx::createUniform("u_cloudParams",   bgfx::UniformType::Vec4);
	// World-space shroud (stage 4) + color/material uniforms.
	m_uSamplerShroud = bgfx::createUniform("s_shroud",        bgfx::UniformType::Sampler);
	m_uShroudParams  = bgfx::createUniform("u_shroudParams",  bgfx::UniformType::Vec4);
	m_uColorFlags    = bgfx::createUniform("u_colorFlags",    bgfx::UniformType::Vec4);
	m_uMatAmbient    = bgfx::createUniform("u_matAmbient",    bgfx::UniformType::Vec4);
	m_uMatEmissive   = bgfx::createUniform("u_matEmissive",   bgfx::UniformType::Vec4);
	m_uSceneAmbient  = bgfx::createUniform("u_sceneAmbient",  bgfx::UniformType::Vec4);

	// 2×2 white placeholder so the textured/lit programs have something to
	// sample until Phase 5i brings real texture upload.
	static const uint8_t kWhite[2*2*4] = {
		0xFF,0xFF,0xFF,0xFF,  0xFF,0xFF,0xFF,0xFF,
		0xFF,0xFF,0xFF,0xFF,  0xFF,0xFF,0xFF,0xFF,
	};
	m_placeholderTexture = bgfx::createTexture2D(
		2, 2, false, 1, bgfx::TextureFormat::RGBA8,
		BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT | BGFX_SAMPLER_MIP_POINT
		| BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
		bgfx::copy(kWhite, sizeof(kWhite)));

	m_pipelineInit = true;
}

void BgfxBackend::DestroyPipelineResources()
{
	// Phase 5p — release any RTs the caller forgot about. bgfx::destroy on
	// the FrameBuffer disposes its attached color + depth textures too;
	// the heap wrapper we allocated for Set_Texture binding is ours to
	// delete separately.
	for (auto* rt : m_renderTargets)
	{
		if (rt)
		{
			if (bgfx::isValid(rt->captureTex))
				bgfx::destroy(rt->captureTex);
			if (bgfx::isValid(rt->fb))
				bgfx::destroy(rt->fb);
			delete rt->texWrap;
			delete rt;
		}
	}
	m_renderTargets.clear();
	m_freeViewIds.clear();
	m_currentView = 0;
	m_nextViewId  = 3;            // kView3D=0, kView2D=1, kView3DPart=2 reserved
	m_active2D    = false;
	m_view3DDirty = true;
	m_view2DDirty = true;

	// Free any user-owned textures that weren't released via Destroy_Texture.
	for (auto* owned : m_ownedTextures)
	{
		if (owned)
		{
			if (bgfx::isValid(*owned))
				bgfx::destroy(*owned);
			delete owned;
		}
	}
	m_ownedTextures.clear();
	m_liveTextures.clear();
	m_textureSizes.clear();
	m_textureMipCounts.clear();
	m_shroudTexHandle = 0;
	m_shroudParams[0] = m_shroudParams[1] = m_shroudParams[2] = m_shroudParams[3] = 0.0f;
	m_hasSceneAmbient = false;
	m_sceneAmbient[0] = m_sceneAmbient[1] = m_sceneAmbient[2] = 0.0f;
	for (unsigned i = 0; i < kMaxTextureStages; ++i)
	{
		m_stageTexture[i] = 0;
		m_stageSamplerFlags[i] = UINT32_MAX;
	}

	if (!m_pipelineInit)
		return;
	if (bgfx::isValid(m_progSolid))          bgfx::destroy(m_progSolid);
	if (bgfx::isValid(m_progVColor))         bgfx::destroy(m_progVColor);
	if (bgfx::isValid(m_progTex))            bgfx::destroy(m_progTex);
	if (bgfx::isValid(m_progTexMLit))        bgfx::destroy(m_progTexMLit);
	if (bgfx::isValid(m_progTex2))           bgfx::destroy(m_progTex2);
	if (bgfx::isValid(m_progTerrain))        bgfx::destroy(m_progTerrain);
	if (bgfx::isValid(m_uSolidColor))        bgfx::destroy(m_uSolidColor);
	if (bgfx::isValid(m_uSampler))           bgfx::destroy(m_uSampler);
	if (bgfx::isValid(m_uSampler1))          bgfx::destroy(m_uSampler1);
	if (bgfx::isValid(m_uLightDirArr))       bgfx::destroy(m_uLightDirArr);
	if (bgfx::isValid(m_uLightColorArr))     bgfx::destroy(m_uLightColorArr);
	if (bgfx::isValid(m_uLightPosArr))       bgfx::destroy(m_uLightPosArr);
	if (bgfx::isValid(m_uLightSpotArr))      bgfx::destroy(m_uLightSpotArr);
	if (bgfx::isValid(m_uLightSpecArr))      bgfx::destroy(m_uLightSpecArr);
	if (bgfx::isValid(m_uMaterialSpec))      bgfx::destroy(m_uMaterialSpec);
	if (bgfx::isValid(m_uCutoutRef))          bgfx::destroy(m_uCutoutRef);
	if (bgfx::isValid(m_uFogColor))           bgfx::destroy(m_uFogColor);
	if (bgfx::isValid(m_uFogRange))           bgfx::destroy(m_uFogRange);
	if (bgfx::isValid(m_uSampler2))           bgfx::destroy(m_uSampler2);
	if (bgfx::isValid(m_uSampler3))           bgfx::destroy(m_uSampler3);
	if (bgfx::isValid(m_uCloudParams))        bgfx::destroy(m_uCloudParams);
	if (bgfx::isValid(m_uSamplerShroud))      bgfx::destroy(m_uSamplerShroud);
	if (bgfx::isValid(m_uShroudParams))       bgfx::destroy(m_uShroudParams);
	if (bgfx::isValid(m_uColorFlags))         bgfx::destroy(m_uColorFlags);
	if (bgfx::isValid(m_uMatAmbient))         bgfx::destroy(m_uMatAmbient);
	if (bgfx::isValid(m_uMatEmissive))        bgfx::destroy(m_uMatEmissive);
	if (bgfx::isValid(m_uSceneAmbient))       bgfx::destroy(m_uSceneAmbient);
	if (bgfx::isValid(m_placeholderTexture)) bgfx::destroy(m_placeholderTexture);
	if (bgfx::isValid(m_currentVB))          bgfx::destroy(m_currentVB);
	if (bgfx::isValid(m_currentIB))          bgfx::destroy(m_currentIB);
	m_progSolid = m_progVColor = m_progTex = m_progTexMLit = m_progTex2 = BGFX_INVALID_HANDLE;
	m_progTerrain = BGFX_INVALID_HANDLE;
	m_terrainPassActive = false;
	m_uSolidColor = m_uSampler = m_uSampler1 = BGFX_INVALID_HANDLE;
	m_uLightDirArr = m_uLightColorArr = m_uLightPosArr = m_uLightSpotArr = BGFX_INVALID_HANDLE;
	m_uLightSpecArr = m_uMaterialSpec = m_uCutoutRef = BGFX_INVALID_HANDLE;
	m_uFogColor = m_uFogRange = BGFX_INVALID_HANDLE;
	m_uSampler2 = m_uSampler3 = m_uCloudParams = BGFX_INVALID_HANDLE;
	m_uSamplerShroud = m_uShroudParams = m_uColorFlags = BGFX_INVALID_HANDLE;
	m_uMatAmbient = m_uMatEmissive = m_uSceneAmbient = BGFX_INVALID_HANDLE;
	m_terrainCloudParams[0] = m_terrainCloudParams[1] = 0.f;
	m_terrainCloudParams[2] = m_terrainCloudParams[3] = 0.f;
	m_placeholderTexture = BGFX_INVALID_HANDLE;
	m_currentVB = BGFX_INVALID_HANDLE;
	m_currentIB = BGFX_INVALID_HANDLE;
	m_pipelineInit = false;
}

void BgfxBackend::Set_World_Transform(const float m[16])
{
	std::memcpy(m_worldMtx, m, sizeof(m_worldMtx));
}

void BgfxBackend::Set_View_Transform(const float m[16])
{
	const bool isUI2D = (m_phaseD13cSourceTag == IRenderBackend::kSrcUI2D);

	// Phase G2 — route ANY identity-view backbuffer 3D draw to kView3DPart
	// (PointGroupClass particles, LineGroup, SegLineRenderer, StreakRender,
	// W3DSnow, W3DSmudge, Dazzle) so the identity matrix never clobbers
	// kView3D's camera matrix, and non-identity camera restores (even while
	// kSrcParticle is still set) never clobber kView3DPart's identity matrix.
	// When rendering into an offscreen RT (m_currentView != 0), all draws
	// share that RT's single view, so update the active matrix directly.
	const bool isIdentity = (m[0]==1.0f && m[1]==0.0f && m[2]==0.0f && m[3]==0.0f
	                      && m[4]==0.0f && m[5]==1.0f && m[6]==0.0f && m[7]==0.0f
	                      && m[8]==0.0f && m[9]==0.0f && m[10]==1.0f && m[11]==0.0f
	                      && m[12]==0.0f && m[13]==0.0f && m[14]==0.0f && m[15]==1.0f);
	if (m_currentView == 0 && isIdentity && !isUI2D) {
		std::memcpy(m_view3DPartMtx, kIdentity4x4, sizeof(m_view3DPartMtx));
		m_view3DPartDirty = true;
		m_lastNonUIViewIsIdentity = true;
		return;
	}
	m_lastNonUIViewIsIdentity = false;
	if (isUI2D) {
		std::memcpy(m_view2DMtx, m, sizeof(m_view2DMtx));
		m_view2DDirty = true;
	} else {
		std::memcpy(m_view3DMtx, m, sizeof(m_view3DMtx));
		m_view3DDirty = true;
	}
}

void BgfxBackend::Set_Projection_Transform(const float m[16])
{
	// WW3D2 and D3D-style callers supply [0, 1] clip-space Z. OpenGL requires
	// [-1, 1] (homogeneousDepth == true): remap z' = 2*z - w.
	float proj[16];
	std::memcpy(proj, m, sizeof(proj));
	if (m_initialized && bgfx::getCaps()->homogeneousDepth)
	{
		proj[2]  = 2.0f * proj[2]  - proj[3];
		proj[6]  = 2.0f * proj[6]  - proj[7];
		proj[10] = 2.0f * proj[10] - proj[11];
		proj[14] = 2.0f * proj[14] - proj[15];
	}

	const bool isUI2D = (m_phaseD13cSourceTag == IRenderBackend::kSrcUI2D);
	m_active2D = isUI2D;

	if (m_phaseD13cSourceTag == IRenderBackend::kSrcParticle && !m_active2D) {
		std::memcpy(m_proj3DPartMtx, proj, sizeof(m_proj3DPartMtx));
		m_view3DPartDirty = true;
		return;
	}

	if (isUI2D) {
		std::memcpy(m_proj2DMtx, proj, sizeof(m_proj2DMtx));
		m_view2DDirty = true;
	} else {
		std::memcpy(m_proj3DMtx, proj, sizeof(m_proj3DMtx));
		m_view3DDirty = true;
		// Mirror the latest 3D camera projection into the particle slot so
		// kView3DPart projects the same as kView3D when particles arrive.
		std::memcpy(m_proj3DPartMtx, proj, sizeof(m_proj3DPartMtx));
		m_view3DPartDirty = true;
	}
}

void BgfxBackend::Set_Shader(const ShaderStateDesc& shader)
{
	m_shader = shader;
}

void BgfxBackend::Set_Material(const MaterialDesc& material)
{
	m_material = material;
}

void BgfxBackend::Set_Light(unsigned index, const LightDesc* light)
{
	// Phase 5l — 4 slots. `light == nullptr` disables the slot; otherwise the
	// descriptor is copied and slot 0's `ambient` field is treated as the
	// scene-global ambient term by the multi-lit shader when RGB scene ambient
	// has not been set.
	if (index >= kMaxLights)
		return;
	m_lightEnabled[index] = (light != nullptr);
	if (light)
		m_lights[index] = *light;
}

void BgfxBackend::Set_Scene_Ambient(const float rgb[3])
{
	if (!rgb)
	{
		m_hasSceneAmbient = false;
		m_sceneAmbient[0] = m_sceneAmbient[1] = m_sceneAmbient[2] = 0.0f;
		return;
	}
	m_hasSceneAmbient = true;
	m_sceneAmbient[0] = rgb[0];
	m_sceneAmbient[1] = rgb[1];
	m_sceneAmbient[2] = rgb[2];
}

// --- Phase 5i texture management ---------------------------------------------

uintptr_t BgfxBackend::Create_Texture_RGBA8(const void* pixels,
                                            uint16_t width,
                                            uint16_t height,
                                            bool mipmap)
{
	if (!m_initialized || width == 0 || height == 0)
		return 0;
	InitPipelineResources();

	// Default creation flags: bilinear + wrap (matches D3D8 defaults; per-stage
	// sampler state from Set_Sampler_State overrides when set). Only force
	// MIP_POINT when there are no mip levels past 0.
	const uint64_t flags = mipmap ? 0 : BGFX_SAMPLER_MIP_POINT;

	const bool hasMips = mipmap;

	// When `mipmap == true` and `pixels != nullptr`, bgfx::createTexture2D
	// requires `_mem` to carry the full mip chain down to 1x1 (otherwise it
	// triggers a BX_ASSERT / buffer over-read). Allocate an empty mipmapped
	// texture and let Update_Texture_RGBA8 upload mip 0 + generate mips 1..N.
	const bgfx::Memory* mem = nullptr;
	const bool uploadAfterCreate = (mipmap && pixels != nullptr);
	if (pixels != nullptr && !uploadAfterCreate)
	{
		const uint32_t byteSize = uint32_t(width) * uint32_t(height) * 4u;
		mem = bgfx::copy(pixels, byteSize);
	}

	bgfx::TextureHandle handle = bgfx::createTexture2D(
		width, height, hasMips, 1, bgfx::TextureFormat::RGBA8, flags, mem);

	if (!bgfx::isValid(handle))
		return 0;

	auto* owned = new bgfx::TextureHandle(handle);
	m_ownedTextures.push_back(owned);
	const uintptr_t result = reinterpret_cast<uintptr_t>(owned);
	m_liveTextures.insert(result);
	m_textureSizes[result] = { width, height };

	// Phase 5h.36 — record mip count. `mipmap==true` allocates a full chain
	// down to 1x1; `mipmap==false` → 1 level.
	uint8_t mips = 1;
	if (mipmap)
	{
		uint16_t m = width > height ? width : height;
		while (m > 1) { m >>= 1; ++mips; }
	}
	m_textureMipCounts[result] = mips;

	if (uploadAfterCreate)
		Update_Texture_RGBA8(result, pixels, width, height);

	return result;
}

void BgfxBackend::Update_Texture_RGBA8(uintptr_t handle,
                                        const void* pixels,
                                        uint16_t width,
                                        uint16_t height)
{
	// Phase 5h.30 — upload `width * height * 4` bytes to the texture at mip 0,
	// plus all subsequent mip levels via CPU 2x2 box-filter downscale.
	// Handle 0 or null pixels is a silent no-op (callers may hold
	// unallocated handles). bgfx::updateTexture2D copies the data before
	// returning; callers can free their buffer immediately.
	if (!m_initialized || handle == 0 || pixels == nullptr || width == 0 || height == 0)
		return;
	if (m_liveTextures.find(handle) == m_liveTextures.end())
		return;

	auto* owned = reinterpret_cast<bgfx::TextureHandle*>(handle);
	if (!bgfx::isValid(*owned))
		return;

	const uint32_t byteSize = uint32_t(width) * uint32_t(height) * 4u;
	bgfx::updateTexture2D(
		*owned,
		/*layer=*/0,
		/*mip=*/0,
		/*x=*/0, /*y=*/0,
		width, height,
		bgfx::copy(pixels, byteSize));

	// Phase D13b fix — when the texture was created with mipmaps,
	// bgfx::createTexture2D allocates the full mip chain but every level
	// past 0 is uninitialized GPU memory until we write it. Procedural
	// callers (heightmap atlas, surface blit) only know the top-level
	// pixels, so generate mips here via 2x2 box-filter downscale and
	// upload each. Without this, distance-based mip selection samples
	// garbage and renders white rectangles on the terrain.
	auto mipIt = m_textureMipCounts.find(handle);
	if (mipIt == m_textureMipCounts.end() || mipIt->second <= 1)
		return;

	const uint8_t totalMips = mipIt->second;
	std::vector<uint8_t> src(static_cast<const uint8_t*>(pixels),
	                         static_cast<const uint8_t*>(pixels) + byteSize);
	uint16_t srcW = width;
	uint16_t srcH = height;
	for (uint8_t mip = 1; mip < totalMips; ++mip)
	{
		const uint16_t dstW = static_cast<uint16_t>(srcW > 1 ? srcW / 2 : 1);
		const uint16_t dstH = static_cast<uint16_t>(srcH > 1 ? srcH / 2 : 1);
		std::vector<uint8_t> dst(uint32_t(dstW) * uint32_t(dstH) * 4u, 0);
		for (uint16_t y = 0; y < dstH; ++y)
		{
			for (uint16_t x = 0; x < dstW; ++x)
			{
				const uint16_t sx = static_cast<uint16_t>(x * 2);
				const uint16_t sy = static_cast<uint16_t>(y * 2);
				const uint16_t sx2 = static_cast<uint16_t>(srcW > 1 ? sx + 1 : sx);
				const uint16_t sy2 = static_cast<uint16_t>(srcH > 1 ? sy + 1 : sy);
				const uint8_t* p00 = src.data() + (sy  * srcW + sx ) * 4u;
				const uint8_t* p10 = src.data() + (sy  * srcW + sx2) * 4u;
				const uint8_t* p01 = src.data() + (sy2 * srcW + sx ) * 4u;
				const uint8_t* p11 = src.data() + (sy2 * srcW + sx2) * 4u;
				uint8_t* d = dst.data() + (y * dstW + x) * 4u;
				for (int c = 0; c < 4; ++c)
				{
					const uint32_t s = uint32_t(p00[c]) + uint32_t(p10[c])
					                 + uint32_t(p01[c]) + uint32_t(p11[c]);
					d[c] = static_cast<uint8_t>((s + 2u) >> 2);
				}
			}
		}
		bgfx::updateTexture2D(
			*owned,
			/*layer=*/0,
			mip,
			/*x=*/0, /*y=*/0,
			dstW, dstH,
			bgfx::copy(dst.data(), static_cast<uint32_t>(dst.size())));
		src   = std::move(dst);
		srcW  = dstW;
		srcH  = dstH;
	}
}

uintptr_t BgfxBackend::Create_Texture_From_Memory(const void* data, uint32_t size)
{
	if (!m_initialized || data == nullptr || size == 0)
		return 0;
	InitPipelineResources();

	// bimg ships a simple heap-backed DefaultAllocator; one shared instance
	// is plenty for the decode path. Static-local initialization is thread-
	// safe per C++11 and happens once for the process lifetime.
	static bx::DefaultAllocator s_allocator;

	bimg::ImageContainer* image = bimg::imageParse(&s_allocator, data, size);
	if (image == nullptr)
	{
		fprintf(stderr, "BgfxBackend::Create_Texture_From_Memory: bimg::imageParse failed (size=%u)\n", size);
		return 0;
	}

	// Capture image metadata BEFORE transferring ownership to bgfx::makeRef /
	// bgfx::createTexture2D, which may invoke the release callback (imageFree)
	// synchronously or on another thread.
	const uint16_t texW = static_cast<uint16_t>(image->m_width);
	const uint16_t texH = static_cast<uint16_t>(image->m_height);
	const bgfx::TextureFormat::Enum texFmt = static_cast<bgfx::TextureFormat::Enum>(image->m_format);
	const uint8_t parsedMips = static_cast<uint8_t>(image->m_numMips);

	// bgfx::createTexture2D with _hasMips=true requires _mem->size to match the
	// complete mip chain down to 1x1. For partial-mip DDS files, fall back to
	// mip 0 only with the exact mip-0 byte size.
	bool hasMips = (parsedMips > 1);
	uint32_t uploadSize = image->m_size;
	if (hasMips)
	{
		bgfx::TextureInfo fullInfo;
		bgfx::calcTextureSize(fullInfo, texW, texH, 1, false, true, 1, texFmt);
		if (fullInfo.storageSize != image->m_size)
		{
			hasMips = false;
			bgfx::TextureInfo baseInfo;
			bgfx::calcTextureSize(baseInfo, texW, texH, 1, false, false, 1, texFmt);
			if (baseInfo.storageSize > 0 && baseInfo.storageSize <= image->m_size)
				uploadSize = baseInfo.storageSize;
		}
	}
	const uint8_t effectiveMips = hasMips ? parsedMips : uint8_t(1);

	// The mip-chain bytes live at `image->m_data`; bgfx::makeRef keeps the
	// pointer valid until the release callback frees the ImageContainer.
	const bgfx::Memory* mem = bgfx::makeRef(
		image->m_data, uploadSize,
		[](void*, void* userData) {
			auto* img = static_cast<bimg::ImageContainer*>(userData);
			bimg::imageFree(img);
		},
		image);

	// Default bilinear + wrap; MIP_POINT only when there is no mip chain.
	const uint64_t flags = hasMips ? 0 : BGFX_SAMPLER_MIP_POINT;

	bgfx::TextureHandle handle = bgfx::createTexture2D(
		texW, texH, hasMips, 1, texFmt, flags, mem);

	if (!bgfx::isValid(handle))
	{
		// bgfx took ownership of `mem`; the release callback will free the
		// ImageContainer even if createTexture2D failed.
		return 0;
	}

	auto* owned = new bgfx::TextureHandle(handle);
	m_ownedTextures.push_back(owned);
	const uintptr_t result = reinterpret_cast<uintptr_t>(owned);
	m_liveTextures.insert(result);
	m_textureSizes[result] = { texW, texH };

	// Phase 5h.36 — record the active mip count (>=1).
	m_textureMipCounts[result] = effectiveMips;

	return result;
}

void BgfxBackend::Destroy_Texture(uintptr_t handle)
{
	if (handle == 0)
		return;
	auto* owned = reinterpret_cast<bgfx::TextureHandle*>(handle);
	for (auto it = m_ownedTextures.begin(); it != m_ownedTextures.end(); ++it)
	{
		if (*it == owned)
		{
			if (bgfx::isValid(*owned))
				bgfx::destroy(*owned);
			delete owned;
			m_ownedTextures.erase(it);
			break;
		}
	}
	// Unbind if this was the current texture on any stage.
	for (unsigned i = 0; i < kMaxTextureStages; ++i)
	{
		if (m_stageTexture[i] == handle)
		{
			m_stageTexture[i] = 0;
			m_stageSamplerFlags[i] = UINT32_MAX;
		}
	}
	if (m_shroudTexHandle == handle)
		m_shroudTexHandle = 0;

	// Phase 5h.36 — drop any mip-count and size bookkeeping.
	m_liveTextures.erase(handle);
	m_textureSizes.erase(handle);
	m_textureMipCounts.erase(handle);
}

uint8_t BgfxBackend::Texture_Mip_Count(uintptr_t handle)
{
	auto it = m_textureMipCounts.find(handle);
	return (it == m_textureMipCounts.end()) ? uint8_t(0) : it->second;
}

void BgfxBackend::Get_Texture_Size(uintptr_t handle, uint16_t& outW, uint16_t& outH)
{
	auto it = m_textureSizes.find(handle);
	if (it == m_textureSizes.end())
	{
		outW = 0;
		outH = 0;
		return;
	}
	outW = it->second.first;
	outH = it->second.second;
}

void BgfxBackend::Set_Texture(unsigned stage, uintptr_t handle)
{
	if (stage >= kMaxTextureStages)
		return;
	m_stageTexture[stage] = handle;
}

// --- Phase 5h.34 sampler-state routing ---------------------------------------

namespace {

// Map `SamplerStateDesc` → bgfx sampler flag mask. Returning 0 means "use
// defaults" (bilinear + wrap + trilinear-if-mips), which matches the flags
// baked into the bgfx programs pre-5h.34.
uint32_t SamplerFlags(const SamplerStateDesc& s)
{
	uint32_t flags = 0;

	// Min filter: BGFX default is linear (flag 0). Only emit flags when we
	// need point or anisotropic.
	switch (s.minFilter)
	{
	case SamplerStateDesc::FILTER_POINT:        flags |= BGFX_SAMPLER_MIN_POINT; break;
	case SamplerStateDesc::FILTER_ANISOTROPIC:  flags |= BGFX_SAMPLER_MIN_ANISOTROPIC; break;
	case SamplerStateDesc::FILTER_LINEAR:       /* default */ break;
	}
	switch (s.magFilter)
	{
	case SamplerStateDesc::FILTER_POINT:        flags |= BGFX_SAMPLER_MAG_POINT; break;
	case SamplerStateDesc::FILTER_ANISOTROPIC:  flags |= BGFX_SAMPLER_MAG_ANISOTROPIC; break;
	case SamplerStateDesc::FILTER_LINEAR:       /* default */ break;
	}

	// Mip filter: if there are no mips the texture was created with 0 levels
	// past mip 0, and bgfx must not try to sample linearly between them — force
	// MIP_POINT. When mips exist, LINEAR is the bgfx default (no flag needed).
	if (!s.hasMips || s.mipFilter == SamplerStateDesc::FILTER_POINT)
		flags |= BGFX_SAMPLER_MIP_POINT;

	// Address modes. BGFX default is repeat/wrap (flag 0).
	if (s.addressU == SamplerStateDesc::ADDRESS_CLAMP) flags |= BGFX_SAMPLER_U_CLAMP;
	if (s.addressV == SamplerStateDesc::ADDRESS_CLAMP) flags |= BGFX_SAMPLER_V_CLAMP;

	// Anisotropy is controlled by the filter mode bits above — bgfx doesn't
	// expose an explicit max-aniso sampler flag (it's a backend-level setting
	// applied globally via bgfx::Init anisotropy caps). `maxAnisotropy` is
	// stored for future per-sampler backends but currently unused here.

	return flags;
}

} // namespace

void BgfxBackend::Set_Sampler_State(unsigned stage, const SamplerStateDesc& sampler)
{
	if (stage >= kMaxTextureStages)
		return;
	m_stageSamplerFlags[stage] = SamplerFlags(sampler);
}

// --- Phase 5p render-target management ---------------------------------------

void BgfxBackend::UpdateViewOrder()
{
	// Default bgfx view order is ascending view ID. RTs (views 3..N) must
	// submit before the backbuffer views (kView3D=0, kView3DPart=2, kView2D=1)
	// so that any backbuffer pass sampling an RT reads the freshly rendered
	// frame. Explicit order: [3, 4, ..., N, kView3D, kView3DPart, kView2D].
	// Always re-apply even when m_renderTargets becomes empty so stale RT view
	// IDs are removed and [kView3D, kView3DPart, kView2D] stays enforced.
	const size_t count = m_renderTargets.size() + 3;   // +kView3D +kView3DPart +kView2D
	std::vector<bgfx::ViewId> order;
	order.reserve(count);
	for (auto* rt : m_renderTargets)
		order.push_back(rt->viewId);
	order.push_back(kView3D);
	order.push_back(kView3DPart);
	order.push_back(kView2D);
	bgfx::setViewOrder(0, static_cast<uint16_t>(count), order.data());
}

uintptr_t BgfxBackend::Create_Render_Target(uint16_t width, uint16_t height, bool hasDepth)
{
	if (!m_initialized || width == 0 || height == 0)
		return 0;
	InitPipelineResources();

	uint16_t viewId = 0;
	bool reusedViewId = false;
	if (!m_freeViewIds.empty())
	{
		viewId = m_freeViewIds.back();
		m_freeViewIds.pop_back();
		reusedViewId = true;
	}
	else if (m_nextViewId < 256)
	{
		viewId = m_nextViewId++;
	}
	else
	{
		fprintf(stderr, "BgfxBackend::Create_Render_Target: view ID pool exhausted (max 256)\n");
		return 0;
	}

	// Color attachment — BGRA8 is the portable swap-chain-compatible format;
	// using it keeps render-to-texture → sample-to-backbuffer conversion-free.
	// RT + READ_BACK together isn't universally supported (Metal in
	// particular rejects the combination); Phase 5q's capture path goes
	// through a separate `m_capture` BLIT_DST + READ_BACK sibling that we
	// blit into on demand.
	const uint64_t colorFlags = BGFX_TEXTURE_RT
		| BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;
	bgfx::TextureHandle attachments[2] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
	uint8_t attachCount = 0;
	attachments[attachCount++] = bgfx::createTexture2D(
		width, height, false, 1, bgfx::TextureFormat::BGRA8, colorFlags);
	if (hasDepth)
	{
		const uint64_t depthFlags = BGFX_TEXTURE_RT_WRITE_ONLY;
		attachments[attachCount++] = bgfx::createTexture2D(
			width, height, false, 1, bgfx::TextureFormat::D24S8, depthFlags);
	}

	bgfx::FrameBufferHandle fb = bgfx::createFrameBuffer(attachCount, attachments, true /* destroyTextures */);
	if (!bgfx::isValid(fb))
	{
		for (uint8_t i = 0; i < attachCount; ++i)
		{
			if (bgfx::isValid(attachments[i]))
				bgfx::destroy(attachments[i]);
		}
		if (reusedViewId)
			m_freeViewIds.push_back(viewId);
		else
			--m_nextViewId;
		return 0;
	}

	auto* rt = new BgfxRenderTarget();
	rt->fb      = fb;
	rt->width   = width;
	rt->height  = height;
	rt->viewId  = viewId;
	rt->texWrap = new bgfx::TextureHandle(bgfx::getTexture(fb, 0));

	bgfx::setViewFrameBuffer(rt->viewId, fb);
	bgfx::setViewRect(rt->viewId, 0, 0, width, height);

	m_renderTargets.push_back(rt);
	UpdateViewOrder();
	return reinterpret_cast<uintptr_t>(rt);
}

void BgfxBackend::Destroy_Render_Target(uintptr_t handle)
{
	if (handle == 0)
		return;
	auto* target = reinterpret_cast<BgfxRenderTarget*>(handle);
	for (auto it = m_renderTargets.begin(); it != m_renderTargets.end(); ++it)
	{
		if (*it == target)
		{
			const uint16_t freedViewId = target->viewId;
			bgfx::setViewFrameBuffer(freedViewId, BGFX_INVALID_HANDLE);
			if (bgfx::isValid(target->captureTex))
				bgfx::destroy(target->captureTex);
			if (bgfx::isValid(target->fb))
				bgfx::destroy(target->fb);  // destroys attached textures too
			// Unbind from stages before deleting the wrapper.
			for (unsigned i = 0; i < kMaxTextureStages; ++i)
			{
				if (m_stageTexture[i] == reinterpret_cast<uintptr_t>(target->texWrap))
				{
					m_stageTexture[i] = 0;
					m_stageSamplerFlags[i] = UINT32_MAX;
				}
			}
			delete target->texWrap;
			if (m_currentView == freedViewId)
				m_currentView = 0;
			delete target;
			m_renderTargets.erase(it);
			if (freedViewId >= 3)
				m_freeViewIds.push_back(freedViewId);
			UpdateViewOrder();
			return;
		}
	}
}

void BgfxBackend::Set_Render_Target(uintptr_t handle)
{
	if (handle == 0)
	{
		m_currentView = 0;
	}
	else
	{
		auto* target = reinterpret_cast<BgfxRenderTarget*>(handle);
		m_currentView = target->viewId;
	}
	// The new view (RT or backbuffer-3D) hasn't had its view-proj uploaded
	// this frame; force the next ApplyDrawState to re-emit setViewTransform
	// for whichever target view ends up being chosen.
	m_view3DDirty = true;
	m_view2DDirty = true;
}

uintptr_t BgfxBackend::Get_Render_Target_Texture(uintptr_t handle)
{
	if (handle == 0)
		return 0;
	auto* target = reinterpret_cast<BgfxRenderTarget*>(handle);
	return reinterpret_cast<uintptr_t>(target->texWrap);
}

bool BgfxBackend::Capture_Render_Target(uintptr_t handle, void* pixels, uint32_t byteCapacity)
{
	if (!m_initialized || handle == 0 || pixels == nullptr)
		return false;
	auto* target = reinterpret_cast<BgfxRenderTarget*>(handle);
	if (!bgfx::isValid(*target->texWrap))
		return false;

	const uint32_t required = uint32_t(target->width) * uint32_t(target->height) * 4u;
	if (byteCapacity < required)
		return false;

	// Lazy-allocate the staging texture. On Metal the RT color texture can't
	// be flagged READ_BACK directly, so we maintain a sibling BLIT_DST +
	// READ_BACK texture and copy the color attachment into it on demand.
	if (!bgfx::isValid(target->captureTex))
	{
		target->captureTex = bgfx::createTexture2D(
			target->width, target->height, false, 1,
			bgfx::TextureFormat::BGRA8,
			BGFX_TEXTURE_BLIT_DST | BGFX_TEXTURE_READ_BACK);
		if (!bgfx::isValid(target->captureTex))
			return false;
	}

	// Schedule the blit on the RT's own view so it executes immediately
	// after whatever draws the caller issued, then the readback. bgfx::blit
	// runs at view-submit time; bgfx::readTexture returns the frame number
	// after which the destination's CPU copy is guaranteed populated.
	bgfx::blit(target->viewId, target->captureTex, 0, 0, *target->texWrap,
	           0, 0, target->width, target->height);
	const uint32_t targetFrame = bgfx::readTexture(target->captureTex, pixels);
	for (uint32_t i = 0; i < 8; ++i)
	{
		const uint32_t current = bgfx::frame();
		if (current >= targetFrame)
			return true;
	}
	return false;
}

bool BgfxBackend::Request_Back_Buffer_Screenshot(const char* path, int jpegQuality)
{
	if (!m_initialized || !path || !*path)
		return false;

	s_screenshotCallback.setJpegQuality(jpegQuality);

	// BGFX_INVALID_HANDLE (the zero-init FrameBufferHandle sentinel) means
	// "default backbuffer" — bgfx will deliver the pixels to our CallbackI
	// during the next `bgfx::frame()` call after the current one has been
	// submitted. The path we pass here is forwarded verbatim to
	// CallbackI::screenShot(_filePath, ...).
	bgfx::FrameBufferHandle backbuffer = BGFX_INVALID_HANDLE;
	bgfx::requestScreenShot(backbuffer, path);
	return true;
}

void BgfxBackend::Set_Vertex_Buffer(const void* data,
                                    unsigned vertexCount,
                                    const VertexLayoutDesc& layout)
{
	if (!m_initialized)
		return;
	InitPipelineResources();

	if (bgfx::isValid(m_currentVB))
	{
		bgfx::destroy(m_currentVB);
		m_currentVB = BGFX_INVALID_HANDLE;
	}
	if (vertexCount == 0 || data == nullptr)
		return;

	m_currentVBDesc = layout;
	m_vbAttrMask = AttrMaskFromLayout(layout);
	m_vbColor0IsBGRA = LayoutColor0IsBGRA(layout);
	TranslateLayout(layout, m_currentVBLayout);

	const uint32_t byteSize = static_cast<uint32_t>(layout.stride) * vertexCount;
	m_currentVB = bgfx::createVertexBuffer(bgfx::copy(data, byteSize), m_currentVBLayout);
}

void BgfxBackend::Set_Index_Buffer(const uint16_t* data, unsigned indexCount)
{
	if (!m_initialized)
		return;
	InitPipelineResources();

	if (bgfx::isValid(m_currentIB))
	{
		bgfx::destroy(m_currentIB);
		m_currentIB = BGFX_INVALID_HANDLE;
	}
	if (indexCount == 0 || data == nullptr)
		return;

	m_currentIB = bgfx::createIndexBuffer(bgfx::copy(data, indexCount * sizeof(uint16_t)));
}

void BgfxBackend::Set_Viewport(int16_t x, int16_t y, uint16_t width, uint16_t height)
{
	// Phase 5h.6 — bgfx tracks a viewport per view, so the draw lands on
	// whichever RT `m_currentView` currently points at. Passing `0×0` resets
	// to the full current target so the game can drop back to the backbuffer
	// viewport without the backend re-caching dimensions itself.
	if (!m_initialized)
		return;

	if (width == 0 || height == 0)
	{
		uint16_t w = static_cast<uint16_t>(m_width);
		uint16_t h = static_cast<uint16_t>(m_height);
		if (m_currentView != 0)
		{
			for (auto* rt : m_renderTargets)
			{
				if (rt && rt->viewId == m_currentView)
				{
					w = rt->width;
					h = rt->height;
					break;
				}
			}
			bgfx::setViewRect(m_currentView, 0, 0, w, h);
		}
		else
		{
			bgfx::setViewRect(kView3D,     0, 0, w, h);
			bgfx::setViewRect(kView3DPart, 0, 0, w, h);
			bgfx::setViewRect(kView2D,     0, 0, w, h);
		}
		return;
	}

	// Scale logical (game-pixel) viewports up to back-buffer pixels when the
	// back-buffer is larger than the game's logical resolution (Retina /
	// fullscreen on macOS). We only scale viewports targeting the
	// backbuffer (view 0); render-target views already use the RT's native
	// pixel dims, so the game supplies those in the correct space.
	int32_t sx = x, sy = y;
	int32_t sw = width, sh = height;
	if (m_currentView == 0
		&& m_logicalW > 0 && m_logicalH > 0
		&& (m_logicalW != m_width || m_logicalH != m_height))
	{
		const double kx = static_cast<double>(m_width)  / static_cast<double>(m_logicalW);
		const double ky = static_cast<double>(m_height) / static_cast<double>(m_logicalH);
		sx = static_cast<int32_t>(x * kx);
		sy = static_cast<int32_t>(y * ky);
		sw = static_cast<int32_t>(width  * kx);
		sh = static_cast<int32_t>(height * ky);
	}

	// bgfx's setViewRect takes origin in pixels from top-left and unsigned
	// extents. Negative `x`/`y` aren't supported — clamp to 0 and shrink the
	// visible extent so the clipped rect still lands inside the target.
	if (sx < 0) { sw += sx; sx = 0; }
	if (sy < 0) { sh += sy; sy = 0; }
	uint16_t ox = static_cast<uint16_t>(sx);
	uint16_t oy = static_cast<uint16_t>(sy);
	uint16_t ow = sw <= 0 ? 0 : static_cast<uint16_t>(sw);
	uint16_t oh = sh <= 0 ? 0 : static_cast<uint16_t>(sh);
	if (m_currentView == 0)
	{
		if (m_active2D || m_phaseD13cSourceTag == IRenderBackend::kSrcUI2D)
		{
			bgfx::setViewRect(kView2D, ox, oy, ow, oh);
		}
		else
		{
			bgfx::setViewRect(kView3D,     ox, oy, ow, oh);
			bgfx::setViewRect(kView3DPart, ox, oy, ow, oh);
		}
	}
	else
	{
		bgfx::setViewRect(m_currentView, ox, oy, ow, oh);
	}
}

void BgfxBackend::Set_Logical_Resolution(int logicalW, int logicalH)
{
	m_logicalW = logicalW;
	m_logicalH = logicalH;
}

static bgfx::ProgramHandle SelectProgram(uint32_t attrMask,
                                         const ShaderStateDesc& shader,
                                         const MaterialDesc& material,
                                         bool hasStage1,
                                         bool terrainPassActive,
                                         bgfx::ProgramHandle solid,
                                         bgfx::ProgramHandle vcolor,
                                         bgfx::ProgramHandle tex,
                                         bgfx::ProgramHandle texMLit,
                                         bgfx::ProgramHandle tex2,
                                         bgfx::ProgramHandle terrain)
{
	const bool hasNormal = (attrMask & (1u << VertexAttributeDesc::SEM_NORMAL))    != 0;
	const bool hasColor0 = (attrMask & (1u << VertexAttributeDesc::SEM_COLOR0))    != 0;
	const bool hasUV0    = (attrMask & (1u << VertexAttributeDesc::SEM_TEXCOORD0)) != 0;
	const bool hasUV1    = (attrMask & (1u << VertexAttributeDesc::SEM_TEXCOORD1)) != 0;

	// Phase D5 — terrain mode wins when the W3DShaderManager BGFX gate has
	// signalled a terrain draw and the vertex layout actually has both UV
	// channels and the prelit vColor. The reflection pass and a couple of
	// other terrain fallbacks may set the flag without UV1 (e.g. wireframe);
	// fall through to the regular selection in that case.
	if (terrainPassActive && hasColor0 && hasUV0 && hasUV1 && bgfx::isValid(terrain))
		return terrain;

	// Phase 5k — two-stage modulate wins over the lit / single-tex paths when
	// the caller explicitly bound a second texture and supplied a UV1 stream.
	if (shader.texturingEnable && hasStage1 && hasUV0 && hasUV1)
		return tex2;
	// Phase 5l — N-slot directional/point/spot lighting whenever a caller enabled
	// useLighting and supplied normals (even untextured lit meshes land here;
	// ApplyDrawState binds the 2x2 white placeholder when texturing is disabled
	// or UV0 is absent).
	if (material.useLighting && hasNormal)
		return texMLit;
	if (shader.texturingEnable && hasUV0)
		return tex;
	if (hasColor0)
		return vcolor;
	return solid;
}

bgfx::ProgramHandle BgfxBackend::ApplyDrawState(uint32_t attrMask, bool color0IsBGRA)
{
	// Phase D part 4 — split backbuffer view between 3D and 2D content.
	uint16_t targetView;
	if (m_currentView != 0)
	{
		targetView = m_currentView;
		if (m_active2D)
		{
			if (m_view2DDirty) {
				bgfx::setViewTransform(targetView, m_view2DMtx, m_proj2DMtx);
				m_view2DDirty = false;
			}
		}
		else if (m_view3DDirty)
		{
			bgfx::setViewTransform(targetView, m_view3DMtx, m_proj3DMtx);
			m_view3DDirty = false;
		}
	}
	else if (m_active2D)
	{
		targetView = kView2D;
		if (m_view2DDirty) {
			bgfx::setViewTransform(targetView, m_view2DMtx, m_proj2DMtx);
			m_view2DDirty = false;
		}
	}
	else if (m_lastNonUIViewIsIdentity)
	{
		// Pre-transformed-to-view-space 3D draws (particles, lines, streaks,
		// snow, dazzles) route to kView3DPart with an identity view matrix so
		// they never clobber kView3D's camera matrix.
		targetView = kView3DPart;
		if (m_view3DPartDirty) {
			bgfx::setViewTransform(targetView, m_view3DPartMtx, m_proj3DPartMtx);
			m_view3DPartDirty = false;
		}
	}
	else
	{
		targetView = kView3D;
		if (m_view3DDirty) {
			bgfx::setViewTransform(targetView, m_view3DMtx, m_proj3DMtx);
			m_view3DDirty = false;
		}
	}
	m_pendingSubmitView = targetView;

	bgfx::setTransform(m_worldMtx);

	const bool hasColor0 = (attrMask & (1u << VertexAttributeDesc::SEM_COLOR0))    != 0;
	const bool hasUV0    = (attrMask & (1u << VertexAttributeDesc::SEM_TEXCOORD0)) != 0;
	const bool hasStage1 = (m_stageTexture[1] != 0);
	const bgfx::ProgramHandle prog = SelectProgram(
		attrMask, m_shader, m_material, hasStage1, m_terrainPassActive,
		m_progSolid, m_progVColor, m_progTex, m_progTexMLit, m_progTex2,
		m_progTerrain);

	// u_solidColor doubles as the "material diffuse × opacity" push for the
	// unlit solid program and lit meshes.
	const float solidColor[4] = {
		m_material.diffuse[0],
		m_material.diffuse[1],
		m_material.diffuse[2],
		m_material.opacity
	};
	bgfx::setUniform(m_uSolidColor, solidColor);

	// Color stream metadata: .x = 1 when layout lacks Color0 (substitute white),
	// .y = 1 when Color0 is packed as D3DCOLOR (BGRA byte order).
	if (prog.idx != m_progSolid.idx)
	{
		const float colorFlags[4] = {
			hasColor0 ? 0.0f : 1.0f,
			(hasColor0 && color0IsBGRA) ? 1.0f : 0.0f,
			0.0f,
			0.0f
		};
		bgfx::setUniform(m_uColorFlags, colorFlags);
	}

	// Phase 5l — upload the full 4-slot light arrays only when the multi-lit
	// program is actually selected. Disabled slots zero-fill their color so
	// the accumulation loop in vs_tex_mlit contributes nothing for them.
	// Slot 0's ambient becomes the scene-global ambient term.
	if (prog.idx == m_progTexMLit.idx)
	{
		float dirs[kMaxLights * 4];
		float colors[kMaxLights * 4];
		float positions[kMaxLights * 4];
		float spots[kMaxLights * 4];
		float specs[kMaxLights * 4];
		const float globalAmbient = m_lightEnabled[0] ? m_lights[0].ambient : 0.0f;
		for (unsigned i = 0; i < kMaxLights; ++i)
		{
			if (m_lightEnabled[i])
			{
				dirs[i*4+0] = m_lights[i].direction[0];
				dirs[i*4+1] = m_lights[i].direction[1];
				dirs[i*4+2] = m_lights[i].direction[2];
				dirs[i*4+3] = globalAmbient;
				// Phase 5h.10 — pack spot inner cos into the previously unused
				// color.w channel; the shader only reads it when the slot's
				// spot outer cos >= 0.
				colors[i*4+0] = m_lights[i].color[0] * m_lights[i].intensity;
				colors[i*4+1] = m_lights[i].color[1] * m_lights[i].intensity;
				colors[i*4+2] = m_lights[i].color[2] * m_lights[i].intensity;
				colors[i*4+3] = m_lights[i].spotInnerCos;
				// Phase 5h.9 — point/spot lights carry world-space position +
				// positive attenuation range in .w; directional slots upload
				// .w = 0 (branchless `step(0.0001, .w)` selects directional).
				const bool isPointOrSpot = (m_lights[i].type != LightDesc::LIGHT_DIRECTIONAL);
				positions[i*4+0] = m_lights[i].position[0];
				positions[i*4+1] = m_lights[i].position[1];
				positions[i*4+2] = m_lights[i].position[2];
				positions[i*4+3] = isPointOrSpot ? m_lights[i].attenuationRange : 0.0f;
				// Phase 5h.10 — spot direction + outer cos. `outerCos < 0`
				// flags the slot as "not a spot"; directional and point
				// lights upload -1 so the shader's cone mask collapses to 1.
				const bool isSpot = (m_lights[i].type == LightDesc::LIGHT_SPOT);
				spots[i*4+0] = m_lights[i].spotDirection[0];
				spots[i*4+1] = m_lights[i].spotDirection[1];
				spots[i*4+2] = m_lights[i].spotDirection[2];
				spots[i*4+3] = isSpot ? m_lights[i].spotOuterCos : -1.0f;
				// Phase 5h.11 — per-light specular color. Zero-fill disables
				// the specular contribution from this slot without a branch.
				specs[i*4+0] = m_lights[i].specular[0] * m_lights[i].intensity;
				specs[i*4+1] = m_lights[i].specular[1] * m_lights[i].intensity;
				specs[i*4+2] = m_lights[i].specular[2] * m_lights[i].intensity;
				specs[i*4+3] = 0.0f;
			}
			else
			{
				dirs[i*4+0] = 0.0f; dirs[i*4+1] = -1.0f; dirs[i*4+2] = 0.0f; dirs[i*4+3] = globalAmbient;
				colors[i*4+0] = 0.0f; colors[i*4+1] = 0.0f; colors[i*4+2] = 0.0f; colors[i*4+3] = 0.0f;
				positions[i*4+0] = 0.0f; positions[i*4+1] = 0.0f; positions[i*4+2] = 0.0f; positions[i*4+3] = 0.0f;
				spots[i*4+0] = 0.0f; spots[i*4+1] = 0.0f; spots[i*4+2] = 1.0f; spots[i*4+3] = -1.0f;
				specs[i*4+0] = 0.0f; specs[i*4+1] = 0.0f; specs[i*4+2] = 0.0f; specs[i*4+3] = 0.0f;
			}
		}
		bgfx::setUniform(m_uLightDirArr,   dirs,      kMaxLights);
		bgfx::setUniform(m_uLightColorArr, colors,    kMaxLights);
		bgfx::setUniform(m_uLightPosArr,   positions, kMaxLights);
		bgfx::setUniform(m_uLightSpotArr,  spots,     kMaxLights);
		bgfx::setUniform(m_uLightSpecArr,  specs,     kMaxLights);

		// Material specular (rgb + shininess), zeroed when ShaderClass disables
		// the secondary gradient (D3DRS_SPECULARENABLE == FALSE).
		const float specScale = m_shader.specularEnable ? 1.0f : 0.0f;
		const float matSpec[4] = {
			m_material.specularColor[0] * specScale,
			m_material.specularColor[1] * specScale,
			m_material.specularColor[2] * specScale,
			m_material.specularPower
		};
		bgfx::setUniform(m_uMaterialSpec, matSpec);

		const float matAmbient[4] = {
			m_material.ambient[0],
			m_material.ambient[1],
			m_material.ambient[2],
			m_hasSceneAmbient ? 1.0f : 0.0f
		};
		const float matEmissive[4] = {
			m_material.emissive[0],
			m_material.emissive[1],
			m_material.emissive[2],
			0.0f
		};
		const float sceneAmbient[4] = {
			m_sceneAmbient[0],
			m_sceneAmbient[1],
			m_sceneAmbient[2],
			0.0f
		};
		bgfx::setUniform(m_uMatAmbient,   matAmbient);
		bgfx::setUniform(m_uMatEmissive,  matEmissive);
		bgfx::setUniform(m_uSceneAmbient, sceneAmbient);
	}

	// Phase 5n — cutout threshold. Only the four textured programs
	// (tex / tex_mlit / tex2 / terrain) declare `u_cutoutRef`.
	const bool isTexturedProg = (prog.idx == m_progTex.idx)
	                         || (prog.idx == m_progTexMLit.idx)
	                         || (prog.idx == m_progTex2.idx)
	                         || (prog.idx == m_progTerrain.idx);
	if (isTexturedProg)
	{
		const float ar = m_shader.alphaTest ? m_shader.alphaTestRef : 0.0f;
		const float alphaRef[4] = { ar, 0.0f, 0.0f, 0.0f };
		bgfx::setUniform(m_uCutoutRef, alphaRef);
	}

	// Phase 5o — linear vertex fog. All programs declare u_fogColor + u_fogRange.
	{
		const float fogColor[4] = {
			m_shader.fogColor[0], m_shader.fogColor[1], m_shader.fogColor[2], 0.0f
		};
		const float fogRange[4] = {
			m_shader.fogStart,
			m_shader.fogEnd,
			m_shader.fogEnable ? 1.0f : 0.0f,
			0.0f
		};
		bgfx::setUniform(m_uFogColor, fogColor);
		bgfx::setUniform(m_uFogRange, fogRange);
	}

	// Bind stage 0 & stage 4 (world-space shroud) only for textured programs.
	// When texturing is disabled or UV0 is absent (e.g. untextured lit mesh),
	// bind the 2×2 white placeholder on stage 0 so albedo = (1,1,1,1).
	if (isTexturedProg)
	{
		bgfx::TextureHandle bound = m_placeholderTexture;
		uint32_t samplerFlags = m_stageSamplerFlags[0];
		if (m_shader.texturingEnable && hasUV0 && m_stageTexture[0] != 0)
		{
			auto* owned = reinterpret_cast<bgfx::TextureHandle*>(m_stageTexture[0]);
			if (bgfx::isValid(*owned))
				bound = *owned;
		}
		else
		{
			samplerFlags = UINT32_MAX;
		}
		bgfx::setTexture(0, m_uSampler, bound, samplerFlags);

		// World-space fog-of-war shroud on stage 4: active only for 3D world-
		// space draws (kView3D), and skipped for multiplicative blends (which
		// multiply over an already-shrouded framebuffer).
		const bool isMultiplicative = m_shader.blendEnable && (
			(m_shader.srcBlend == ShaderStateDesc::BLEND_DST_COLOR && m_shader.dstBlend == ShaderStateDesc::BLEND_ZERO) ||
			(m_shader.srcBlend == ShaderStateDesc::BLEND_ZERO      && m_shader.dstBlend == ShaderStateDesc::BLEND_SRC_COLOR) ||
			(m_shader.srcBlend == ShaderStateDesc::BLEND_DST_COLOR && m_shader.dstBlend == ShaderStateDesc::BLEND_SRC_COLOR));
		if (targetView == kView3D && !isMultiplicative && m_shroudTexHandle != 0
		    && m_liveTextures.find(m_shroudTexHandle) != m_liveTextures.end())
		{
			auto* shroudOwned = reinterpret_cast<bgfx::TextureHandle*>(m_shroudTexHandle);
			if (bgfx::isValid(*shroudOwned))
			{
				bgfx::setTexture(4, m_uSamplerShroud, *shroudOwned,
					BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_MIP_POINT);
				bgfx::setUniform(m_uShroudParams, m_shroudParams);
			}
			else
			{
				static const float kZeroShroud[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
				bgfx::setTexture(4, m_uSamplerShroud, m_placeholderTexture);
				bgfx::setUniform(m_uShroudParams, kZeroShroud);
			}
		}
		else
		{
			static const float kZeroShroud[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			bgfx::setTexture(4, m_uSamplerShroud, m_placeholderTexture);
			bgfx::setUniform(m_uShroudParams, kZeroShroud);
		}
	}

	// Phase 5k / D5 — only the two-stage programs (tex2, terrain) declare
	// s_texture1. bgfx validates sampler bindings against the program;
	// binding to any other program triggers a warning. When m_progTerrain is
	// selected without a valid stage-1 texture, bind the white placeholder so
	// the shader never reads an unbound sampler.
	const bool needsStage1 = (prog.idx == m_progTex2.idx)
	                      || (prog.idx == m_progTerrain.idx);
	if (needsStage1)
	{
		bgfx::TextureHandle bound1 = m_placeholderTexture;
		if (hasStage1)
		{
			auto* owned = reinterpret_cast<bgfx::TextureHandle*>(m_stageTexture[1]);
			if (bgfx::isValid(*owned))
				bound1 = *owned;
		}
		bgfx::setTexture(1, m_uSampler1, bound1, m_stageSamplerFlags[1]);
	}

	// Phase D6 — terrain cloud / lightmap overlay. Only m_progTerrain
	// declares s_texture2 / s_texture3 / u_cloudParams; bind unconditionally
	// when that program is selected, falling back to the 2×2 white
	// placeholder so absent variants (BASE / NOISE1-only / NOISE2-only) get
	// an identity multiply (white = 1.0). The W3DShaderManager BGFX gate
	// nulls the slots for variants that don't supply the texture.
	if (prog.idx == m_progTerrain.idx)
	{
		bgfx::TextureHandle tex2 = m_placeholderTexture;
		if (m_stageTexture[2] != 0)
		{
			auto* owned = reinterpret_cast<bgfx::TextureHandle*>(m_stageTexture[2]);
			if (bgfx::isValid(*owned))
				tex2 = *owned;
		}
		bgfx::setTexture(2, m_uSampler2, tex2, m_stageSamplerFlags[2]);

		bgfx::TextureHandle tex3 = m_placeholderTexture;
		if (m_stageTexture[3] != 0)
		{
			auto* owned = reinterpret_cast<bgfx::TextureHandle*>(m_stageTexture[3]);
			if (bgfx::isValid(*owned))
				tex3 = *owned;
		}
		bgfx::setTexture(3, m_uSampler3, tex3, m_stageSamplerFlags[3]);

		bgfx::setUniform(m_uCloudParams, m_terrainCloudParams);
	}

	bgfx::setState(BuildStateMask(m_shader));
	return prog;
}

void BgfxBackend::Draw_Indexed(unsigned /*minVertexIndex*/,
                               unsigned /*numVertices*/,
                               unsigned startIndex,
                               unsigned primitiveCount)
{
	if (!m_initialized || !m_pipelineInit
	    || !bgfx::isValid(m_currentVB) || !bgfx::isValid(m_currentIB))
		return;

	const bgfx::ProgramHandle prog = ApplyDrawState(m_vbAttrMask, m_vbColor0IsBGRA);
	bgfx::setVertexBuffer(0, m_currentVB);
	bgfx::setIndexBuffer(m_currentIB, startIndex, primitiveCount * 3);
	bgfx::submit(m_pendingSubmitView, prog);
}

void BgfxBackend::Draw(unsigned startVertex, unsigned primitiveCount)
{
	if (!m_initialized || !m_pipelineInit || !bgfx::isValid(m_currentVB))
		return;

	const bgfx::ProgramHandle prog = ApplyDrawState(m_vbAttrMask, m_vbColor0IsBGRA);
	bgfx::setVertexBuffer(0, m_currentVB, startVertex, primitiveCount * 3);
	bgfx::submit(m_pendingSubmitView, prog);
}

void BgfxBackend::Draw_Triangles_Dynamic(const void* verts,
                                         unsigned vertexCount,
                                         const VertexLayoutDesc& layout,
                                         const uint16_t* indices,
                                         unsigned indexCount)
{
	if (!m_initialized || verts == nullptr || vertexCount == 0)
		return;
	InitPipelineResources();

	// [PhaseD13c] per-frame draw-call accounting. Reset by End_Scene.
	++m_phaseD13cFrameDrawCalls;
	const unsigned drawTris = (indices != nullptr && indexCount > 0)
		? (indexCount / 3)
		: (vertexCount / 3);
	m_phaseD13cFrameTris += drawTris;
	if (m_phaseD13cSourceTag < kPhaseD13cSrcCount) {
		m_phaseD13cSourceCalls[m_phaseD13cSourceTag] += 1;
		m_phaseD13cSourceTris[m_phaseD13cSourceTag]  += drawTris;
	}

	// Non-indexed form: indexCount must be 0 (or indices == nullptr). Indexed
	// form requires a triangle-count's worth of indices.
	const bool indexed = (indices != nullptr && indexCount > 0);
	if (indexed && (indexCount % 3 != 0))
		return;
	if (!indexed && (vertexCount % 3 != 0))
		return;

	bgfx::VertexLayout bLayout;
	TranslateLayout(layout, bLayout);
	const uint32_t attrMask = AttrMaskFromLayout(layout);

	// bgfx requires per-frame transient capacity reservation before alloc.
	// If the caller is trying to push more than the transient pool holds,
	// silently drop — matches DX8's "draw nothing if the dynamic VB is full"
	// failure mode. Production code should split large uploads.
	if (bgfx::getAvailTransientVertexBuffer(vertexCount, bLayout) < vertexCount)
		return;
	if (indexed && bgfx::getAvailTransientIndexBuffer(indexCount) < indexCount)
		return;

	bgfx::TransientVertexBuffer tvb;
	bgfx::allocTransientVertexBuffer(&tvb, vertexCount, bLayout);
	std::memcpy(tvb.data, verts, uint32_t(layout.stride) * vertexCount);

	bgfx::TransientIndexBuffer tib;
	if (indexed)
	{
		bgfx::allocTransientIndexBuffer(&tib, indexCount);
		std::memcpy(tib.data, indices, indexCount * sizeof(uint16_t));
	}

	const bgfx::ProgramHandle prog = ApplyDrawState(attrMask, LayoutColor0IsBGRA(layout));
	bgfx::setVertexBuffer(0, &tvb);
	if (indexed)
		bgfx::setIndexBuffer(&tib);
	bgfx::submit(m_pendingSubmitView, prog);
}

// --- Phase 5e smoke triangle -------------------------------------------------

void BgfxBackend::DrawSmokeTriangle()
{
	if (!m_initialized)
		return;
	InitPipelineResources();

	if (!m_smokeInit)
	{
		m_smokeLayout.begin()
			.add(bgfx::Attrib::Position,  3, bgfx::AttribType::Float)
			.add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
			.end();

		const bgfx::RendererType::Enum type = bgfx::getRendererType();
		bgfx::ShaderHandle vs = bgfx::createEmbeddedShader(s_embeddedShaders, type, "vs_triangle");
		bgfx::ShaderHandle fs = bgfx::createEmbeddedShader(s_embeddedShaders, type, "fs_triangle");
		m_smokeProgram = bgfx::createProgram(vs, fs, true /* destroy shaders on program release */);

		// 2x2 RGBA8 checkerboard (magenta / yellow).
		static const uint8_t texels[2*2*4] =
		{
			0xFF, 0x00, 0xFF, 0xFF,  0xFF, 0xFF, 0x00, 0xFF,
			0xFF, 0xFF, 0x00, 0xFF,  0xFF, 0x00, 0xFF, 0xFF,
		};
		m_smokeTexture = bgfx::createTexture2D(
			2, 2, false, 1, bgfx::TextureFormat::RGBA8,
			BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT | BGFX_SAMPLER_MIP_POINT
			| BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
			bgfx::copy(texels, sizeof(texels)));

		m_smokeSampler = bgfx::createUniform("s_texture", bgfx::UniformType::Sampler);

		m_smokeInit = true;
	}

	// Identity view/projection — triangle coords are already in clip space.
	// Top-right quadrant in the tst_bgfx_uber layout.
	bgfx::setViewTransform(0, kIdentity4x4, kIdentity4x4);

	struct PosUV { float x, y, z; float u, v; };
	static const PosUV kVerts[3] = {
		{ 0.1f, 0.1f, 0.0f,  0.0f, 1.0f },
		{ 0.9f, 0.1f, 0.0f,  1.0f, 1.0f },
		{ 0.5f, 0.9f, 0.0f,  0.5f, 0.0f },
	};
	static const uint16_t kIdx[3] = { 0, 1, 2 };

	if (bgfx::getAvailTransientVertexBuffer(3, m_smokeLayout) < 3
	 || bgfx::getAvailTransientIndexBuffer(3) < 3)
		return;

	bgfx::TransientVertexBuffer tvb;
	bgfx::TransientIndexBuffer  tib;
	bgfx::allocTransientVertexBuffer(&tvb, 3, m_smokeLayout);
	bgfx::allocTransientIndexBuffer(&tib, 3);
	std::memcpy(tvb.data, kVerts, sizeof(kVerts));
	std::memcpy(tib.data, kIdx,   sizeof(kIdx));

	static const float kSmokeNoColor0[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
	static const float kSmokeZero[4]     = { 0.0f, 0.0f, 0.0f, 0.0f };
	bgfx::setUniform(m_uColorFlags,   kSmokeNoColor0);
	bgfx::setUniform(m_uFogRange,     kSmokeZero);
	bgfx::setUniform(m_uFogColor,     kSmokeZero);
	bgfx::setUniform(m_uCutoutRef,    kSmokeZero);
	bgfx::setUniform(m_uShroudParams, kSmokeZero);
	bgfx::setVertexBuffer(0, &tvb);
	bgfx::setIndexBuffer(&tib);
	bgfx::setTexture(0, m_smokeSampler, m_smokeTexture);
	bgfx::setTexture(4, m_uSamplerShroud, m_placeholderTexture);
	bgfx::setState(
		BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A
		| BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS
		| BGFX_STATE_MSAA);
	bgfx::submit(0, m_smokeProgram);
}

// --- Phase 5f uber-shader smoke quads ----------------------------------------
//
// Each of the three quads below lives in one quadrant of clip space (top-left,
// bottom-left, bottom-right). Together with DrawSmokeTriangle (top-right) they
// cover the four uber-shader permutations wired up in Phase 5f:
//   solid    — position only, fragment color from uniform
//   vcolor   — position + vertex color
//   triangle — position + uv + texture (Phase 5e, the "tex" permutation)
//   tex_lit  — position + normal + vertex color + uv + directional light
//
// Each method lazy-creates its own program / vertex layout / texture / uniform
// handles on first call and releases them in Shutdown(). They share `view 0`
// with the other backend calls; the test harness issues them in series after
// Begin_Scene.

void BgfxBackend::DrawSmokeSolidQuad()
{
	if (!m_initialized)
		return;

	if (!m_solidInit)
	{
		m_solidLayout.begin()
			.add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
			.end();

		const bgfx::RendererType::Enum type = bgfx::getRendererType();
		bgfx::ShaderHandle vs = bgfx::createEmbeddedShader(s_embeddedShaders, type, "vs_solid");
		bgfx::ShaderHandle fs = bgfx::createEmbeddedShader(s_embeddedShaders, type, "fs_solid");
		m_solidProgram      = bgfx::createProgram(vs, fs, true);
		m_solidColorUniform = bgfx::createUniform("u_solidColor", bgfx::UniformType::Vec4);

		m_solidInit = true;
	}

	bgfx::setViewTransform(0, kIdentity4x4, kIdentity4x4);

	// Top-left quadrant.
	struct Pos { float x, y, z; };
	static const Pos kVerts[4] = {
		{ -0.9f,  0.1f, 0.0f },
		{ -0.1f,  0.1f, 0.0f },
		{ -0.1f,  0.9f, 0.0f },
		{ -0.9f,  0.9f, 0.0f },
	};
	static const uint16_t kIdx[6] = { 0, 1, 2,  0, 2, 3 };

	if (bgfx::getAvailTransientVertexBuffer(4, m_solidLayout) < 4
	 || bgfx::getAvailTransientIndexBuffer(6) < 6)
		return;

	bgfx::TransientVertexBuffer tvb;
	bgfx::TransientIndexBuffer  tib;
	bgfx::allocTransientVertexBuffer(&tvb, 4, m_solidLayout);
	bgfx::allocTransientIndexBuffer(&tib, 6);
	std::memcpy(tvb.data, kVerts, sizeof(kVerts));
	std::memcpy(tib.data, kIdx,   sizeof(kIdx));

	const float solidColor[4] = { 0.85f, 0.20f, 0.25f, 1.0f }; // crimson
	bgfx::setUniform(m_solidColorUniform, solidColor);

	bgfx::setVertexBuffer(0, &tvb);
	bgfx::setIndexBuffer(&tib);
	bgfx::setState(
		BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A
		| BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS
		| BGFX_STATE_MSAA);
	bgfx::submit(0, m_solidProgram);
}

void BgfxBackend::DrawSmokeVColorQuad()
{
	if (!m_initialized)
		return;
	InitPipelineResources();

	if (!m_vcolorInit)
	{
		m_vcolorLayout.begin()
			.add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
			.add(bgfx::Attrib::Color0,   4, bgfx::AttribType::Uint8, /*normalized*/ true)
			.end();

		const bgfx::RendererType::Enum type = bgfx::getRendererType();
		bgfx::ShaderHandle vs = bgfx::createEmbeddedShader(s_embeddedShaders, type, "vs_vcolor");
		bgfx::ShaderHandle fs = bgfx::createEmbeddedShader(s_embeddedShaders, type, "fs_vcolor");
		m_vcolorProgram = bgfx::createProgram(vs, fs, true);

		m_vcolorInit = true;
	}

	bgfx::setViewTransform(0, kIdentity4x4, kIdentity4x4);

	// Bottom-left quadrant. RGBA packed little-endian to match the vertex
	// layout's Uint8 normalized Color0 (bgfx wants ABGR on all backends).
	struct PosColor { float x, y, z; uint32_t abgr; };
	static const PosColor kVerts[4] = {
		{ -0.9f, -0.9f, 0.0f, 0xFF0000FFu }, // red    (BL)
		{ -0.1f, -0.9f, 0.0f, 0xFF00FF00u }, // green  (BR)
		{ -0.1f, -0.1f, 0.0f, 0xFFFF0000u }, // blue   (TR)
		{ -0.9f, -0.1f, 0.0f, 0xFFFFFFFFu }, // white  (TL)
	};
	static const uint16_t kIdx[6] = { 0, 1, 2,  0, 2, 3 };

	if (bgfx::getAvailTransientVertexBuffer(4, m_vcolorLayout) < 4
	 || bgfx::getAvailTransientIndexBuffer(6) < 6)
		return;

	bgfx::TransientVertexBuffer tvb;
	bgfx::TransientIndexBuffer  tib;
	bgfx::allocTransientVertexBuffer(&tvb, 4, m_vcolorLayout);
	bgfx::allocTransientIndexBuffer(&tib, 6);
	std::memcpy(tvb.data, kVerts, sizeof(kVerts));
	std::memcpy(tib.data, kIdx,   sizeof(kIdx));

	static const float kVColorZero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	bgfx::setUniform(m_uColorFlags, kVColorZero);
	bgfx::setUniform(m_uFogRange,   kVColorZero);
	bgfx::setUniform(m_uFogColor,   kVColorZero);
	bgfx::setVertexBuffer(0, &tvb);
	bgfx::setIndexBuffer(&tib);
	bgfx::setState(
		BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A
		| BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS
		| BGFX_STATE_MSAA);
	bgfx::submit(0, m_vcolorProgram);
}

void BgfxBackend::DrawSmokeLitQuad()
{
	if (!m_initialized)
		return;

	if (!m_litInit)
	{
		m_litLayout.begin()
			.add(bgfx::Attrib::Position,  3, bgfx::AttribType::Float)
			.add(bgfx::Attrib::Normal,    3, bgfx::AttribType::Float)
			.add(bgfx::Attrib::Color0,    4, bgfx::AttribType::Uint8, true)
			.add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
			.end();

		const bgfx::RendererType::Enum type = bgfx::getRendererType();
		bgfx::ShaderHandle vs = bgfx::createEmbeddedShader(s_embeddedShaders, type, "vs_tex_lit");
		bgfx::ShaderHandle fs = bgfx::createEmbeddedShader(s_embeddedShaders, type, "fs_tex_lit");
		m_litProgram = bgfx::createProgram(vs, fs, true);

		// 2x2 checkerboard — white / dark-gray so the lighting contribution is
		// the dominant visual rather than the albedo.
		static const uint8_t texels[2*2*4] =
		{
			0xFF, 0xFF, 0xFF, 0xFF,  0x40, 0x40, 0x40, 0xFF,
			0x40, 0x40, 0x40, 0xFF,  0xFF, 0xFF, 0xFF, 0xFF,
		};
		m_litTexture = bgfx::createTexture2D(
			2, 2, false, 1, bgfx::TextureFormat::RGBA8,
			BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT | BGFX_SAMPLER_MIP_POINT
			| BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
			bgfx::copy(texels, sizeof(texels)));

		m_litSampler    = bgfx::createUniform("s_texture",    bgfx::UniformType::Sampler);
		m_litLightDir   = bgfx::createUniform("u_lightDir",   bgfx::UniformType::Vec4);
		m_litLightColor = bgfx::createUniform("u_lightColor", bgfx::UniformType::Vec4);

		m_litInit = true;
	}

	bgfx::setViewTransform(0, kIdentity4x4, kIdentity4x4);

	// Bottom-right quadrant. Per-vertex normals fan outward so the directional
	// light (pointing +X in world) produces a visible intensity gradient across
	// the face — dark on the left, bright on the right.
	struct Vertex {
		float x, y, z;
		float nx, ny, nz;
		uint32_t abgr;
		float u, v;
	};
	static const Vertex kVerts[4] = {
		{  0.1f, -0.9f, 0.0f,  -0.7f, -0.7f, 0.15f, 0xFFFFFFFFu, 0.0f, 1.0f }, // BL
		{  0.9f, -0.9f, 0.0f,   0.7f, -0.7f, 0.15f, 0xFFFFFFFFu, 1.0f, 1.0f }, // BR
		{  0.9f, -0.1f, 0.0f,   0.7f,  0.7f, 0.15f, 0xFFFFFFFFu, 1.0f, 0.0f }, // TR
		{  0.1f, -0.1f, 0.0f,  -0.7f,  0.7f, 0.15f, 0xFFFFFFFFu, 0.0f, 0.0f }, // TL
	};
	static const uint16_t kIdx[6] = { 0, 1, 2,  0, 2, 3 };

	if (bgfx::getAvailTransientVertexBuffer(4, m_litLayout) < 4
	 || bgfx::getAvailTransientIndexBuffer(6) < 6)
		return;

	bgfx::TransientVertexBuffer tvb;
	bgfx::TransientIndexBuffer  tib;
	bgfx::allocTransientVertexBuffer(&tvb, 4, m_litLayout);
	bgfx::allocTransientIndexBuffer(&tib, 6);
	std::memcpy(tvb.data, kVerts, sizeof(kVerts));
	std::memcpy(tib.data, kIdx,   sizeof(kIdx));

	// Directional light pointing down the world +X axis (fragments whose
	// normals face -X light up brightest). w = ambient.
	const float lightDir[4]   = { 1.0f, 0.0f, 0.0f, 0.15f };
	const float lightColor[4] = { 1.0f, 0.95f, 0.85f, 0.0f };
	bgfx::setUniform(m_litLightDir,   lightDir);
	bgfx::setUniform(m_litLightColor, lightColor);

	bgfx::setTransform(kIdentity4x4); // u_model identity so normal transform is a no-op
	bgfx::setVertexBuffer(0, &tvb);
	bgfx::setIndexBuffer(&tib);
	bgfx::setTexture(0, m_litSampler, m_litTexture);
	bgfx::setState(
		BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A
		| BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS
		| BGFX_STATE_MSAA);
	bgfx::submit(0, m_litProgram);
}
