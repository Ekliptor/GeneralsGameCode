$input a_position, a_color0, a_texcoord0, a_texcoord1
$output v_color0, v_texcoord0, v_texcoord1, v_fog, v_shroudUV

#include <bgfx_shader.sh>

uniform vec4 u_fogRange;      // Phase 5o
uniform vec4 u_colorFlags;    // .x = 1 if no vertex color, .y = 1 if BGRA (D3DCOLOR)
uniform vec4 u_shroudParams;  // .xy = (offsetX, offsetY), .zw = (invW, invH)

void main()
{
	gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));
	vec4 vcRaw  = mix(a_color0, vec4(1.0, 1.0, 1.0, 1.0), u_colorFlags.x);
	v_color0    = mix(vcRaw, vcRaw.bgra, u_colorFlags.y);
	v_texcoord0 = a_texcoord0;
	v_texcoord1 = a_texcoord1;

	vec4 worldPos = mul(u_model[0], vec4(a_position, 1.0));
	v_shroudUV    = (worldPos.xy + u_shroudParams.xy) * u_shroudParams.zw;

	vec4  vp    = mul(u_modelView, vec4(a_position, 1.0));
	float d     = abs(vp.z);
	float range = u_fogRange.y - u_fogRange.x;
	float raw   = (u_fogRange.y - d) / max(range, 0.001);
	v_fog       = mix(1.0, clamp(raw, 0.0, 1.0), u_fogRange.z);
}
