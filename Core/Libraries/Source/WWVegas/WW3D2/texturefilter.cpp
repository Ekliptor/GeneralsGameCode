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

/***********************************************************************************************
 ***              C O N F I D E N T I A L  ---  W E S T W O O D  S T U D I O S               ***
 ***********************************************************************************************
 *                                                                                             *
 *                 Project Name : WW3D                                                         *
 *                                                                                             *
 *                     $Archive:: ww3d2/texturefilter.cpp												$*
 *                                                                                             *
 *                  $Org Author:: Kenny Mitchell                                              $*
 *                                                                                             *
 *                       Author : Kenny Mitchell                                               *
 *                                                                                             *
 *                     $Modtime:: 08/05/02 1:27p                                              $*
 *                                                                                             *
 *                    $Revision:: 1                                                          $*
 *                                                                                             *
 * 08/05/02 KM Texture filter class abstraction																			*
 * - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - */

#include "texturefilter.h"

#ifndef RTS_RENDERER_DX8
#include "BackendDescriptors.h"
#include "IRenderBackend.h"
#include "RenderBackendRuntime.h"
#endif

const char* const TextureFilterClass::TextureFilterModeString[] = {
	"None",
	"Point",
	"Bilinear",
	"Trilinear",
	"Anisotropic"
};
static_assert(ARRAY_SIZE(TextureFilterClass::TextureFilterModeString) == TextureFilterClass::TEXTURE_FILTER_COUNT, "Incorrect array size");

TextureFilterClass::TextureFilterMode TextureFilterClass::getTextureFilterMode(const char* str) {
	for (int i = 0; i < TextureFilterClass::TEXTURE_FILTER_COUNT; ++i) {
		if (stricmp(str, TextureFilterClass::TextureFilterModeString[i]) == 0) {
			return (TextureFilterClass::TextureFilterMode)i;
		}
	}

	return TextureFilterClass::TEXTURE_FILTER_NONE;
}

unsigned _MinTextureFilters[MAX_TEXTURE_STAGES][TextureFilterClass::FILTER_TYPE_COUNT];
unsigned _MagTextureFilters[MAX_TEXTURE_STAGES][TextureFilterClass::FILTER_TYPE_COUNT];
unsigned _MipMapFilters[MAX_TEXTURE_STAGES][TextureFilterClass::FILTER_TYPE_COUNT];

// Phase 5h.25 — ctor is pure member-init, no DX8 API; moved above the guard
// so TextureClass (which owns a Filter) can be constructed in bgfx mode.
TextureFilterClass::TextureFilterClass(MipCountType mip_level_count)
:	TextureMinFilter(FILTER_TYPE_DEFAULT),
	TextureMagFilter(FILTER_TYPE_DEFAULT),
	UAddressMode(TEXTURE_ADDRESS_REPEAT),
	VAddressMode(TEXTURE_ADDRESS_REPEAT)
{
	if (mip_level_count!=MIP_LEVELS_1)
	{
		MipMapFilter=FILTER_TYPE_DEFAULT;
	}
	else
	{
		MipMapFilter=FILTER_TYPE_NONE;
	}
}

#ifdef RTS_RENDERER_DX8
#include "dx8wrapper.h"

unsigned _MinTextureFilters[MAX_TEXTURE_STAGES][TextureFilterClass::FILTER_TYPE_COUNT];
unsigned _MagTextureFilters[MAX_TEXTURE_STAGES][TextureFilterClass::FILTER_TYPE_COUNT];
unsigned _MipMapFilters[MAX_TEXTURE_STAGES][TextureFilterClass::FILTER_TYPE_COUNT];

//**********************************************************************************************
//! Apply filters (legacy)
/*!
*/
void TextureFilterClass::Apply(unsigned int stage)
{
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage,D3DTSS_MINFILTER,_MinTextureFilters[stage][TextureMinFilter]);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage,D3DTSS_MAGFILTER,_MagTextureFilters[stage][TextureMagFilter]);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage,D3DTSS_MIPFILTER,_MipMapFilters[stage][MipMapFilter]);

	switch (Get_U_Addr_Mode())
	{
	case TEXTURE_ADDRESS_REPEAT:
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
		break;

	case TEXTURE_ADDRESS_CLAMP:
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		break;
	}

	switch (Get_V_Addr_Mode())
	{
	case TEXTURE_ADDRESS_REPEAT:
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
		break;

	case TEXTURE_ADDRESS_CLAMP:
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		break;
	}
}

