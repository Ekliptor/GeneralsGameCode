/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
*/

#include "MeshDirectRender.h"
#include "BGFXDevice/Common/BgfxBackend.h"

#include "mesh.h"
#include "meshmdl.h"
#include "meshmatdesc.h"
#include "meshgeometry.h"
#include "rendobj.h"
#include "htree.h"
#include "rinfo.h"
#include "shader.h"
#include "vertmaterial.h"
#include "texture.h"
#include "dx8wrapper.h"
#include "WW3D2/IRenderBackend.h"
#include "WW3D2/RenderBackendRuntime.h"
#include "WW3D2/BackendDescriptors.h"

#include "matrix3d.h"
#include "vector3.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <vector>

// Phase D11: shared counter, defined here in Core/ so both per-target
// mesh.cpp + ww3d.cpp pairs see the same symbol via the extern in
// MeshDirectRender.h.
int g_PhaseD11_StaticSortDeferCount = 0;

namespace WW3D2 {

namespace {

struct DirectVert
{
	float    pos[3];
	float    norm[3];
	uint32_t diffuse;
	float    uv0[2];
	float    uv1[2];
};
static_assert(sizeof(DirectVert) == 44, "DirectVert layout drift");

VertexLayoutDesc BuildLayout(bool includeUV1)
{
	VertexLayoutDesc d;
	d.stride    = sizeof(DirectVert);
	d.attrCount = includeUV1 ? 5 : 4;
	d.attrs[0]  = { VertexAttributeDesc::SEM_POSITION,  VertexAttributeDesc::TYPE_FLOAT32,               3, 0,  0 };
	d.attrs[1]  = { VertexAttributeDesc::SEM_NORMAL,    VertexAttributeDesc::TYPE_FLOAT32,               3, 0, 12 };
	d.attrs[2]  = { VertexAttributeDesc::SEM_COLOR0,    VertexAttributeDesc::TYPE_UINT8_BGRA_NORMALIZED, 4, 0, 24 };
	d.attrs[3]  = { VertexAttributeDesc::SEM_TEXCOORD0, VertexAttributeDesc::TYPE_FLOAT32,               2, 0, 28 };
	if (includeUV1)
		d.attrs[4] = { VertexAttributeDesc::SEM_TEXCOORD1, VertexAttributeDesc::TYPE_FLOAT32,            2, 0, 36 };
	return d;
}

uint32_t ScaleColorAlpha(uint32_t bgra, float scale)
{
	const float a = static_cast<float>((bgra >> 24) & 0xFFu) * scale;
	const uint32_t ai = static_cast<uint32_t>(std::clamp(a + 0.5f, 0.0f, 255.0f));
	return (bgra & 0x00FFFFFFu) | (ai << 24);
}

uint32_t ScaleColorRGB(uint32_t bgra, float scale)
{
	const uint32_t r = static_cast<uint32_t>(std::clamp(static_cast<float>((bgra >> 16) & 0xFFu) * scale + 0.5f, 0.0f, 255.0f));
	const uint32_t g = static_cast<uint32_t>(std::clamp(static_cast<float>((bgra >>  8) & 0xFFu) * scale + 0.5f, 0.0f, 255.0f));
	const uint32_t b = static_cast<uint32_t>(std::clamp(static_cast<float>( bgra        & 0xFFu) * scale + 0.5f, 0.0f, 255.0f));
	return (bgra & 0xFF000000u) | (r << 16) | (g << 8) | b;
}

// Single-frame, single-thread scratch — re-used across mesh draws.
std::vector<DirectVert> g_vertScratch;
std::vector<uint16_t>   g_idxScratch;
std::vector<Vector3>    g_skinPos;
std::vector<Vector3>    g_skinNorm;

#ifdef BGFX_PHASE_DIAGNOSTICS
// Phase D11 diagnostic logger — fires once per unique mesh-name encountered
// by Render_Mesh_Direct_Bgfx. Mirrors the Surface_Warn_Once pattern in
// surfaceclass.cpp. Output is grep-able via "[PhaseD11:directsubmit]".
void Diag_LogDirectSubmit_Once(MeshClass& mesh, MeshModelClass* model)
{
	static std::unordered_set<std::string> seen;

	const char* name = model->Get_Name();
	if (name == nullptr) name = "<unnamed>";

	if (seen.size() >= 256 || !seen.emplace(name).second)
		return;

	const int passCount = model->Get_Pass_Count();
	const int sortLevel = model->Get_Sort_Level();

	char flagBuf[96];
	flagBuf[0] = '\0';
	auto append = [&](const char* tag) {
		if (flagBuf[0]) std::strncat(flagBuf, "|", sizeof(flagBuf) - std::strlen(flagBuf) - 1);
		std::strncat(flagBuf, tag, sizeof(flagBuf) - std::strlen(flagBuf) - 1);
	};
	if (model->Get_Flag(MeshGeometryClass::SKIN))          append("SKIN");
	if (model->Get_Flag(MeshGeometryClass::SORT))          append("SORT");
	if (model->Get_Flag(MeshGeometryClass::TWO_SIDED))     append("TWO_SIDED");
	if (model->Get_Flag(MeshGeometryClass::ALIGNED))       append("ALIGNED");
	if (model->Get_Flag(MeshGeometryClass::ORIENTED))      append("ORIENTED");
	if (model->Get_Flag(MeshGeometryClass::CAST_SHADOW))   append("CAST_SHADOW");
	if (model->Get_Flag(MeshGeometryClass::PRELIT_VERTEX)) append("PRELIT_VERTEX");
	if (model->Get_Flag(MeshGeometryClass::PRELIT_LIGHTMAP_MULTI_PASS))    append("PRELIT_LM_MP");
	if (model->Get_Flag(MeshGeometryClass::PRELIT_LIGHTMAP_MULTI_TEXTURE)) append("PRELIT_LM_MT");
	if (flagBuf[0] == '\0') std::strncpy(flagBuf, "-", sizeof(flagBuf) - 1);

	std::fprintf(stderr,
		"[PhaseD11:directsubmit] name=%s passes=%d sortLevel=%d flags=%s",
		name, passCount, sortLevel, flagBuf);

	const int kPasses = passCount > 0 ? passCount : 1;
	for (int p = 0; p < kPasses && p < MeshMatDescClass::MAX_PASSES; ++p) {
		for (int s = 0; s < MeshMatDescClass::MAX_TEX_STAGES; ++s) {
			const char* texLabel = "null";
			char texNameBuf[256];
			texNameBuf[0] = '\0';
			if (model->Has_Texture_Array(p, s)) {
				texLabel = "ARR";
			} else if (TextureClass* tex = model->Peek_Single_Texture(p, s)) {
				const char* tname = tex->Get_Texture_Name();
				if (tname != nullptr && tname[0] != '\0') {
					std::snprintf(texNameBuf, sizeof(texNameBuf), "%s", tname);
					texLabel = texNameBuf;
				} else {
					texLabel = "<noname>";
				}
			}
			std::fprintf(stderr, " p%ds%d=%s", p, s, texLabel);
		}
	}
	std::fprintf(stderr, "\n");
}
#endif

}  // namespace

const char* Direct_Submit_Status_Name(DirectSubmitStatus s)
{
	switch (s) {
		case kDirectSubmit_Submitted:           return "submitted";
		case kDirectSubmit_NoBackend:           return "no-backend";
		case kDirectSubmit_NoModel:             return "no-model";
		case kDirectSubmit_SkinNoContainer:     return "skin-no-container";
		case kDirectSubmit_SkinNoHTree:         return "skin-no-htree";
		case kDirectSubmit_EmptyGeometry:       return "empty-geometry";
		case kDirectSubmit_NoVertsOrTris:       return "no-verts-or-tris";
		case kDirectSubmit_SkinBoneOutOfRange:  return "skin-bone-oor";
	}
	return "unknown";
}

#ifdef BGFX_PHASE_DIAGNOSTICS
// [PhaseD13c] per-frame mesh-name → tris accumulator. Cleared in
// Phase_D13c_Mesh_Frame_End. Single-threaded (renderer thread).
namespace {
struct PhaseD13cMeshAcc { uint32_t calls = 0; uint32_t tris = 0; };
std::unordered_map<std::string, PhaseD13cMeshAcc>& Phase_D13c_Map()
{
	static std::unordered_map<std::string, PhaseD13cMeshAcc> s_map;
	return s_map;
}
}
#endif

void Phase_D13c_Mesh_Frame_End(unsigned frameIndex)
{
#ifdef BGFX_PHASE_DIAGNOSTICS
	auto& m = Phase_D13c_Map();
	if (frameIndex == 1 || frameIndex == 30 || frameIndex == 60 || frameIndex == 120 ||
	    frameIndex == 300 || frameIndex == 600 || frameIndex == 1200 ||
	    frameIndex == 1800 || frameIndex == 2400 || frameIndex == 3000) {
		std::vector<std::pair<std::string, PhaseD13cMeshAcc>> sorted;
		sorted.reserve(m.size());
		for (auto& kv : m) sorted.emplace_back(kv.first, kv.second);
		std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
			return a.second.tris > b.second.tris;
		});
		const size_t topN = std::min<size_t>(sorted.size(), 12);
		std::fprintf(stderr, "[PhaseD13c:meshtop] frame=%u uniqueNames=%zu top%zu:",
			frameIndex, sorted.size(), topN);
		for (size_t i = 0; i < topN; ++i) {
			std::fprintf(stderr, " %s=%u/%u", sorted[i].first.c_str(),
				sorted[i].second.calls, sorted[i].second.tris);
		}
		std::fprintf(stderr, "\n");
	}
	m.clear();
