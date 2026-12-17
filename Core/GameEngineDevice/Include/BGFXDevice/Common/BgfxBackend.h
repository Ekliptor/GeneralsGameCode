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

#pragma once

#include "WW3D2/IRenderBackend.h"
#include "WW3D2/BackendDescriptors.h"

#include <bgfx/bgfx.h>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

class BgfxBackend final : public IRenderBackend
{
public:
	BgfxBackend() = default;
	~BgfxBackend() override;

	bool Init(void* windowHandle, int width, int height, bool windowed) override;
	void Shutdown() override;
	bool Reset(int width, int height, bool windowed) override;

	void Begin_Scene() override;
	void End_Scene(bool flip) override;
	void Clear(bool color, bool depth, const Vector4& clearColor, float z) override;

	void Set_World_Transform(const float m[16]) override;
	void Set_View_Transform(const float m[16]) override;
	void Set_Projection_Transform(const float m[16]) override;

	void Set_Shader(const ShaderStateDesc& shader) override;
	void Set_Material(const MaterialDesc& material) override;
	void Set_Light(unsigned index, const LightDesc* light) override;
	void Set_Scene_Ambient(const float rgb[3]) override;

	uintptr_t Create_Texture_RGBA8(const void* pixels,
	                               uint16_t width,
	                               uint16_t height,
	                               bool mipmap) override;
	uintptr_t Create_Texture_From_Memory(const void* data, uint32_t size) override;
	void Update_Texture_RGBA8(uintptr_t handle, const void* pixels, uint16_t width, uint16_t height) override;
	void Destroy_Texture(uintptr_t handle) override;
	void Set_Texture(unsigned stage, uintptr_t handle) override;
	void Set_Sampler_State(unsigned stage, const SamplerStateDesc& sampler) override;
	uint8_t Texture_Mip_Count(uintptr_t handle) override;
	void Get_Texture_Size(uintptr_t handle, uint16_t& outW, uint16_t& outH) override;

	void Set_Vertex_Buffer(const void* data,
	                       unsigned vertexCount,
	                       const VertexLayoutDesc& layout) override;
	void Set_Index_Buffer(const uint16_t* data, unsigned indexCount) override;

	void Set_Viewport(int16_t x, int16_t y,
	                  uint16_t width, uint16_t height) override;

	void Draw_Indexed(unsigned minVertexIndex, unsigned numVertices,
	                  unsigned startIndex, unsigned primitiveCount) override;
	void Draw(unsigned startVertex, unsigned primitiveCount) override;
	void Draw_Triangles_Dynamic(const void* verts, unsigned vertexCount,
	                            const VertexLayoutDesc& layout,
	                            const uint16_t* indices, unsigned indexCount) override;

	uintptr_t Create_Render_Target(uint16_t width, uint16_t height, bool hasDepth) override;
	void Destroy_Render_Target(uintptr_t handle) override;
	void Set_Render_Target(uintptr_t handle) override;
	uintptr_t Get_Render_Target_Texture(uintptr_t handle) override;
	bool Capture_Render_Target(uintptr_t handle, void* pixels, uint32_t byteCapacity) override;
	bool Request_Back_Buffer_Screenshot(const char* path, int jpegQuality = 90) override;

	const char* Backend_Name() const override { return "bgfx"; }

	// Phase D5 — terrain-pass shader override. Set to true around terrain
	// submits so SelectProgram uses m_progTerrain (base atlas + alpha-edge
	// mix), false otherwise. Cheaper than expanding ShaderStateDesc with a
	// "shader-class hint" field since terrain is currently the only caller
	// that needs a non-uber program.
	void Set_Terrain_Pass_Active(bool on) override { m_terrainPassActive = on; }

	// Phase D6 — cloud / lightmap overlay parameters. Pushed into
	// u_cloudParams (xy = animated cloud offset, z = STRETCH_FACTOR) on
	// every terrain draw; consumed in the vertex shader to project
	// world-space XY into the cloud / lightmap atlases.
	void Set_Terrain_Cloud_Params(float xOffset, float yOffset, float stretch) override
	{
		m_terrainCloudParams[0] = xOffset;
		m_terrainCloudParams[1] = yOffset;
		m_terrainCloudParams[2] = stretch;
		m_terrainCloudParams[3] = 0.0f;
	}

	void Set_Shroud_Params(uintptr_t texHandle,
	                       float offsetX, float offsetY,
	                       float invW, float invH) override
	{
		m_shroudTexHandle  = texHandle;
		m_shroudParams[0]  = offsetX;
		m_shroudParams[1]  = offsetY;
		m_shroudParams[2]  = invW;
		m_shroudParams[3]  = invH;
	}

