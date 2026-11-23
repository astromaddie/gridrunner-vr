#include "xr/probe_renderer.hpp"

#include <SDL3/SDL.h>
#include <glad/gl.h>

#include <cmath>
#include <stdexcept>
#include <string>

namespace grpp::vr {
namespace {

// The game's own shader dialect. On the Frame this runs on a desktop GL 4.6
// core context through Zink, which takes GLSL ES 3.00 (ARB_ES3_compatibility).
const char *vertexSource = R"(#version 300 es
layout(location = 0) in vec3 position;
uniform mat4 mvp;
void main() { gl_Position = mvp * vec4(position, 1.0); }
)";
const char *fragmentSource = R"(#version 300 es
precision mediump float;
uniform vec4 color;
out vec4 fragment;
void main() { fragment = color; }
)";

constexpr float PanelDistance = 1.5f, PanelHeight = 1.2f;

unsigned compile(GLenum type, const char *source) {
    const unsigned shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {};
        glGetShaderInfoLog(shader, sizeof log, nullptr, log);
        throw std::runtime_error(std::string("VR probe shader: ") + log);
    }
    return shader;
}

void multiply(const float a[16], const float b[16], float out[16]) {
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float sum = 0;
            for (int k = 0; k < 4; ++k)
                sum += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = sum;
        }
}

} // namespace

ProbeRenderer::ProbeRenderer(std::function<std::pair<int, int>()> fieldSize, float eyeHeight)
    : fieldSize_(std::move(fieldSize)), eyeHeight_(eyeHeight) {
    const unsigned vs = compile(GL_VERTEX_SHADER, vertexSource),
                   fs = compile(GL_FRAGMENT_SHADER, fragmentSource);
    program_ = glCreateProgram();
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glLinkProgram(program_);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &ok);
    if (!ok)
        throw std::runtime_error("VR probe program did not link");
    mvp_ = glGetUniformLocation(program_, "mvp");
    color_ = glGetUniformLocation(program_, "color");
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &buffer_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, buffer_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(float) * 3 * 8, nullptr, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(float) * 3, nullptr);
    glBindVertexArray(0);
    SDL_Log("[vr-probe] #version 300 es program linked on %s", glGetString(GL_VERSION));
}

ProbeRenderer::~ProbeRenderer() {
    glDeleteBuffers(1, &buffer_);
    glDeleteVertexArrays(1, &vao_);
    glDeleteProgram(program_);
}

void ProbeRenderer::panel(float &width, float &height) const {
    const auto [w, h] = fieldSize_ ? fieldSize_() : std::pair<int, int>{240, 320};
    height = PanelHeight;
    width = PanelHeight * float(w) / float(h > 0 ? h : 1);
}

void ProbeRenderer::prepareFrame(double predictedDisplaySeconds) {
    float w = 0, h = 0;
    panel(w, h);
    const auto [fw, fh] = fieldSize_ ? fieldSize_() : std::pair<int, int>{240, 320};
    // Panel, then a 2 cm dot at the pointer, 1 cm in front of the panel.
    const float z = -PanelDistance;
    const float px = (pointerX_ / float(fw) - .5f) * w,
                py = eyeHeight_ + (.5f - pointerY_ / float(fh)) * h;
    const float d = held_ ? .02f : .012f;
    const float vertices[] = {
        -w / 2, eyeHeight_ - h / 2, z, w / 2, eyeHeight_ - h / 2, z,
        -w / 2, eyeHeight_ + h / 2, z, w / 2, eyeHeight_ + h / 2, z,
        px - d, py - d, z + .01f, px + d, py - d, z + .01f, px - d, py + d, z + .01f, px + d, py + d, z + .01f};
    glBindBuffer(GL_ARRAY_BUFFER, buffer_);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof vertices, vertices);
    time_ = predictedDisplaySeconds;
}

void ProbeRenderer::renderEye(int eye, const EyeView &view) {
    // Distinct eye colours (red left, blue right) and a corner marker on the
    // outer side of each eye, so swapped or duplicated eyes show at once.
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    if (eye == 0)
        glClearColor(.55f, .08f, .08f, 1);
    else
        glClearColor(.08f, .12f, .55f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    const int size = view.height / 10;
    glEnable(GL_SCISSOR_TEST);
    glScissor(eye == 0 ? view.width / 8 - size / 2 : view.width * 7 / 8 - size / 2,
              view.height * 7 / 8 - size / 2, size, size);
    if (eye == 0)
        glClearColor(1, 1, 1, 1);
    else
        glClearColor(1, .9f, .1f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);

    float mvp[16];
    multiply(view.projection, view.view, mvp);
    glUseProgram(program_);
    glUniformMatrix4fv(mvp_, 1, GL_FALSE, mvp);
    glBindVertexArray(vao_);
    // The panel pulses slowly with display time, so a frozen frame is visible.
    const float pulse = .18f + .04f * float(std::sin(time_ * 2.0));
    glUniform4f(color_, pulse, pulse, pulse, 1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (pointerX_ >= 0 && pointerY_ >= 0) {
        glUniform4f(color_, .2f, 1, .4f, 1);
        glDrawArrays(GL_TRIANGLE_STRIP, 4, 4);
    }
    glBindVertexArray(0);
    glUseProgram(0);
}

bool ProbeRenderer::playfieldPoint(const Ray &ray, float &x, float &y) const {
    if (ray.direction[2] >= -1e-4f)
        return false;
    const float t = (-PanelDistance - ray.origin[2]) / ray.direction[2];
    if (t <= 0)
        return false;
    float w = 0, h = 0;
    panel(w, h);
    const float hx = ray.origin[0] + ray.direction[0] * t, hy = ray.origin[1] + ray.direction[1] * t - eyeHeight_;
    const auto [fw, fh] = fieldSize_ ? fieldSize_() : std::pair<int, int>{240, 320};
    const float u = (hx / w + .5f) * float(fw), v = (.5f - hy / h) * float(fh);
    if (u < 0 || v < 0 || u >= float(fw) || v >= float(fh))
        return false;
    x = u;
    y = v;
    return true;
}

} // namespace grpp::vr