#else
	(void)frameIndex;
#endif
}

DirectSubmitStatus Render_Mesh_Direct_Bgfx(MeshClass& mesh, RenderInfoClass& rinfo)
{
	IRenderBackend* b = RenderBackendRuntime::Get_Active();
	if (b == nullptr)
		return kDirectSubmit_NoBackend;
#ifdef BGFX_PHASE_DIAGNOSTICS
	static bool s_hookRegistered = false;
	if (!s_hookRegistered) {
		BgfxBackend::Set_Frame_End_Diagnostic_Hook(&Phase_D13c_Mesh_Frame_End);
		s_hookRegistered = true;
	}
#endif
	b->Set_Source_Tag(IRenderBackend::kSrcMeshDirect);

	MeshModelClass* model = mesh.Peek_Model();
	if (model == nullptr)
		return kDirectSubmit_NoModel;

#ifdef BGFX_PHASE_DIAGNOSTICS
	{
		const char* nm = mesh.Get_Name();
		if (nm != nullptr) {
			auto& acc = Phase_D13c_Map()[nm];
			acc.calls += 1;
			acc.tris  += static_cast<uint32_t>(model->Get_Polygon_Count());
		}
	}

	Diag_LogDirectSubmit_Once(mesh, model);
#endif

	const bool isSkin = model->Get_Flag(MeshGeometryClass::SKIN);

	// Phase D10: CPU-skinned submit path. Skin meshes need an HTree
	// (held by the parent HLOD/Hierarchy) to resolve bone transforms.
	// Without one, fall through to the legacy warning path.
	const HTreeClass* htree = nullptr;
	if (isSkin) {
		RenderObjClass* container = mesh.Get_Container();
		if (container == nullptr)
			return kDirectSubmit_SkinNoContainer;
		htree = container->Get_HTree();
		if (htree == nullptr)
			return kDirectSubmit_SkinNoHTree;
	}

	const int vCount   = model->Get_Vertex_Count();
	const int triCount = model->Get_Polygon_Count();
	if (vCount <= 0 || triCount <= 0)
		return kDirectSubmit_EmptyGeometry;

	// [PhaseD13c.3] skip skin meshes whose bone-link indices exceed the
	// HTree's pivot count. In the BGFX build `WW3DAssetManager::Get_HTree`
	// is stubbed to nullptr (ww3d2_bgfx_stubs.cpp:211), which makes
	// `Animatable3DObjClass` fall back to `HTreeClass::Init_Default()`
	// (1 pivot). CPU skinning would then read OOB matrices and emit
	// garbage flat-quad triangles all over the screen. Drop the draw
	// until real HTree loading is wired (D14).
	if (isSkin && htree != nullptr) {
		const int np = htree->Num_Pivots();
		if (const uint16* blinks = model->Get_Vertex_Bone_Links()) {
			for (int i = 0; i < vCount; ++i) {
				if (blinks[i] >= np) {
#ifdef BGFX_PHASE_DIAGNOSTICS
					static std::unordered_set<std::string> skipped;
					const char* mname = mesh.Get_Name();
					if (mname == nullptr) mname = "<unnamed>";
					if (skipped.size() < 256 && skipped.emplace(mname).second) {
						std::fprintf(stderr,
							"[PhaseD13c3:skipBoneOOR] name=%s htreePivots=%d badBoneIdx=%d\n",
							mname, np, blinks[i]);
					}
#endif
					return kDirectSubmit_SkinBoneOutOfRange;
				}
			}
		}
	}

	const Vector3*   pos     = nullptr;
	const Vector3*   norm    = nullptr;
	if (isSkin) {
		g_skinPos.resize(static_cast<size_t>(vCount));
		g_skinNorm.resize(static_cast<size_t>(vCount));
		mesh.Get_Deformed_Vertices(g_skinPos.data(), g_skinNorm.data());
		pos  = g_skinPos.data();
		norm = g_skinNorm.data();
	} else {
		pos  = model->Get_Vertex_Array();
		norm = model->Get_Vertex_Normal_Array();
	}

	const unsigned*  diffuse = model->Get_Color_Array(0, /*create*/ false);
	const TriIndex*  tris    = model->Get_Polygon_Array();

	if (pos == nullptr || tris == nullptr)
		return kDirectSubmit_NoVertsOrTris;

	const float alphaOverride = rinfo.alphaOverride;
	const bool  hasAlphaOv    = (alphaOverride < 0.999f);
	const bool  isAdditiveMesh = mesh.Is_Additive();

	auto fillPassVerts = [&](int pass) -> VertexLayoutDesc {
		const Vector2* uv0 = model->Get_UV_Array(pass, 0);
		if (uv0 == nullptr)
			uv0 = model->Get_UV_Array_By_Index(0);
		const Vector2* uv1 = model->Get_UV_Array(pass, 1);

		g_vertScratch.resize(static_cast<size_t>(vCount));
		for (int i = 0; i < vCount; ++i)
		{
			DirectVert& v = g_vertScratch[i];
			v.pos[0]  = pos[i].X;
			v.pos[1]  = pos[i].Y;
			v.pos[2]  = pos[i].Z;
			v.norm[0] = norm ? norm[i].X : 0.f;
			v.norm[1] = norm ? norm[i].Y : 0.f;
			v.norm[2] = norm ? norm[i].Z : 1.f;
			uint32_t col = diffuse ? diffuse[i] : 0xFFFFFFFFu;
			if (hasAlphaOv)
				col = isAdditiveMesh ? ScaleColorRGB(col, alphaOverride) : ScaleColorAlpha(col, alphaOverride);
			v.diffuse = col;
			v.uv0[0]  = uv0 ? uv0[i].X : 0.f;
			v.uv0[1]  = uv0 ? uv0[i].Y : 0.f;
			v.uv1[0]  = uv1 ? uv1[i].X : 0.f;
			v.uv1[1]  = uv1 ? uv1[i].Y : 0.f;
		}
		return BuildLayout(uv1 != nullptr);
	};

	auto applyAlphaOverrideShader = [&](ShaderClass s) -> ShaderClass {
		if (hasAlphaOv && !isAdditiveMesh)
		{
			s.Set_Src_Blend_Func(ShaderClass::SRCBLEND_SRC_ALPHA);
			s.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA);
		}
		return s;
	};

	g_idxScratch.resize(static_cast<size_t>(triCount) * 3u);
	for (int i = 0; i < triCount; ++i)
	{
		g_idxScratch[i * 3 + 0] = static_cast<uint16_t>(tris[i].I);
		g_idxScratch[i * 3 + 1] = static_cast<uint16_t>(tris[i].J);
		g_idxScratch[i * 3 + 2] = static_cast<uint16_t>(tris[i].K);
	}

