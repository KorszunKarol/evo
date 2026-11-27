shader_type spatial;
#define LOOK_FUR
#include "res://assets/shaders/look_light.gdshaderinc"
#include "res://assets/shaders/canopy_gi.gdshaderinc"
// Instance layout unchanged: phase radians, stride 0..1, density D, B*.999+2*diet.
// COLOR = inherited CPU pigment plus separate energy dulling; ARRAY_COLOR is white.
// CUSTOM0 = bone0, bone1, weight0, plate contribution; weight1=1-weight0.
// CUSTOM1 = plate displacement xyz, spine contribution. Eyes instead store pivot xyz.
// CUSTOM2 = spine displacement xyz, continuous head-region weight.
// CUSTOM3 = high-relief SDF gradient normal xyz.
// UV2 = region (0 skin,2 eye,3 herbivore mouth,4 carnivore jaw), eye pair index.
// Bones: 0 trunk,1 neck/head,2 tail,3+2*leg upper,4+2*leg lower.
// instance_traits (CreatureRenderer.gd), two RGBA32F texels per INSTANCE_ID:
//   0 = BiomechanicsV2 metres (shell thickness, limb radius, mouth diameter, eye diameter);
//   1 = RawOpticsV1 genes (red pigment p, middle albedo g, stripe contrast a, active flag).
// All zero (unset texture reads black) keeps the legacy density/brain/pigment mapping.

uniform int gait_type = 0;
uniform float leg_reach = 0.55;
uniform float duty_factor = 0.60;
uniform float upright_lean = 0.0;
uniform bool capsule_head = false;
uniform vec3 head_pivot;
uniform vec3 bone_pivots[19];
uniform vec3 feet[8];
uniform sampler2D instance_traits : filter_nearest, repeat_disable, hint_default_black;
// Object-space thigh radius and mouth half-width of this archetype's baked mesh.
uniform float leg_radius = 0.048;
uniform float mouth_half_width = 0.068;
const int TRAIT_ROW_INSTANCES = 256;
varying vec3 object_point;
varying vec3 object_normal;
varying flat float region_id;
varying float density;
varying float shell_weight;
varying flat vec4 raw_optics;
varying flat float shell_amount;
varying vec3 gi_world_pos;
varying vec3 gi_world_nrm;
varying float gi_height;

vec3 rotate_z(vec3 p, float angle) {
	float c=cos(angle), s=sin(angle);
	return vec3(c*p.x-s*p.y,s*p.x+c*p.y,p.z);
}

void bone_pose(float bone, vec3 point, vec3 normal, vec3 axes, float phase, float amount, out vec3 posed, out vec3 posed_normal) {
	posed=point;
	posed_normal=normal;
	if (bone < 2.5) { return; }
	int leg=int(floor((bone-3.0)*0.5));
	bool lower=mod(bone-3.0,2.0)>0.5;
	float pair=floor(float(leg)*0.5), side=mod(float(leg),2.0);
	float offset=side*0.5;
	if (gait_type==1 || gait_type==2) { offset=mod(pair+side,2.0)*0.5; }
	if (gait_type==3) { offset=mod(pair/4.0+side*0.5,1.0); }
	float cycle=fract(phase/TAU+offset);
	float swing=clamp((cycle-duty_factor)/(1.0-duty_factor),0.0,1.0);
	float travel=cycle<duty_factor ? mix(1.0,-1.0,cycle/duty_factor) : mix(-1.0,1.0,swing);
	vec3 root=bone_pivots[3+leg*2]*axes;
	vec3 knee=bone_pivots[4+leg*2]*axes;
	vec3 foot=feet[leg]*axes;
	vec2 upper=knee.xy-root.xy, shin=foot.xy-knee.xy;
	float l1=length(upper), l2=length(shin);
	vec2 goal=foot.xy-root.xy+vec2(travel*0.18*axes.x,sin(swing*PI)*0.12*axes.y)*amount;
	float radius=clamp(length(goal),abs(l1-l2)+0.00001,l1+l2-0.00001);
	float bend=acos(clamp((radius*radius-l1*l1-l2*l2)/(2.0*l1*l2),-1.0,1.0));
	float direction=upper.x*shin.y-upper.y*shin.x<0.0 ? -1.0 : 1.0;
	float desired=atan(goal.y,goal.x)-atan(direction*l2*sin(bend),l1+l2*cos(bend));
	float rest_upper=atan(upper.y,upper.x), rest_lower=atan(shin.y,shin.x);
	float hip=desired-rest_upper;
	float ankle=direction*bend-(rest_lower-rest_upper);
	vec3 p=point*axes;
	vec3 n=normalize(normal/axes);
	if (lower) { p=knee+rotate_z(p-knee,ankle); n=rotate_z(n,ankle); }
	posed=(root+rotate_z(p-root,hip))/axes;
	posed_normal=normalize(rotate_z(n,hip)*axes);
}

