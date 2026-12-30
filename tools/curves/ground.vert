uniform mat4 inverseVP;
out vec4 point;
void main() {
    gl_Position=vec4(4.*vec2(gl_VertexID&1,gl_VertexID>>1)-1.,1.,1.);
    point=inverseVP*gl_Position;
}
