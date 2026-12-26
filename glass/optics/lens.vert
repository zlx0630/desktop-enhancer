// 顶点使用屏幕设备坐标，传给片元的是捕获区内的逻辑像素坐标。
uniform mat4 projection;
in vec2 position;
in vec2 texcoord;
out vec2 pixel;

void main() {
    pixel = texcoord;
    gl_Position = projection * vec4(position, 0.0, 1.0);
}
