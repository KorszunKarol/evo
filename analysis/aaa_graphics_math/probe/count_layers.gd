extends CompositorEffect
# Count additive depth-disabled blade coverage once, outside all timing blocks.
var requested := false
var counts := PackedInt32Array()
var lock := Mutex.new()

func _init() -> void:
	effect_callback_type=CompositorEffect.EFFECT_CALLBACK_TYPE_POST_TRANSPARENT

func _render_callback(_kind:int, data:RenderData) -> void:
	lock.lock()
	var run := requested
	requested=false
	lock.unlock()
	if not run:
		return
	var buffers := data.get_render_scene_buffers() as RenderSceneBuffersRD
	var rd := RenderingServer.get_rendering_device()
	var source := RDShaderSource.new()
	source.source_compute="""
#version 450
layout(local_size_x=8,local_size_y=8) in;
layout(set=0,binding=0) uniform sampler2D hdr;
layout(set=0,binding=1,std430) buffer Counts { uint total, covered, deepest; };
void main(){
	ivec2 p=ivec2(gl_GlobalInvocationID.xy);
	if(any(greaterThanEqual(p,textureSize(hdr,0)))) return;
	uint n=uint(round(8.0*texelFetch(hdr,p,0).r));
	if(n>0u){atomicAdd(total,n); atomicAdd(covered,1u); atomicMax(deepest,n);}
}
"""
	var spirv:=rd.shader_compile_spirv_from_source(source)
	var shader:=rd.shader_create_from_spirv(spirv)
	var pipe:=rd.compute_pipeline_create(shader)
	var zeros:=PackedByteArray()
	zeros.resize(12)
	var stats:=rd.storage_buffer_create(12,zeros)
	var sampler:=rd.sampler_create(RDSamplerState.new())
	var tex:=RDUniform.new()
	tex.uniform_type=RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
	tex.binding=0
	tex.add_id(sampler)
	tex.add_id(buffers.get_color_layer(0))
	var dst:=RDUniform.new()
	dst.uniform_type=RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
	dst.binding=1
	dst.add_id(stats)
	var bindings:=rd.uniform_set_create([tex,dst],shader,0)
	var cmd:=rd.compute_list_begin()
	rd.compute_list_bind_compute_pipeline(cmd,pipe)
	rd.compute_list_bind_uniform_set(cmd,bindings,0)
	var size:=buffers.get_internal_size()
	rd.compute_list_dispatch(cmd,ceili(size.x/8.0),ceili(size.y/8.0),1)
	rd.compute_list_end()
	var result:=rd.buffer_get_data(stats).to_int32_array()
	for rid in [bindings,pipe,shader,stats,sampler]:
		rd.free_rid(rid)
	lock.lock()
	counts=result
	lock.unlock()