	// Optional frame-end diagnostic callback registered by WW3D2 (MeshDirectRender)
	// so corei_bgfx stays decoupled from higher WW3D2 libraries for standalone tests.
	using FrameEndDiagnosticHook = void (*)(unsigned frameIndex);
	static void Set_Frame_End_Diagnostic_Hook(FrameEndDiagnosticHook hook);

	// Smoke-test entry points from Phase 5e/5f. Each lazy-initializes its own
	// program/layout/textures, submits one primitive at a hardcoded NDC
	// quadrant, and releases resources in Shutdown(). Not part of
	// IRenderBackend.
	void DrawSmokeTriangle();
	void DrawSmokeSolidQuad();
	void DrawSmokeVColorQuad();
	void DrawSmokeLitQuad();

public:
	// Phase 5i — the game configures viewports and scissor rects in LOGICAL
	// game pixels (e.g. 800x600) while the bgfx back-buffer is the real
	// drawable size (3008x1692 on a fullscreen Retina display). Without a
	// scale the default viewport covers the full framebuffer but explicit
	// Set_Viewport(0,0,800,600) calls collapse the render into the top-left
	// corner, leaving the rest as the clear color (the "pink border"). This
	// setter stores the logical dims so Set_Viewport can scale by
	// physical/logical. A value of 0 disables scaling (1:1 mapping).
	void Set_Logical_Resolution(int logicalW, int logicalH);

	// Read the backbuffer's pixel size and the currently-configured logical
	// resolution. Used by consumers that need to derive the display scale
	// factor (e.g. HiDPI font rasterization).
	void Get_Back_Buffer_Size(int& outW, int& outH) const override { outW = m_width;    outH = m_height;   }
	void Get_Logical_Resolution(int& outW, int& outH) const override { outW = m_logicalW; outH = m_logicalH; }

private:
	bool m_initialized = false;
	int m_width = 0;
	int m_height = 0;
	// Logical game resolution. Zero means "no scale, inputs already in
	// back-buffer pixels" (keeps the smoke tests and any future 1:1 cases
	// working without special-casing).
	int m_logicalW = 0;
	int m_logicalH = 0;

	// ---- Phase 5e/5f smoke-test resources --------------------------------

	bool m_smokeInit = false;
	bgfx::VertexLayout m_smokeLayout;
	bgfx::ProgramHandle m_smokeProgram = BGFX_INVALID_HANDLE;
	bgfx::TextureHandle m_smokeTexture = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_smokeSampler = BGFX_INVALID_HANDLE;

	bool m_solidInit = false;
	bgfx::VertexLayout m_solidLayout;
	bgfx::ProgramHandle m_solidProgram = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_solidColorUniform = BGFX_INVALID_HANDLE;

	bool m_vcolorInit = false;
	bgfx::VertexLayout m_vcolorLayout;
	bgfx::ProgramHandle m_vcolorProgram = BGFX_INVALID_HANDLE;

	bool m_litInit = false;
	bgfx::VertexLayout m_litLayout;
	bgfx::ProgramHandle m_litProgram = BGFX_INVALID_HANDLE;
	bgfx::TextureHandle m_litTexture = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_litSampler = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_litLightDir = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_litLightColor = BGFX_INVALID_HANDLE;

	// ---- Phase 5g IRenderBackend state -----------------------------------

	void InitPipelineResources();   // lazy, first Set_*_Buffer call
	void DestroyPipelineResources();

	// Phase 5m — shared setup for all draw paths. Applies view/proj, world
	// transform, program selection, solid-color uniform, light uniforms
	// (multi-lit only), both texture stages, and the state mask. Caller does
	// setVertexBuffer + setIndexBuffer + submit afterwards. `attrMask` comes
	// from the caller's currently-bound vertex layout.
	bgfx::ProgramHandle ApplyDrawState(uint32_t attrMask, bool color0IsBGRA);

	bool m_pipelineInit = false;

	// Uber programs (shared with the smoke methods above, but loaded via
	// separate handles for the production path to avoid depending on lazy-
	// init order). Populated in InitPipelineResources().
	bgfx::ProgramHandle m_progSolid   = BGFX_INVALID_HANDLE;
	bgfx::ProgramHandle m_progVColor  = BGFX_INVALID_HANDLE;
	bgfx::ProgramHandle m_progTex     = BGFX_INVALID_HANDLE;
	bgfx::ProgramHandle m_progTexMLit = BGFX_INVALID_HANDLE;  // Phase 5l: N-slot directional lighting
	bgfx::ProgramHandle m_progTex2    = BGFX_INVALID_HANDLE;  // Phase 5k: two-stage modulate
	bgfx::ProgramHandle m_progTerrain = BGFX_INVALID_HANDLE;  // Phase D5: base atlas + alpha-edge mix * vColor