//**********************************************************************************************
//! Init filters (legacy)
/*!
*/
void TextureFilterClass::_Init_Filters(TextureFilterMode texture_filter, AnisotropicFilterMode anisotropy_level)
{
	const D3DCAPS8& dx8caps=DX8Wrapper::Get_Current_Caps()->Get_DX8_Caps();

	// TheSuperHackers @info Init zero stage filter defaults, point filtering is the lowest type for non mip filtering
	_MinTextureFilters[0][FILTER_TYPE_NONE]=D3DTEXF_POINT;
	_MagTextureFilters[0][FILTER_TYPE_NONE]=D3DTEXF_POINT;
	_MipMapFilters[0][FILTER_TYPE_NONE]=D3DTEXF_NONE;

	// Bilinear
	_MinTextureFilters[0][FILTER_TYPE_FAST]=D3DTEXF_LINEAR;
	_MagTextureFilters[0][FILTER_TYPE_FAST]=D3DTEXF_LINEAR;
	_MipMapFilters[0][FILTER_TYPE_FAST]=D3DTEXF_POINT;

	// Anisotropic - MipMap interlayer filtering only goes up to linear
	_MinTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_ANISOTROPIC;
	_MagTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_ANISOTROPIC;
	_MipMapFilters[0][FILTER_TYPE_BEST]=D3DTEXF_LINEAR;

	// TheSuperHackers @feature Mauller 08/03/2026 Add full support for all texture filtering modes;
	// None, Point, Bilinear, Trilinear, Anisotropic.
	switch (texture_filter) {

	default:
		// TheSuperHackers @info if we have an invalid filter_type, set the filtering to none
		DEBUG_CRASH(("Invalid filter type passed into TextureFilterClass::_Init_Filters()"));
		FALLTHROUGH;

	case TEXTURE_FILTER_NONE:

		_MinTextureFilters[0][FILTER_TYPE_FAST]=D3DTEXF_POINT;
		_MagTextureFilters[0][FILTER_TYPE_FAST]=D3DTEXF_POINT;
		_MipMapFilters[0][FILTER_TYPE_FAST]=D3DTEXF_NONE;

		_MinTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_POINT;
		_MagTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_POINT;
		_MipMapFilters[0][FILTER_TYPE_BEST]=D3DTEXF_NONE;
		break;

	case TEXTURE_FILTER_POINT:

		_MinTextureFilters[0][FILTER_TYPE_FAST]=D3DTEXF_POINT;
		_MagTextureFilters[0][FILTER_TYPE_FAST]=D3DTEXF_POINT;
		_MipMapFilters[0][FILTER_TYPE_FAST]=D3DTEXF_POINT;

		_MinTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_POINT;
		_MagTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_POINT;
		_MipMapFilters[0][FILTER_TYPE_BEST]=D3DTEXF_POINT;
		break;

	case TEXTURE_FILTER_BILINEAR:

		if (dx8caps.TextureFilterCaps & D3DPTFILTERCAPS_MINFLINEAR) {
			_MinTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_LINEAR;
		}
		else {
			_MinTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_POINT;
		}

		if (dx8caps.TextureFilterCaps & D3DPTFILTERCAPS_MAGFLINEAR) {
			_MagTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_LINEAR;
		}
		else {
			_MagTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_POINT;
		}

		_MipMapFilters[0][FILTER_TYPE_BEST]=D3DTEXF_POINT;
		break;

	case TEXTURE_FILTER_TRILINEAR:

		if (dx8caps.TextureFilterCaps & D3DPTFILTERCAPS_MINFLINEAR) {
			_MinTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_LINEAR;
		}
		else {
			_MinTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_POINT;
		}

		if (dx8caps.TextureFilterCaps & D3DPTFILTERCAPS_MAGFLINEAR) {
			_MagTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_LINEAR;
		}
		else {
			_MagTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_POINT;
		}

		if (dx8caps.TextureFilterCaps & D3DPTFILTERCAPS_MIPFLINEAR) {
			_MipMapFilters[0][FILTER_TYPE_BEST]=D3DTEXF_LINEAR;
		}
		else {
			// TheSuperHackers @info if only linear mipmap filtering is unsupported,
			// Trilinear filtering becomes Bilinear filtering by default
			_MipMapFilters[0][FILTER_TYPE_BEST]=D3DTEXF_POINT;
		}
		break;

	case TEXTURE_FILTER_ANISOTROPIC:

		if (dx8caps.TextureFilterCaps & (D3DPTFILTERCAPS_MINFANISOTROPIC | D3DPTFILTERCAPS_MAGFANISOTROPIC)) {
			// Set the Anisotropic filtering level for all stages
			_Set_Max_Anisotropy(anisotropy_level);
		}

		if (dx8caps.TextureFilterCaps & D3DPTFILTERCAPS_MINFANISOTROPIC) {
			_MinTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_ANISOTROPIC;
		}
		else if (dx8caps.TextureFilterCaps & D3DPTFILTERCAPS_MINFLINEAR) {
			_MinTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_LINEAR;
		}
		else {
			_MinTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_POINT;
		}

		if (dx8caps.TextureFilterCaps & D3DPTFILTERCAPS_MAGFANISOTROPIC) {
			_MagTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_ANISOTROPIC;
		}
		else if (dx8caps.TextureFilterCaps & D3DPTFILTERCAPS_MAGFLINEAR) {
			_MagTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_LINEAR;
		}
		else {
			_MagTextureFilters[0][FILTER_TYPE_BEST]=D3DTEXF_POINT;
		}

		if (dx8caps.TextureFilterCaps & D3DPTFILTERCAPS_MIPFLINEAR) {
			_MipMapFilters[0][FILTER_TYPE_BEST]=D3DTEXF_LINEAR;
		}
		else {
			_MipMapFilters[0][FILTER_TYPE_BEST]=D3DTEXF_POINT;
		}
		break;

	}


	// For stages above zero, set best filter to the same as the stage zero
	int i=1;
	for (;i<MAX_TEXTURE_STAGES;++i) {
		_MinTextureFilters[i][FILTER_TYPE_NONE]=_MinTextureFilters[0][FILTER_TYPE_NONE];
		_MagTextureFilters[i][FILTER_TYPE_NONE]=_MagTextureFilters[0][FILTER_TYPE_NONE];
		_MipMapFilters[i][FILTER_TYPE_NONE]=_MipMapFilters[0][FILTER_TYPE_NONE];

		_MinTextureFilters[i][FILTER_TYPE_FAST]=_MinTextureFilters[0][FILTER_TYPE_FAST];
		_MagTextureFilters[i][FILTER_TYPE_FAST]=_MagTextureFilters[0][FILTER_TYPE_FAST];
		_MipMapFilters[i][FILTER_TYPE_FAST]=_MipMapFilters[0][FILTER_TYPE_FAST];

		// When Anisotropic filtering is used, all stages above zero use trilinear filtering
		if (_MagTextureFilters[0][FILTER_TYPE_BEST]==D3DTEXF_ANISOTROPIC) {
			_MagTextureFilters[i][FILTER_TYPE_BEST]=D3DTEXF_LINEAR;
		}
		else {
			_MagTextureFilters[i][FILTER_TYPE_BEST]=_MagTextureFilters[0][FILTER_TYPE_BEST];
		}

		if (_MinTextureFilters[0][FILTER_TYPE_BEST]==D3DTEXF_ANISOTROPIC) {
			_MinTextureFilters[i][FILTER_TYPE_BEST]=D3DTEXF_LINEAR;
		}
		else {
			_MinTextureFilters[i][FILTER_TYPE_BEST]=_MinTextureFilters[0][FILTER_TYPE_BEST];
		}
		_MipMapFilters[i][FILTER_TYPE_BEST]=_MipMapFilters[0][FILTER_TYPE_BEST];

	}

	// Set default to best. The level of best filter mode is controlled by the input parameter.
	for (i=0;i<MAX_TEXTURE_STAGES;++i) {
		_MinTextureFilters[i][FILTER_TYPE_DEFAULT]=_MinTextureFilters[i][FILTER_TYPE_BEST];
		_MagTextureFilters[i][FILTER_TYPE_DEFAULT]=_MagTextureFilters[i][FILTER_TYPE_BEST];
		_MipMapFilters[i][FILTER_TYPE_DEFAULT]=_MipMapFilters[i][FILTER_TYPE_BEST];
	}

}