#ifdef BGFX_PHASE_DIAGNOSTICS
	{
		static std::unordered_set<std::string> seenBbox;
		const char* mname = mesh.Get_Name();
		if (mname == nullptr) mname = "<unnamed>";
		if (seenBbox.size() < 256 && seenBbox.emplace(mname).second) {
			float minX = pos[0].X, maxX = pos[0].X;
			float minY = pos[0].Y, maxY = pos[0].Y;
			float minZ = pos[0].Z, maxZ = pos[0].Z;
			for (int i = 1; i < vCount; ++i) {
				if (pos[i].X < minX) minX = pos[i].X; else if (pos[i].X > maxX) maxX = pos[i].X;
				if (pos[i].Y < minY) minY = pos[i].Y; else if (pos[i].Y > maxY) maxY = pos[i].Y;
				if (pos[i].Z < minZ) minZ = pos[i].Z; else if (pos[i].Z > maxZ) maxZ = pos[i].Z;
			}
			std::fprintf(stderr,
				"[PhaseD13c2:bbox] name=%s skin=%d verts=%d ext=(%.2f,%.2f,%.2f)\n",
				mname, isSkin ? 1 : 0, vCount, maxX - minX, maxY - minY, maxZ - minZ);
		}
	}
#endif

	const int passCount = model->Get_Pass_Count();
	const bool needsMultiPass = (passCount > 1);
	const bool needsArray =
		model->Has_Texture_Array(0, 0) || model->Has_Texture_Array(0, 1)
		|| model->Has_Shader_Array(0);

	if (!needsMultiPass && !needsArray)
	{
		const VertexLayoutDesc layout = fillPassVerts(0);
		if (VertexMaterialClass* vmat = model->Peek_Material(0, 0))
			DX8Wrapper::Set_Material(vmat);
		if (TextureClass* tex0 = model->Peek_Single_Texture(0, 0))
			DX8Wrapper::Set_Texture(0, tex0);
		else
			DX8Wrapper::Set_Texture(0, static_cast<TextureBaseClass*>(nullptr));
		if (TextureClass* tex1 = model->Peek_Single_Texture(0, 1))
			DX8Wrapper::Set_Texture(1, tex1);
		else
			DX8Wrapper::Set_Texture(1, static_cast<TextureBaseClass*>(nullptr));
		DX8Wrapper::Set_Shader(applyAlphaOverrideShader(model->Get_Single_Shader(0)));
		if (hasAlphaOv && !isAdditiveMesh)
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHAREF, static_cast<unsigned>(0x60 * alphaOverride));

		DX8Wrapper::Set_Transform(D3DTS_WORLD,
		                          isSkin ? Matrix3D::Identity : mesh.Get_Transform());

		if (rinfo.light_environment != nullptr)
			DX8Wrapper::Set_Light_Environment(rinfo.light_environment);

		DX8Wrapper::Apply_Render_State_Changes();
		b->Draw_Triangles_Dynamic(
			g_vertScratch.data(),
			static_cast<unsigned>(vCount),
			layout,
			g_idxScratch.data(),
			static_cast<unsigned>(g_idxScratch.size()));
		if (hasAlphaOv && !isAdditiveMesh)
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHAREF, 0x60);

		return kDirectSubmit_Submitted;
	}