	// Shared uniforms (one-time allocation on init).
	bgfx::UniformHandle m_uSolidColor    = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_uSampler       = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_uSampler1      = BGFX_INVALID_HANDLE;  // Phase 5k: stage-1 sampler
	bgfx::UniformHandle m_uLightDirArr   = BGFX_INVALID_HANDLE;  // Phase 5l: vec4[kMaxLights]
	bgfx::UniformHandle m_uLightColorArr = BGFX_INVALID_HANDLE;  // Phase 5l: vec4[kMaxLights]
	bgfx::UniformHandle m_uLightPosArr   = BGFX_INVALID_HANDLE;  // Phase 5h.9: vec4[kMaxLights] xyz=pos, w=range(0=directional)
	bgfx::UniformHandle m_uLightSpotArr  = BGFX_INVALID_HANDLE;  // Phase 5h.10: vec4[kMaxLights] xyz=spotDir, w=outerCos(<0=not spot)
	bgfx::UniformHandle m_uLightSpecArr  = BGFX_INVALID_HANDLE;  // Phase 5h.11: vec4[kMaxLights] rgb=per-light specular color
	bgfx::UniformHandle m_uMaterialSpec  = BGFX_INVALID_HANDLE;  // Phase 5h.11: vec4 rgb=matSpec, w=power
	bgfx::UniformHandle m_uCutoutRef     = BGFX_INVALID_HANDLE;  // Phase 5n: .x = cutout threshold (u_cutoutRef)
	bgfx::UniformHandle m_uFogColor      = BGFX_INVALID_HANDLE;  // Phase 5o: rgb fog color
	bgfx::UniformHandle m_uFogRange      = BGFX_INVALID_HANDLE;  // Phase 5o: .x=start, .y=end, .z=enable
	bgfx::UniformHandle m_uSampler2      = BGFX_INVALID_HANDLE;  // Phase D6: stage-2 sampler (cloud)
	bgfx::UniformHandle m_uSampler3      = BGFX_INVALID_HANDLE;  // Phase D6: stage-3 sampler (lightmap/noise)
	bgfx::UniformHandle m_uCloudParams   = BGFX_INVALID_HANDLE;  // Phase D6: .xy=(xOff,yOff), .z=STRETCH_FACTOR
	bgfx::UniformHandle m_uSamplerShroud = BGFX_INVALID_HANDLE;  // stage-4 sampler (world-space shroud)
	bgfx::UniformHandle m_uShroudParams  = BGFX_INVALID_HANDLE;  // .xy=(offX,offY), .zw=(invW,invH)
	bgfx::UniformHandle m_uColorFlags    = BGFX_INVALID_HANDLE;  // .x=noColor0, .y=swizzleBGRA
	bgfx::UniformHandle m_uMatAmbient    = BGFX_INVALID_HANDLE;  // .rgb=matAmbient, .w=useSceneAmbientRGB
	bgfx::UniformHandle m_uMatEmissive   = BGFX_INVALID_HANDLE;  // .rgb=matEmissive
	bgfx::UniformHandle m_uSceneAmbient  = BGFX_INVALID_HANDLE;  // .rgb=sceneAmbient

	// 2×2 white placeholder — bound by default and by Set_Texture until
	// real TextureBaseClass ↔ bgfx integration lands in Phase 5i.
	bgfx::TextureHandle m_placeholderTexture = BGFX_INVALID_HANDLE;

	// Cached descriptor state.
	float m_worldMtx[16] = {
		1.f,0.f,0.f,0.f, 0.f,1.f,0.f,0.f, 0.f,0.f,1.f,0.f, 0.f,0.f,0.f,1.f };

