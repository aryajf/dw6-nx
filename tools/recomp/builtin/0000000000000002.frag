#version 460
// Fixed pixel stage: texture * vertex colour.
layout(location=0) in vec4 f0;layout(location=2) in vec4 f2;layout(location=0) out vec4 o;layout(binding=0) uniform sampler2D s0;
void main(){o=texture(s0,f2.xy)*f0;}