//**********************************************************************************************
//! Set mip mapping filter (legacy)
/*!
*/
void TextureFilterClass::Set_Mip_Mapping(FilterType mipmap)
{
//	if (mipmap != FILTER_TYPE_NONE && Get_Mip_Level_Count() <= 1 && Is_Initialized())
//	{
//		WWASSERT_PRINT(0, "Trying to enable MipMapping on texture w/o Mip levels!");
//		return;
//	}
	MipMapFilter=mipmap;
}

//**********************************************************************************************
//! Set anisotropic filter level
/*!
*/
void TextureFilterClass::_Set_Max_Anisotropy(AnisotropicFilterMode mode)
{
	for (int stage = 0; stage < MAX_TEXTURE_STAGES; ++stage)
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAXANISOTROPY, mode);
}

//**********************************************************************************************
//! Set default min filter (legacy)
/*!
*/
void TextureFilterClass::_Set_Default_Min_Filter(FilterType filter)
{
	for (int i=0;i<MAX_TEXTURE_STAGES;++i)
	{
		_MinTextureFilters[i][FILTER_TYPE_DEFAULT]=_MinTextureFilters[i][filter];
	}
}


//**********************************************************************************************
//! Set default mag filter (legacy)
/*!
*/
void TextureFilterClass::_Set_Default_Mag_Filter(FilterType filter)
{
	for (int i=0;i<MAX_TEXTURE_STAGES;++i)
	{
		_MagTextureFilters[i][FILTER_TYPE_DEFAULT]=_MagTextureFilters[i][filter];
	}
}