	// Phase D part 4 — split per-mode (3D vs 2D) view+proj caches.
	// bgfx::setViewTransform is per-view: the LAST upload before
	// bgfx::frame() applies to ALL submits to that view ID. Routing 3D to
	// kView3D and 2D to kView2D keeps them independent so the 2D HUD's
	// identity/ortho transform doesn't overwrite the 3D camera.
	//
	// Phase D17 — kView3DPart added so PointGroupClass particle submits
	// (which CPU-pretransform vertices to view space and then poke
	// VIEW=identity into the pipeline) don't clobber kView3D's camera
	// view at frame() time. Particle draws are routed here when
	// `m_phaseD13cSourceTag == kSrcParticle`. Order: kView3D → kView3DPart
	// → kView2D so particles draw above terrain/meshes but below HUD.
	static constexpr uint16_t kView3D     = 0;   // backbuffer 3D scene
	static constexpr uint16_t kView2D     = 1;   // backbuffer 2D HUD/menu overlay
	static constexpr uint16_t kView3DPart = 2;   // backbuffer 3D particle overlay
	float m_view3DMtx[16] = {
		1.f,0.f,0.f,0.f, 0.f,1.f,0.f,0.f, 0.f,0.f,1.f,0.f, 0.f,0.f,0.f,1.f };
	float m_proj3DMtx[16] = {
		1.f,0.f,0.f,0.f, 0.f,1.f,0.f,0.f, 0.f,0.f,1.f,0.f, 0.f,0.f,0.f,1.f };
	float m_view2DMtx[16] = {
		1.f,0.f,0.f,0.f, 0.f,1.f,0.f,0.f, 0.f,0.f,1.f,0.f, 0.f,0.f,0.f,1.f };
	float m_proj2DMtx[16] = {
		1.f,0.f,0.f,0.f, 0.f,1.f,0.f,0.f, 0.f,0.f,1.f,0.f, 0.f,0.f,0.f,1.f };
	float m_view3DPartMtx[16] = {
		1.f,0.f,0.f,0.f, 0.f,1.f,0.f,0.f, 0.f,0.f,1.f,0.f, 0.f,0.f,0.f,1.f };
	float m_proj3DPartMtx[16] = {
		1.f,0.f,0.f,0.f, 0.f,1.f,0.f,0.f, 0.f,0.f,1.f,0.f, 0.f,0.f,0.f,1.f };
	bool m_view3DDirty     = true;
	bool m_view2DDirty     = true;
	bool m_view3DPartDirty = true;
	bool m_active2D    = false;        // latched by Set_Projection_Transform
	// Phase G2 — set by Set_View_Transform when the latest non-UI view write was
	// identity. Routes the corresponding draw to kView3DPart instead of kView3D
	// so callers that pre-transform vertices to view-space (LineGroup,
	// SegLineRenderer, StreakRender, W3DSnow, W3DSmudge, Dazzle) don't poison
	// kView3D's camera matrix and black out the entire 3D viewport.
	bool m_lastNonUIViewIsIdentity = false;
	uint16_t m_pendingSubmitView = 0;  // set by ApplyDrawState; read by submit sites

	// Phase D5 — set/cleared by W3DShaderManager around terrain draws.
	// SelectProgram routes to m_progTerrain when this is true and the
	// vertex layout has the required attributes (Color0 + UV0 + UV1).
	bool m_terrainPassActive = false;

	// Phase D6 — terrain cloud / lightmap state, populated by the
	// W3DShaderManager BGFX gate via Set_Terrain_Cloud_Params and pushed as
	// u_cloudParams whenever m_progTerrain is the selected program.
	float m_terrainCloudParams[4] = { 0.f, 0.f, 0.f, 0.f };
	uintptr_t m_shroudTexHandle   = 0;
	float m_shroudParams[4]       = { 0.f, 0.f, 0.f, 0.f };

	bool  m_hasSceneAmbient       = false;
	float m_sceneAmbient[3]       = { 0.f, 0.f, 0.f };

	ShaderStateDesc m_shader;
	MaterialDesc m_material;

	// Phase 5l — up to 4 directional light slots. `m_lightEnabled[i]` tracks
	// which slots are active; disabled slots upload as zero-color so the
	// shader's accumulation loop degenerates to a no-op on them.
	static constexpr unsigned kMaxLights = 4;
	bool      m_lightEnabled[kMaxLights] = { false, false, false, false };
	LightDesc m_lights[kMaxLights];

	// Current VB / IB (persistent bgfx handles — replaced on subsequent
	// Set_*_Buffer or destroyed in Shutdown).
	bgfx::VertexBufferHandle m_currentVB = BGFX_INVALID_HANDLE;
	bgfx::IndexBufferHandle  m_currentIB = BGFX_INVALID_HANDLE;
	bgfx::VertexLayout       m_currentVBLayout;
	VertexLayoutDesc         m_currentVBDesc;

	// Present-attribute mask derived from the last-bound layout. Used by the
	// uber-shader selector alongside shader/material hints.
	uint32_t m_vbAttrMask = 0;
	bool     m_vbColor0IsBGRA = false;

