#include <EGL/egl.h>
#include <GLES3/gl3.h>

#include <algorithm>
#include <unordered_set>
#include <vector>

#include "builder_view.h"

namespace avi {
namespace {

// Faces are lit from a fixed light so their shape reads; lines and points are flat. `aSel` is 1 on the selection.
const char* kVertex = R"(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in float aSel;
uniform mat4 uMvp;
uniform float uPointSize;
out vec3 vNormal;
out float vSel;
void main() {
    vNormal = aNormal;
    vSel = aSel;
    gl_PointSize = uPointSize;
    gl_Position = uMvp * vec4(aPos, 1.0);
})";

const char* kFragment = R"(#version 300 es
precision mediump float;
in vec3 vNormal;
in float vSel;
uniform int uMode;  // 0 faces, 1 lines, 2 round points
uniform vec3 uColor0;
uniform vec3 uColor1;
out vec4 fragColor;
void main() {
    if (uMode == 2 && length(gl_PointCoord - vec2(0.5)) > 0.5) discard;
    if (uMode == 0) {
        float d = abs(dot(normalize(vNormal), normalize(vec3(0.35, 0.8, 0.5))));
        float shade = mix(0.32 + 0.4 * d, 0.78 + 0.22 * d, vSel);
        fragColor = vec4(vec3(shade), 1.0);
    } else {
        fragColor = vec4(mix(uColor0, uColor1, vSel), 1.0);
    }
})";

struct Buffer {
    GLuint vao = 0, vbo = 0;
    GLsizei count = 0;
};

struct State {
    EGLContext context = EGL_NO_CONTEXT;
    GLuint program = 0;
    GLint uMvp = -1, uMode = -1, uColor0 = -1, uColor1 = -1, uPointSize = -1;
    Buffer faces, edges, selectedEdges, points;
    int version = -1;
    Part part = Part::Object;
} g;

GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    return s;
}

void setup() {
    g = State();
    g.context = eglGetCurrentContext();
    GLuint vs = compile(GL_VERTEX_SHADER, kVertex), fs = compile(GL_FRAGMENT_SHADER, kFragment);
    g.program = glCreateProgram();
    glAttachShader(g.program, vs);
    glAttachShader(g.program, fs);
    glLinkProgram(g.program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    g.uMvp = glGetUniformLocation(g.program, "uMvp");
    g.uMode = glGetUniformLocation(g.program, "uMode");
    g.uColor0 = glGetUniformLocation(g.program, "uColor0");
    g.uColor1 = glGetUniformLocation(g.program, "uColor1");
    g.uPointSize = glGetUniformLocation(g.program, "uPointSize");
    for (Buffer* b : {&g.faces, &g.edges, &g.selectedEdges, &g.points}) {
        glGenVertexArrays(1, &b->vao);
        glGenBuffers(1, &b->vbo);
        glBindVertexArray(b->vao);
        glBindBuffer(GL_ARRAY_BUFFER, b->vbo);
        for (int i = 0; i < 3; ++i) glEnableVertexAttribArray(i);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 7 * sizeof(float), nullptr);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 7 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
        glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 7 * sizeof(float), reinterpret_cast<void*>(6 * sizeof(float)));
    }
    glBindVertexArray(0);
}

void fill(Buffer& b, const std::vector<float>& data) {
    glBindBuffer(GL_ARRAY_BUFFER, b.vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(data.size() * sizeof(float)), data.data(), GL_DYNAMIC_DRAW);
    b.count = GLsizei(data.size() / 7);
}

void push(std::vector<float>& out, const Vec3& p, const Vec3& n, float sel) {
    out.insert(out.end(), {p[0], p[1], p[2], n[0], n[1], n[2], sel});
}