//**********************************************************************************************
//! Set default mip filter (legacy)
/*!
*/
void TextureFilterClass::_Set_Default_Mip_Filter(FilterType filter)
{
	for (int i=0;i<MAX_TEXTURE_STAGES;++i)
	{
		_MipMapFilters[i][FILTER_TYPE_DEFAULT]=_MipMapFilters[i][filter];
	}
}
#endif // RTS_RENDERER_DX8

#ifndef RTS_RENDERER_DX8
// Phase 5h.34 — bgfx-mode `TextureFilterClass` impl.
//
// Translates `FilterType` + `TxtAddrMode` into a `SamplerStateDesc` and pushes
// it to the active `IRenderBackend`. The backend caches it per stage and OR-s
// the flags into its next `setTexture` call. Matches the DX8 path's per-stage
// state semantics: Apply(stage) sets the sampler for that stage only.

namespace {

// Default anisotropy level set by `_Set_Max_Anisotropy`. 1 == off.
unsigned g_defaultMaxAnisotropy = 1;

SamplerStateDesc::Filter TranslateFilter(TextureFilterClass::FilterType t)
{
	switch (t)
	{
	case TextureFilterClass::FILTER_TYPE_NONE:     return SamplerStateDesc::FILTER_POINT;
	case TextureFilterClass::FILTER_TYPE_FAST:     return SamplerStateDesc::FILTER_LINEAR;
	case TextureFilterClass::FILTER_TYPE_BEST:
	case TextureFilterClass::FILTER_TYPE_DEFAULT:  return SamplerStateDesc::FILTER_LINEAR;
	default:                                       return SamplerStateDesc::FILTER_LINEAR;
	}
}

SamplerStateDesc::AddressMode TranslateAddress(TextureFilterClass::TxtAddrMode m)
{
	return (m == TextureFilterClass::TEXTURE_ADDRESS_CLAMP)
		? SamplerStateDesc::ADDRESS_CLAMP
		: SamplerStateDesc::ADDRESS_WRAP;
}

} // namespace

void TextureFilterClass::Apply(unsigned int stage)
{
	IRenderBackend* backend = RenderBackendRuntime::Get_Active();
	if (backend == nullptr)
		return;

	SamplerStateDesc desc;
	desc.minFilter = TranslateFilter(TextureMinFilter);
	desc.magFilter = TranslateFilter(TextureMagFilter);

	// MipMapFilter == FILTER_TYPE_NONE → mipmapping disabled (force
	// MIP_POINT + hasMips=false). Otherwise emit linear mip filtering, and
	// let the sampler code clear the MIP_LINEAR bit if `hasMips` is false.
	if (MipMapFilter == FILTER_TYPE_NONE)
	{
		desc.mipFilter = SamplerStateDesc::FILTER_POINT;
		desc.hasMips   = false;
	}
	else
	{
		desc.mipFilter = SamplerStateDesc::FILTER_LINEAR;
		desc.hasMips   = true;
	}

	desc.addressU = TranslateAddress(UAddressMode);
	desc.addressV = TranslateAddress(VAddressMode);
	desc.maxAnisotropy = static_cast<uint8_t>(g_defaultMaxAnisotropy);

	backend->Set_Sampler_State(stage, desc);
}

void TextureFilterClass::_Init_Filters(TextureFilterMode /*texture_filter*/, AnisotropicFilterMode anisotropy_level)
{
	// bgfx picks sampler state per-draw from `SamplerStateDesc` rather than
	// from a global caps-derived table; record the default anisotropy level.
	_Set_Max_Anisotropy(anisotropy_level);
}

void TextureFilterClass::_Set_Max_Anisotropy(AnisotropicFilterMode mode)
{
	g_defaultMaxAnisotropy = static_cast<unsigned>(mode);
}

void TextureFilterClass::Set_Mip_Mapping(FilterType mipmap)
{
	MipMapFilter = mipmap;
}

void TextureFilterClass::_Set_Default_Min_Filter(FilterType /*filter*/) {}
void TextureFilterClass::_Set_Default_Mag_Filter(FilterType /*filter*/) {}
void TextureFilterClass::_Set_Default_Mip_Filter(FilterType /*filter*/) {}
#endif // !RTS_RENDERER_DX8
