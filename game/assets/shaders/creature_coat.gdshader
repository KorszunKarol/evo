shader_type spatial;
// Instance layout unchanged: phase radians, stride 0..1, density D, B*.999+2*diet.
// COLOR = inherited CPU pigment plus separate energy dulling; ARRAY_COLOR is white.
// CUSTOM0 = bone0, bone1, weight0, plate contribution; weight1=1-weight0.
// CUSTOM1 = plate displacement xyz, spine contribution. Eyes instead store pivot xyz.
// CUSTOM2 = spine displacement xyz, continuous head-region weight.
// CUSTOM3 = high-relief SDF gradient normal xyz.
// UV2 = region (0 skin,2 eye,3 herbivore mouth,4 carnivore jaw), eye pair index.
// Bones: 0 trunk,1 neck/head,2 tail,3+2*leg upper,4+2*leg lower.

uniform int gait_type = 0;
uniform float leg_reach = 0.55;
uniform float duty_factor = 0.60;
uniform float upright_lean = 0.0;
uniform bool capsule_head = false;
uniform vec3 head_pivot;
uniform vec3 bone_pivots[19];
uniform vec3 feet[8];
varying vec3 object_point;
varying vec3 object_normal;
varying float region_id;
varying float density;
varying float shell_weight;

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

void vertex() {
	vec3 axes=vec3(length(MODEL_MATRIX[0].xyz),length(MODEL_MATRIX[1].xyz),length(MODEL_MATRIX[2].xyz));
	region_id=UV2.x;
	density=INSTANCE_CUSTOM.z;
	float brain=(INSTANCE_CUSTOM.w-2.0*floor(INSTANCE_CUSTOM.w/2.0))/0.999;
	float diet=floor(INSTANCE_CUSTOM.w/2.0);
	float plates=smoothstep(0.22,0.28,density), spines=smoothstep(0.39,0.45,density);
	shell_weight=clamp(CUSTOM0.w+CUSTOM1.w,0.0,1.0)*plates;
	vec3 v=VERTEX;
	vec3 n=NORMAL;
	if (region_id>1.5 && region_id<2.5) {
		float c=0.992+brain*0.0065;
		float grow=UV2.y<0.5 ? 1.0 : (UV2.y<1.5 ? smoothstep(0.9953,0.9957,c) : smoothstep(0.9973,0.9977,c));
		vec3 radius=(v-CUSTOM1.xyz)*axes.z/axes;
		v=CUSTOM1.xyz+radius*grow;
		n=normalize(n*axes/axes.z);
	} else if (region_id>2.5) {
		v+=CUSTOM1.xyz*(region_id<3.5 ? 1.0-diet : diet);
	} else {
		vec3 plate=CUSTOM1.xyz;
		plate.y*=min(axes.x,min(axes.y,axes.z))/axes.y;
		vec3 spine=CUSTOM2.xyz;
		spine.y*=min(axes.x,min(axes.y,axes.z))/axes.y;
		v+=plate*plates+spine*spines;
		n=normalize(mix(n,CUSTOM3.xyz,min(plates,spines)));
	}
	float head_scale=mix(0.6,1.0,brain);
	vec3 head_axes=vec3(head_scale);
	if (capsule_head) { head_axes.y*=clamp(axes.z/axes.y,0.10,1.0); }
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
}

void fragment() {
	bool eye=region_id>1.5 && region_id<2.5;
	ALBEDO=eye ? vec3(0.018) : COLOR.rgb;
	ROUGHNESS=eye ? 0.20 : 0.80;
	SPECULAR=eye ? 0.5 : 0.2;
}