void rebuild(const Builder& b) {
    std::vector<float> faces, edges, selEdges, points;
    const Vec3 none{0, 1, 0};
    for (int o = 0; o < int(b.objects.size()); ++o) {
        const PolyMesh& m = b.objects[o];
        bool mine = o == b.active;
        bool objectOn = b.part == Part::Object &&
                        std::find(b.selected.begin(), b.selected.end(), o) != b.selected.end();
        std::unordered_set<int> selFaces, selPoints;
        if (mine && b.part == Part::Face) selFaces.insert(b.selected.begin(), b.selected.end());
        if (mine && b.part == Part::Point) selPoints.insert(b.selected.begin(), b.selected.end());
        std::unordered_set<uint64_t> selEdge;
        if (mine && b.part == Part::Edge)
            for (const auto& e : b.edges) selEdge.insert((uint64_t(uint32_t(e[0])) << 32) | uint32_t(e[1]));

        for (int f = 0; f < int(m.faces.size()); ++f) {
            const auto& p = m.faces[f];
            if (p.size() < 3) continue;
            Vec3 n = m.faceNormal(f);
            float sel = (objectOn || selFaces.count(f)) ? 1.0f : 0.0f;
            for (size_t i = 1; i + 1 < p.size(); ++i) {
                push(faces, m.points[p[0]], n, sel);
                push(faces, m.points[p[i]], n, sel);
                push(faces, m.points[p[i + 1]], n, sel);
            }
            for (size_t i = 0; i < p.size(); ++i) {
                int a = p[i], c = p[(i + 1) % p.size()];
                uint64_t k = (uint64_t(uint32_t(std::min(a, c))) << 32) | uint32_t(std::max(a, c));
                auto& out = selEdge.count(k) ? selEdges : edges;
                push(out, m.points[a], none, selEdge.count(k) ? 1.0f : 0.0f);
                push(out, m.points[c], none, selEdge.count(k) ? 1.0f : 0.0f);
            }
        }
        if (mine && b.part == Part::Point)
            for (int i = 0; i < int(m.points.size()); ++i) push(points, m.points[i], none, selPoints.count(i) ? 1.0f : 0.0f);
    }
    fill(g.faces, faces);
    fill(g.edges, edges);
    fill(g.selectedEdges, selEdges);
    fill(g.points, points);
    g.part = b.part;
}

void draw(const Buffer& b, GLenum mode) {
    if (b.count == 0) return;
    glBindVertexArray(b.vao);
    glDrawArrays(mode, 0, b.count);
}

}  // namespace

void drawBuilder(const float vp[16]) {
    if (g.context != eglGetCurrentContext()) setup();  // first frame, or the GL context was recreated
    withBuilder([](const Builder& b, int version) {
        if (version != g.version) {
            rebuild(b);
            g.version = version;
        }
    });
    if (g.faces.count == 0) return;

    glUseProgram(g.program);
    glUniformMatrix4fv(g.uMvp, 1, GL_FALSE, vp);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);

    glUniform1i(g.uMode, 0);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.0f, 1.0f);
    draw(g.faces, GL_TRIANGLES);
    glDisable(GL_POLYGON_OFFSET_FILL);

    glUniform1i(g.uMode, 1);
    glUniform3f(g.uColor0, 0, 0, 0);
    glUniform3f(g.uColor1, 1, 1, 1);
    glLineWidth(2.0f);
    draw(g.edges, GL_LINES);
    glLineWidth(5.0f);
    draw(g.selectedEdges, GL_LINES);
    glLineWidth(1.0f);

    if (g.part == Part::Point) {
        glUniform1i(g.uMode, 2);
        // A black dot for every point, then white centers on the selected ones.
        glUniform3f(g.uColor1, 0, 0, 0);
        glUniform1f(g.uPointSize, 16.0f);
        draw(g.points, GL_POINTS);
        glUniform3f(g.uColor0, 0, 0, 0);
        glUniform3f(g.uColor1, 1, 1, 1);
        glUniform1f(g.uPointSize, 10.0f);
        draw(g.points, GL_POINTS);
    }
    glBindVertexArray(0);
    glDepthFunc(GL_LESS);
}

}  // namespace avi