#ifdef BGFX_PHASE_DIAGNOSTICS
	{
		static std::unordered_set<std::string> seenSlow;
		const char* mname = model->Get_Name();
		if (mname == nullptr) mname = "<unnamed>";
		if (seenSlow.size() < 64 && seenSlow.emplace(mname).second) {
			std::fprintf(stderr,
				"[PhaseD12:slowpath] name=%s passes=%d arr00=%d arr01=%d shArr0=%d\n",
				mname, passCount,
				model->Has_Texture_Array(0, 0) ? 1 : 0,
				model->Has_Texture_Array(0, 1) ? 1 : 0,
				model->Has_Shader_Array(0) ? 1 : 0);
		}
	}
#endif
	const Matrix3D worldXform =
		isSkin ? Matrix3D::Identity : mesh.Get_Transform();
	const int kPasses = passCount > 0 ? passCount : 1;

	for (int pass = 0; pass < kPasses && pass < MeshMatDescClass::MAX_PASSES; ++pass)
	{
		const VertexLayoutDesc layout = fillPassVerts(pass);
		if (VertexMaterialClass* vmat = model->Peek_Material(0, pass))
			DX8Wrapper::Set_Material(vmat);

		const bool arrayShader = model->Has_Shader_Array(pass);
		ShaderClass passShader = applyAlphaOverrideShader(arrayShader
			? model->Get_Shader(0, pass)
			: model->Get_Single_Shader(pass));
		DX8Wrapper::Set_Shader(passShader);
		if (hasAlphaOv && !isAdditiveMesh)
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHAREF, static_cast<unsigned>(0x60 * alphaOverride));

		const bool arrayTex0 = model->Has_Texture_Array(pass, 0);
		const bool arrayTex1 = model->Has_Texture_Array(pass, 1);

		if (!arrayTex0 && !arrayTex1 && !arrayShader)
		{
			if (TextureClass* tex0 = model->Peek_Single_Texture(pass, 0))
				DX8Wrapper::Set_Texture(0, tex0);
			else
				DX8Wrapper::Set_Texture(0, static_cast<TextureBaseClass*>(nullptr));
			if (TextureClass* tex1 = model->Peek_Single_Texture(pass, 1))
				DX8Wrapper::Set_Texture(1, tex1);
			else
				DX8Wrapper::Set_Texture(1, static_cast<TextureBaseClass*>(nullptr));

			DX8Wrapper::Set_Transform(D3DTS_WORLD, worldXform);
			if (rinfo.light_environment != nullptr)
				DX8Wrapper::Set_Light_Environment(rinfo.light_environment);
			DX8Wrapper::Apply_Render_State_Changes();
			b->Draw_Triangles_Dynamic(
				g_vertScratch.data(),
				static_cast<unsigned>(vCount),
				layout,
				g_idxScratch.data(),
				static_cast<unsigned>(g_idxScratch.size()));
		}
		else
		{
			int runStart = 0;
			TextureClass* runTex0 = model->Peek_Texture(0, pass, 0);
			TextureClass* runTex1 = arrayTex1
				? model->Peek_Texture(0, pass, 1)
				: model->Peek_Single_Texture(pass, 1);
			ShaderClass runShader = passShader;

			auto submitRun = [&](int endTri) {
				DX8Wrapper::Set_Shader(runShader);
				if (hasAlphaOv && !isAdditiveMesh)
					DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHAREF, static_cast<unsigned>(0x60 * alphaOverride));
				if (runTex0)
					DX8Wrapper::Set_Texture(0, runTex0);
				else
					DX8Wrapper::Set_Texture(0, static_cast<TextureBaseClass*>(nullptr));
				if (runTex1)
					DX8Wrapper::Set_Texture(1, runTex1);
				else
					DX8Wrapper::Set_Texture(1, static_cast<TextureBaseClass*>(nullptr));
				DX8Wrapper::Set_Transform(D3DTS_WORLD, worldXform);
				if (rinfo.light_environment != nullptr)
					DX8Wrapper::Set_Light_Environment(rinfo.light_environment);
				DX8Wrapper::Apply_Render_State_Changes();
				const int runLen = endTri - runStart;
				if (runLen > 0) {
					b->Draw_Triangles_Dynamic(
						g_vertScratch.data(),
						static_cast<unsigned>(vCount),
						layout,
						&g_idxScratch[static_cast<size_t>(runStart) * 3u],
						static_cast<unsigned>(runLen) * 3u);
				}
			};

			for (int i = 1; i < triCount; ++i)
			{
				TextureClass* t0 = model->Peek_Texture(i, pass, 0);
				TextureClass* t1 = arrayTex1
					? model->Peek_Texture(i, pass, 1)
					: runTex1;
				const ShaderClass triShader = arrayShader
					? applyAlphaOverrideShader(model->Get_Shader(i, pass))
					: runShader;
				const bool shaderChanged = arrayShader
					&& (triShader.Get_Bits() != runShader.Get_Bits());
				if (t0 != runTex0 || t1 != runTex1 || shaderChanged) {
					submitRun(i);
					runStart = i;
					runTex0 = t0;
					runTex1 = t1;
					if (shaderChanged)
						runShader = triShader;
				}
			}
			submitRun(triCount);
		}
		if (hasAlphaOv && !isAdditiveMesh)
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHAREF, 0x60);
	}

	return kDirectSubmit_Submitted;
}

}  // namespace WW3D2
