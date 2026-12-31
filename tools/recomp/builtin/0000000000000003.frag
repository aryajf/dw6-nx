#version 460
// Fixed pixel stage: vertex colour.
layout(location=0) in vec4 f0;layout(location=0) out vec4 o;
void main(){o=f0;}