// BiomechanicsV2 limb radius: scale the rest-pose distance from the leg bone segment so
// the baked thigh radius (tapering 0.65 to the knee, 0.55 to the foot) reads limb_metres.
vec3 thicken_leg(vec3 v, vec4 skin, vec3 axes, float limb_metres) {
	float upper_weight=skin.x>2.5 ? skin.z : 0.0;
	float lower_weight=skin.y>2.5 ? 1.0-skin.z : 0.0;
	float weight=upper_weight+lower_weight;
	if (weight<=0.0) { return v; }
	float bone=upper_weight>=lower_weight ? skin.x : skin.y;
	int leg=int(floor((bone-3.0)*0.5));
	bool lower=mod(bone-3.0,2.0)>0.5;
	vec3 a=(lower ? bone_pivots[4+leg*2] : bone_pivots[3+leg*2])*axes;
	vec3 b=(lower ? feet[leg] : bone_pivots[4+leg*2])*axes;
	vec3 p=v*axes, ab=b-a;
	float t=clamp(dot(p-a,ab)/max(dot(ab,ab),1e-8),0.0,1.0);
	vec3 axis_point=a+ab*t;
	float baked=leg_radius*0.5*(axes.x+axes.z)*(lower ? mix(0.65,0.55,t) : mix(1.0,0.65,t));
	float scale=clamp(limb_metres/max(baked,1e-5),0.35,3.0);
	return (axis_point+(p-axis_point)*mix(1.0,scale,weight))/axes;
}

