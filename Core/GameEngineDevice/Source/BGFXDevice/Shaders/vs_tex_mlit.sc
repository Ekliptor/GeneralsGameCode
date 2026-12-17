$input  a_position, a_normal, a_color0, a_texcoord0
$output v_color0, v_texcoord0, v_fog, v_specular, v_shroudUV

#include <bgfx_shader.sh>

// Phase 5l    — N-slot directional lighting (N = 4).
// Phase 5h.9  — point-light linear attenuation.
// Phase 5h.10 — spot-light cone mask.
// Phase 5h.11 — Blinn-Phong per-vertex specular highlights.
//
// Uniforms:
//   u_lightDirArr[i].xyz   = light direction (world, FROM light TO scene).
//   u_lightDirArr[0].w     = global ambient term (slots 1..3 .w unused).
//   u_lightColorArr[i].rgb = diffuse color * intensity (zero disables slot).
//   u_lightColorArr[i].w   = spot inner cos (only read when slot is a spot).
//   u_lightPosArr[i].xyz   = world-space position (point/spot lights).
//   u_lightPosArr[i].w     = attenuation range; 0 = directional, >0 = point/spot.
//   u_lightSpotArr[i].xyz  = spot direction (world, FROM light along cone).
//   u_lightSpotArr[i].w    = spot outer cos; <0 = not a spot.
//   u_lightSpecArr[i].rgb  = per-light specular color; zero disables specular.
//   u_materialSpec.rgb     = material specular reflectance; zero disables.
//   u_materialSpec.w       = Blinn-Phong shininess exponent (power).
//   u_matAmbient.rgb       = material ambient; .w = 1 when RGB scene ambient active.
//   u_matEmissive.rgb      = material emissive.
//   u_sceneAmbient.rgb     = RGB scene ambient (D3DRS_AMBIENT / LightEnvironment).
//   u_colorFlags           = .x = 1 if no vertex color, .y = 1 if BGRA (D3DCOLOR).
//   u_shroudParams         = .xy = (offsetX, offsetY), .zw = (invW, invH).
//
// Camera position is read from bgfx's built-in `u_invView[3].xyz` (column
// 3 of the inverse view matrix is the view's world-space origin).
uniform vec4 u_lightDirArr[4];
uniform vec4 u_lightColorArr[4];
uniform vec4 u_lightPosArr[4];
uniform vec4 u_lightSpotArr[4];
uniform vec4 u_lightSpecArr[4];
uniform vec4 u_materialSpec;
uniform vec4 u_matAmbient;
uniform vec4 u_matEmissive;
uniform vec4 u_sceneAmbient;
uniform vec4 u_fogRange;
uniform vec4 u_colorFlags;
uniform vec4 u_shroudParams;
// material.diffuse.rgb + material.opacity (already uploaded by BgfxBackend
// for every program). Folding it into v_color0 lets HOUSECOLOR meshes inherit
// the team-color tint that W3DAssetManager::Recolor_Vertex_Material writes.
uniform vec4 u_solidColor;

void main()
{
	gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));

	vec3 worldPos    = mul(u_model[0], vec4(a_position, 1.0)).xyz;
	vec3 rawNormal   = mul(u_model[0], vec4(a_normal, 0.0)).xyz;
	vec3 worldNormal = rawNormal / max(length(rawNormal), 0.0001);
	vec3 rawView     = u_invView[3].xyz - worldPos;
	vec3 viewDir     = rawView / max(length(rawView), 0.0001);

	vec3 diffuseSum = vec3_splat(0.0);
	vec3 specular   = vec3_splat(0.0);
	for (int i = 0; i < 4; ++i)
	{
		vec3 rawDirLight = u_lightDirArr[i].xyz;
		vec3 dirLight    = -(rawDirLight / max(length(rawDirLight), 0.0001));

		vec3  pointToLight = u_lightPosArr[i].xyz - worldPos;
		float pointDist    = length(pointToLight);
		vec3  pointDir     = pointToLight / max(pointDist, 0.001);

		float isPoint = step(0.0001, u_lightPosArr[i].w);
		vec3  L       = mix(dirLight, pointDir, isPoint);
		float pointAtten = clamp(1.0 - pointDist / max(u_lightPosArr[i].w, 0.001), 0.0, 1.0);
		float atten   = mix(1.0, pointAtten, isPoint);

		float isSpot     = step(0.0, u_lightSpotArr[i].w);
		vec3  rawSpotDir = u_lightSpotArr[i].xyz;
		vec3  spotDir    = rawSpotDir / max(length(rawSpotDir), 0.0001);
		float spotCos   = dot(spotDir, -L);
		float outerCos  = u_lightSpotArr[i].w;
		float innerCos  = u_lightColorArr[i].w;
		float spotMask  = smoothstep(outerCos, max(innerCos, outerCos + 0.001), spotCos);
		float coneMask  = mix(1.0, spotMask, isSpot);

		float ndotl = max(dot(worldNormal, L), 0.0);
		float common = atten * coneMask;
		diffuseSum += u_lightColorArr[i].rgb * ndotl * common;

		// Phase 5h.11 — Blinn-Phong. Only compute when the slot contributes
		// any specular + diffuse (ndotl > 0 avoids the GPU doing pow() for
		// back-facing fragments whose highlight is behind the surface).
		vec3  rawH   = L + viewDir;
		vec3  H      = rawH / max(length(rawH), 0.0001);
		float ndoth  = max(dot(worldNormal, H), 0.0);
		float specF  = pow(ndoth, max(u_materialSpec.w, 1.0)) * step(0.0001, ndotl);
		specular    += u_lightSpecArr[i].rgb * specF * common;
	}

	vec4 vcRaw = mix(a_color0, vec4(1.0, 1.0, 1.0, 1.0), u_colorFlags.x);
	vec4 vc    = mix(vcRaw, vcRaw.bgra, u_colorFlags.y);

	// When RGB scene ambient is provided (WW3D2 path), match D3D8 fixed-function:
	//   emissive + matAmbient * sceneAmbient + matDiffuse * diffuseSum, clamped to [0, 1].
	// When unset (standalone tests), fall back to scalar slot-0 ambient * matDiffuse.
	vec3 ambTerm = mix(
		vec3_splat(u_lightDirArr[0].w) * u_solidColor.rgb,
		u_matAmbient.rgb * u_sceneAmbient.rgb,
		u_matAmbient.w);
	vec3 litRgb = clamp(u_matEmissive.rgb + ambTerm + diffuseSum * u_solidColor.rgb, 0.0, 1.0);

	v_color0    = vec4(vc.rgb * litRgb, vc.a * u_solidColor.a);
	v_specular  = clamp(u_materialSpec.rgb * specular, 0.0, 1.0);
	v_texcoord0 = a_texcoord0;
	v_shroudUV  = (worldPos.xy + u_shroudParams.xy) * u_shroudParams.zw;

	vec4  vp    = mul(u_modelView, vec4(a_position, 1.0));
	float d     = abs(vp.z);
	float range = u_fogRange.y - u_fogRange.x;
	float raw   = (u_fogRange.y - d) / max(range, 0.001);
	v_fog       = mix(1.0, clamp(raw, 0.0, 1.0), u_fogRange.z);
}