	// Phase 5i — texture management.
	// Opaque handles returned by `Create_Texture_RGBA8` are pointers to
	// heap-allocated `bgfx::TextureHandle`s; the allocation lives until
	// `Destroy_Texture` or `Shutdown`. Tracked in `m_ownedTextures` so
	// Shutdown can free any handles the caller forgot to release.
	// `m_stageTexture` holds the currently-bound handle per texture stage;
	// 0 means "use the built-in placeholder".
	std::vector<bgfx::TextureHandle*> m_ownedTextures;
	std::unordered_set<uintptr_t>     m_liveTextures;
	std::unordered_map<uintptr_t, std::pair<uint16_t, uint16_t>> m_textureSizes;

	// Phase 5h.36 — mip-level count per owned texture. Populated by
	// `Create_Texture_RGBA8` (0 mips → 1 level, mipmap=true → runtime-genned,
	// value stored is the level count bgfx will have) and
	// `Create_Texture_From_Memory` (reads `bimg::ImageContainer::m_numMips`).
	// Removed on `Destroy_Texture`. Consumed by `Texture_Mip_Count` so
	// callers can demote their sampler mip filter when the file on disk
	// didn't actually carry a mip chain.
	std::unordered_map<uintptr_t, uint8_t> m_textureMipCounts;

	// [PhaseD13c] per-frame draw-call accounting. Reset in End_Scene.
	unsigned m_phaseD13cFrameIndex     = 0;
	unsigned m_phaseD13cFrameDrawCalls = 0;
	unsigned m_phaseD13cFrameTris      = 0;

public:
	// [PhaseD13c] callers tag their draws via Set_Source_Tag(...) (declared
	// on IRenderBackend so non-bgfx callers compile). Reset by End_Scene.
	void Set_Source_Tag(unsigned tag) override { m_phaseD13cSourceTag = tag; }
	unsigned Get_Source_Tag() const override { return m_phaseD13cSourceTag; }
private:
	static constexpr unsigned kPhaseD13cSrcCount = 9; // matches IRenderBackend::DrawSourceTag enum (0..kSrcUI2D)
	unsigned m_phaseD13cSourceTag = 0; // kSrcUnknown
	unsigned m_phaseD13cSourceTris[kPhaseD13cSrcCount]  = {0};
	unsigned m_phaseD13cSourceCalls[kPhaseD13cSrcCount] = {0};

	// Phase D6 — bumped 2 → 4 to hold cloud (stage 2) and lightmap (stage 3)
	// alongside the existing base diffuse (stage 0) and alpha-edge (stage 1).
	static constexpr unsigned kMaxTextureStages = 4;
	uintptr_t m_stageTexture[kMaxTextureStages] = { 0, 0, 0, 0 };

	// Phase 5h.34 — per-stage sampler flags in bgfx's native format. Computed
	// once per Set_Sampler_State call and passed directly to `setTexture` at
	// submit time. `UINT32_MAX` is bgfx's sentinel meaning "use the texture's
	// creation-time sampler flags" (preserving 0 as explicit bilinear+wrap+mips).
	uint32_t  m_stageSamplerFlags[kMaxTextureStages] = { UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX };

	// Phase 5p — off-screen render targets. Each RT owns a bgfx FrameBuffer
	// and a dedicated view ID; the backbuffer keeps view 0. Inside
	// ApplyDrawState / Clear / Begin_Scene we submit to `m_currentView`
	// instead of hard-coded 0. `setViewOrder` is rebuilt on every
	// Create_Render_Target / Destroy_Render_Target so all RT views submit
	// before the backbuffer.
	struct BgfxRenderTarget
	{
		bgfx::FrameBufferHandle fb       = BGFX_INVALID_HANDLE;
		bgfx::TextureHandle*    texWrap  = nullptr;   // heap wrapper of fb's color attachment
		// Phase 5q — sibling staging texture flagged BLIT_DST + READ_BACK.
		// Create_Render_Target allocates it lazily on the first Capture_
		// Render_Target call so RTs that never get captured don't pay the
		// extra texture's memory cost.
		bgfx::TextureHandle     captureTex = BGFX_INVALID_HANDLE;
		uint16_t                viewId   = 0;
		uint16_t                width    = 0;
		uint16_t                height   = 0;
	};
	std::vector<BgfxRenderTarget*> m_renderTargets;
	std::vector<uint16_t>          m_freeViewIds;
	uint16_t m_currentView = 0;   // 0 == backbuffer-3D when no RT bound
	uint16_t m_nextViewId  = 3;   // RTs allocate from 3 (kView2D=1, kView3DPart=2 reserved)

	void UpdateViewOrder();
};
