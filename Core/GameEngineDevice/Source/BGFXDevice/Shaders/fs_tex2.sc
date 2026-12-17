$input v_color0, v_texcoord0, v_texcoord1, v_fog, v_shroudUV

#include <bgfx_shader.sh>

SAMPLER2D(s_texture,  0);
SAMPLER2D(s_texture1, 1);
SAMPLER2D(s_shroud,   4);

// Phase 5n — cutout threshold in component 0; zero disables. See fs_triangle.sc
// for the naming rationale (avoids bgfx's predefined u_alphaRef4).
uniform vec4 u_cutoutRef;

uniform vec4 u_fogColor;  // Phase 5o

void main()
{
	vec4 base    = texture2D(s_texture,  v_texcoord0);
	vec4 overlay = texture2D(s_texture1, v_texcoord1);
	vec4 c = base * overlay * v_color0;
	if (c.a < u_cutoutRef.x) discard;
	c.rgb *= texture2D(s_shroud, v_shroudUV).rgb;
	c.rgb = mix(u_fogColor.rgb, c.rgb, v_fog);
	gl_FragColor = c;
}
