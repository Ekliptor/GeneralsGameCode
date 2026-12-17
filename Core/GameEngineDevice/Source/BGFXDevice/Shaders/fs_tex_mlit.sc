$input v_color0, v_texcoord0, v_fog, v_specular, v_shroudUV

#include <bgfx_shader.sh>

SAMPLER2D(s_texture, 0);
SAMPLER2D(s_shroud,  4);

// Phase 5n — cutout threshold in component 0; zero disables. See fs_triangle.sc
// for the naming rationale (avoids bgfx's predefined u_alphaRef4).
uniform vec4 u_cutoutRef;

uniform vec4 u_fogColor;  // Phase 5o

void main()
{
	vec4 t = texture2D(s_texture, v_texcoord0);
	vec4 c = t * v_color0;
	if (c.a < u_cutoutRef.x) discard;
	// Phase 5h.11 — specular is added AFTER the texture+diffuse modulate so
	// highlights stay bright on dark/colored materials rather than being
	// attenuated by the texture's color.
	c.rgb += v_specular;
	c.rgb *= texture2D(s_shroud, v_shroudUV).rgb;
	c.rgb = mix(u_fogColor.rgb, c.rgb, v_fog);
	gl_FragColor = c;
}
