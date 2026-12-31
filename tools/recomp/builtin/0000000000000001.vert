#version 460
// Vertices already in screen space (D3DDECLUSAGE_POSITIONT): undo the viewport.
layout(location=0) in vec4 pos;layout(location=1) in vec4 color;layout(location=2) in vec4 uv;
layout(location=0) out vec4 f0;layout(location=2) out vec4 f2;
layout(std140,binding=1) uniform VX{vec4 half_pixel;uint bools;vec4 screen;};
void main(){
  float w=pos.w==0.0?1.0:1.0/pos.w;
  vec2 p=vec2((pos.x-screen.x)*screen.z-1.0,1.0-(pos.y-screen.y)*screen.w)+half_pixel.xy;
  gl_Position=vec4(p*w,pos.z*w,w);f0=color;f2=uv;
}