void vertex() {
	vec3 axes=vec3(length(MODEL_MATRIX[0].xyz),length(MODEL_MATRIX[1].xyz),length(MODEL_MATRIX[2].xyz));
	region_id=UV2.x;
	density=INSTANCE_CUSTOM.z;
	float brain=(INSTANCE_CUSTOM.w-2.0*floor(INSTANCE_CUSTOM.w/2.0))/0.999;
	float diet=floor(INSTANCE_CUSTOM.w/2.0);
	ivec2 trait_texel=ivec2((INSTANCE_ID%TRAIT_ROW_INSTANCES)*2,INSTANCE_ID/TRAIT_ROW_INSTANCES);
	vec4 body_v2=texelFetch(instance_traits,trait_texel,0);
	raw_optics=texelFetch(instance_traits,trait_texel+ivec2(1,0),0);
	// BiomechanicsV2 always expresses a positive limb radius; it then owns armour, limbs,
	// mouth and eyes, and the legacy density latent no longer draws plates or spines.
	bool v2=body_v2.y>0.0;
	float plates=v2 ? smoothstep(0.0,0.002,body_v2.x) : smoothstep(0.22,0.28,density);
	float spines=v2 ? 0.0 : smoothstep(0.39,0.45,density);
	shell_weight=clamp(CUSTOM0.w+CUSTOM1.w,0.0,1.0)*plates;
	shell_amount=v2 ? plates : smoothstep(0.20,0.50,density);
	float head_scale=mix(0.6,1.0,brain);
	vec3 v=VERTEX;
	vec3 n=NORMAL;
	if (region_id>1.5 && region_id<2.5) {
		float c=0.992+brain*0.0065;
		float grow=UV2.y<0.5 ? 1.0 : (UV2.y<1.5 ? smoothstep(0.9953,0.9957,c) : smoothstep(0.9973,0.9977,c));
		// Baked eye radius is 0.012 object units at the body width, before head scaling.
		if (v2) { grow*=clamp(0.5*body_v2.w/(0.012*axes.z*head_scale),0.25,4.0); }
		vec3 radius=(v-CUSTOM1.xyz)*axes.z/axes;
		v=CUSTOM1.xyz+radius*grow;
		n=normalize(n*axes/axes.z);
	} else if (region_id>2.5) {
		v+=CUSTOM1.xyz*(region_id<3.5 ? 1.0-diet : diet);
		if (v2) { v.z*=clamp(0.5*body_v2.z/(mouth_half_width*axes.z),0.3,3.0); }
	} else {
		if (v2) { v=thicken_leg(v,CUSTOM0,axes,body_v2.y); }
		vec3 plate=CUSTOM1.xyz;
		if (v2) {
			// The shell stands body_v2.x metres proud of the skin along the baked plate direction.
			vec3 metric=plate*axes;
			float extent=length(metric);
			plate=extent>1e-6 ? metric/extent*body_v2.x/axes : vec3(0.0);
		} else {
			plate.y=clamp(plate.y,-0.04,0.04)*min(axes.x,min(axes.y,axes.z))/axes.y;
		}
		vec3 spine=CUSTOM2.xyz;
		spine.y=clamp(spine.y,-0.12,0.12);
		v+=plate*CUSTOM0.w*plates+spine*spines;
		n=normalize(mix(n,CUSTOM3.xyz,min(plates,spines)));
	}
	vec3 head_axes=vec3(head_scale);
	if (capsule_head) { head_axes.y*=clamp(2.0*axes.z/axes.y,0.20,1.0); }
	if (region_id>1.5 && region_id<2.5) {
		vec3 centre=head_pivot+(CUSTOM1.xyz-head_pivot)*head_axes;
		v=centre+(v-CUSTOM1.xyz)*head_scale;
	} else {
		v=mix(v,head_pivot+(v-head_pivot)*head_axes,CUSTOM2.w);
	}
	if (region_id<1.5 || region_id>2.5) { n=normalize(mix(n,n/head_axes,CUSTOM2.w)); }
	float torso=(CUSTOM0.x<1.5 ? CUSTOM0.z : 0.0)+(CUSTOM0.y<1.5 ? 1.0-CUSTOM0.z : 0.0);
	float shear=upright_lean*axes.y/axes.x;
	v.x+=shear*(v.y-0.43)*torso;
	n=normalize(vec3(n.x,n.y-shear*n.x*torso,n.z));
	object_point=v;
	object_normal=n;
	vec3 p0,n0,p1,n1;
	bone_pose(CUSTOM0.x,v,n,axes,INSTANCE_CUSTOM.x,INSTANCE_CUSTOM.y,p0,n0);
	bone_pose(CUSTOM0.y,v,n,axes,INSTANCE_CUSTOM.x,INSTANCE_CUSTOM.y,p1,n1);
	VERTEX=mix(p1,p0,CUSTOM0.z);
	NORMAL=normalize(mix(n1,n0,CUSTOM0.z));
	gi_world_pos=(MODEL_MATRIX*vec4(VERTEX,1.0)).xyz;
	gi_world_nrm=normalize(MODEL_NORMAL_MATRIX*NORMAL);
	gi_height=max(VERTEX.y*axes.y,0.0);
}

// Fixed object-space value field: identical geometry has identical markings.
float lattice(vec2 p) {
	return fract(sin(dot(p,vec2(127.1,311.7)))*43758.5453);
}
float value_noise(vec2 p) {
	vec2 cell=floor(p), t=fract(p);
	t=t*t*(3.0-2.0*t);
	return mix(mix(lattice(cell),lattice(cell+vec2(1,0)),t.x),
		mix(lattice(cell+vec2(0,1)),lattice(cell+vec2(1,1)),t.x),t.y);
}
vec3 rgb_to_hsv(vec3 c) {
	vec4 k = vec4(0.0, -1.0 / 3.0, 2.0 / 3.0, -1.0);
	vec4 p = mix(vec4(c.bg, k.wz), vec4(c.gb, k.xy), step(c.b, c.g));
	vec4 q = mix(vec4(p.xyw, c.r), vec4(c.r, p.yzx), step(p.x, c.r));
	float d = q.x - min(q.w, q.y);
	return vec3(abs(q.z + (q.w - q.y) / (6.0 * d + 1e-10)), d / (q.x + 1e-10), q.x);
}
vec3 hsv_to_rgb(vec3 c) {
	vec3 p = abs(fract(c.xxx + vec3(1.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0);
	return c.z * mix(vec3(1.0), clamp(p - 1.0, 0.0, 1.0), c.y);
}

// Painted coat markings, decided by the inherited pigment (COLOR, genome-driven)
// rather than assigned: hue picks the family (stripes / spots / dorsal saddle),
// saturation the scale. Kin share pigment, so kin share markings; lineages drift
// apart as pigment mutates. Body-space coordinates keep marks on the body as it
// walks. Returns 0 (base coat) .. 1 (mark). The family offset puts the earth-tone hues that
// pigment_for gathers near 30 degrees in the stripe family.
float coat_marks(vec3 hsv, vec3 q, vec3 n) {
	float family = fract(hsv.x * 3.0 + 0.02) * 3.0;
	float scale = mix(5.0, 13.0, hsv.y);
	float wobble = value_noise(q.yz * 3.0 + q.x) - 0.5;
	float marks;
	if (family < 1.0) {
		// Narrow transverse stripes along the body axis, wavy like painted bands, fading
		// toward the belly.
		float band = sin(q.x * scale * 2.2 + wobble * 3.5);
		marks = smoothstep(0.5, 0.78, band) * smoothstep(-0.4, 0.3, n.y);
	} else if (family < 2.0) {
		// Rosette spots: thresholded noise, denser on the back.
		float spot = value_noise(q.xz * scale + q.y * 2.0) * 0.6 + value_noise(q.xy * scale * 1.7) * 0.4;
		marks = smoothstep(0.62, 0.7, spot) * smoothstep(-0.4, 0.3, n.y);
	} else {
		// Dark dorsal saddle with a ragged painted edge.
		marks = smoothstep(0.15, 0.4, n.y + wobble * 0.5) * smoothstep(-0.35, 0.05, q.x + wobble * 0.3);
	}
	return marks;
}

// RawOpticsV1 coat (analysis/raw_optics/findings.md, shader mapping): an even count of
// longitudinal stripes, box-filtered over the pixel footprint so unresolved stripes integrate
// to the same mean the CPU eye samples. p, g, a are the decoded genes. Linear reflectance.
vec3 raw_optics_coat(vec4 genes, float u) {
	float p=genes.x, g=genes.y, a=genes.z;
	float phase=6.0*u;
	float delta=a*min(p,1.0-p);
	// Integral of a periodic +1/-1 stripe over an interval, including minification.
	float halfwidth=max(0.00001,0.5*fwidth(phase));
	float lo=fract(phase-halfwidth);
	float hi=fract(phase+halfwidth);
	float stripe=(min(hi,1.0-hi)-min(lo,1.0-lo))/(2.0*halfwidth);
	float r=p+delta*stripe;
	return vec3(0.12+0.64*r,0.10+0.68*g,0.12+0.64*(1.0-r));
}

global uniform vec3 look_rim_color;
global uniform vec3 look_shadow_tint;
// Share of the rim taken from the coat's hue (0 = neutral sky rim).
uniform float rim_coat_tint = 0.75;
// Coat-coloured light scattered within the fur, relative to the sky fill (look_shadow_tint).
uniform float coat_fill = 0.12;
// LookBench readability mask (look-dev only): flat white under an unlit world.
global uniform float look_mask_pass;
void fragment() {
	bool eye=region_id>1.5 && region_id<2.5;
	vec3 weights=pow(abs(normalize(object_normal)),vec3(4.0));
	weights/=max(dot(weights,vec3(1.0)),0.001);
	vec3 p=object_point*7.0;
	float mottle=dot(weights,vec3(value_noise(p.yz),value_noise(p.xz),value_noise(p.xy)));
	float countershade=mix(1.10,0.78,smoothstep(-0.65,0.65,object_normal.y));
	float extremity=1.0-0.12*(1.0-smoothstep(0.02,0.18,object_point.y));
	float shell=shell_amount;
	float keratin=mix(1.0,0.68,clamp(shell_weight,0.0,1.0));
	// Pigment is specified in display RGB; lighting operates in linear RGB.
	// Earthy pigment response of the coat albedo: pigment_for/energy_coat produce values in
	// about [0.13, 0.6] and saturation up to 0.45, which lit under AgX reads either as a black
	// blob or as washed-out grey. Remap value monotonically into [0.14, 0.80] and saturation
	// by 1.8 (capped at 0.85) keeping hue, so genome colour order and energy dulling survive:
	// russet and umber hides, dark predators, and bodies that separate from the meadow.
	vec3 coat_hsv=rgb_to_hsv(max(COLOR.rgb,vec3(0.0)));
	coat_hsv.y=min(coat_hsv.y*1.8,0.85);
	coat_hsv.z=0.14+0.66*clamp((coat_hsv.z-0.13)/0.47,0.0,1.0);
	vec3 coat=hsv_to_rgb(coat_hsv);
	vec3 linear_coat=mix(coat/12.92,pow((coat+vec3(0.055))/1.055,vec3(2.4)),step(vec3(0.04045),coat));
	vec3 pigment=linear_coat*countershade*mix(0.87,1.06,mottle)*extremity*keratin;
	if (region_id < 0.5) {
		vec3 hsv = rgb_to_hsv(coat);
		float marks = coat_marks(hsv, object_point * 6.0, normalize(object_normal));
		// Marks are a deeper, warmer shade of the coat (a painter's darker mix, not black).
		vec3 mark_colour = linear_coat * vec3(0.30, 0.26, 0.24);
		pigment = mix(pigment, mark_colour * countershade, marks * mix(0.6, 0.85, hsv.y));
	}
	ALBEDO=eye ? vec3(0.012,0.016,0.013) : pigment;
	// Matte organic hide with a fur sheen (LOOK_FUR); shells are matte keratin, not lacquer.
	// Only eyes stay wet and glossy.
	ROUGHNESS=eye ? 0.22 : mix(mix(0.85,0.95,mottle),mix(0.62,0.74,mottle),shell);
	// Low specular: a rough hide backlit by a bright sky must not wash out to grey.
	SPECULAR=eye ? 0.5 : mix(0.06,0.14,shell);
	BACKLIGHT=eye ? vec3(0.0) : pigment*0.12*(1.0-shell);
#if CURRENT_RENDERER != RENDERER_COMPATIBILITY
	SSS_STRENGTH=eye ? 0.0 : 0.06*(1.0-shell);
#endif
	// Sky-lit rim separates bodies from ground, held to the silhouette and tinted by the coat's
	// own hue: a neutral sky rim is as bright as a backlit body's shaded flank and bleached
	// grazers to cream. Fur scatters light inside the coat, so the shaded side keeps a little of
	// the coat's colour under the cool sky fill instead of going grey-brown. Both are viewer
	// finishes driven by the inherited pigment and the shared sky colours only.
	float facing=clamp(dot(NORMAL,VIEW),0.0,1.0);
	float rim=pow(1.0-facing,4.0);
	vec3 hue=linear_coat/max(max(linear_coat.r,linear_coat.g),max(linear_coat.b,1e-3));
	float sky=dot(look_shadow_tint,vec3(0.2126,0.7152,0.0722));
	vec3 fill=pigment*sky*coat_fill*(1.0-shell);
	EMISSION=eye ? vec3(0.0) : look_rim_color*rim*mix(vec3(1.0),hue,rim_coat_tint)+fill;
	if (!eye) {
		CanopyGiSample gi=sample_canopy_gi(gi_world_pos.xz,normalize(gi_world_nrm),gi_height);
		AO=mix(0.86,1.0,gi.sky_vis);
		AO_LIGHT_AFFECT=0.22;
		EMISSION+=gi.bounce*max(ALBEDO,vec3(0.06))*0.9;
	}
	if (raw_optics.w>0.5 && !eye) {
		// The rendered material equals the optical genome; no painterly light or rim is added,
		// so pre-tonemap radiance stays comparable with the CPU eye. u spans the baked AABB.
		ALBEDO=raw_optics_coat(raw_optics,clamp((object_point.x+0.75)/1.5,0.0,1.0));
		ROUGHNESS=1.0;
		SPECULAR=0.0;
		BACKLIGHT=vec3(0.0);
#if CURRENT_RENDERER != RENDERER_COMPATIBILITY
		SSS_STRENGTH=0.0;
#endif
		EMISSION=vec3(0.0);
	}
	if (look_mask_pass>0.5) { ALBEDO=vec3(0.0); SPECULAR=0.0; ROUGHNESS=1.0; EMISSION=vec3(1.0); }
}
