#version 330 core
// Wireplay XMB-style wave background. Desktop OpenGL 3.3 core port (Dear ImGui / GLFW app).
//
// Draw it as a full-screen triangle with NO vertex buffer (bind any empty VAO):
//   vertex shader:
//     #version 330 core
//     void main() {
//         vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);   // (0,0) (2,0) (0,2)
//         gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
//     }
//   C++: glUseProgram(prog); set uniforms; glBindVertexArray(emptyVao);
//        glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDrawArrays(GL_TRIANGLES, 0, 3);
// uResolution must be the framebuffer size in pixels (glfwGetFramebufferSize).
// To render at half resolution, draw into a smaller FBO and blit it up with GL_LINEAR.
uniform float uTime;        // seconds, any value (looped internally every 30 s)
uniform vec2  uResolution;  // render target size in pixels
uniform vec3  uColorTop;    // gradient top colour, linear 0..1 sRGB values
uniform vec3  uColorBottom; // gradient bottom colour
uniform vec3  uWaveColor;   // ribbon + sparkle tint (white or light tint of the hue)
uniform float uIntensity;   // 0.5 (controller screen) .. 1.0 (menus) .. 1.2
out vec4 fragColor;

// ---------------------------------------------------------------------------
// Wireplay XMB-style wave background: shared core (original work, MIT/CC0 ok).
// Inputs expected in scope: uTime, uResolution, uColorTop, uColorBottom,
// uWaveColor, uIntensity. All motion is built from integer multiples of
// TAU * uTime / 30, so the picture repeats exactly every 30 seconds.
// ---------------------------------------------------------------------------
const float TAU = 6.2831853;
const int   FIBRES = 14;     // fibres per ribbon (cost knob: 10..18)
const int   SPARKLES = 22;   // cost knob: 0..32

// One twisting ribbon. x is aspect-corrected (about -0.9..0.9), y is 0..1 (up).
// Returns additive light. k offsets the phases so ribbons differ.
float ribbon(float x, float y, float T, float k, float yBase, float scale)
{
    float yc = yBase + 0.070 * sin(1.9 * x + T + k * 2.1)
                     + 0.035 * sin(4.3 * x - 2.0 * T + k);
    float W  = scale * (0.110 + 0.040 * sin(2.3 * x - T + k * 1.7));
    float th = 3.3 * x - 2.0 * T + 1.3 * k + 0.8 * sin(1.5 * x + T);
    float c  = cos(th);
    float s  = sin(th);
    float eps = 0.0019;
    float glow = 0.0;
    for (int i = 0; i < FIBRES; i++) {
        float v  = float(i) / float(FIBRES - 1) * 2.0 - 1.0;          // -1..1 across the sheet
        float yi = yc + W * (v * c + 0.30 * (1.0 - v * v) * s)
                      + 0.010 * W * sin(37.0 * v + 7.0 * x - 3.0 * T);   // fine ripple
        float d  = abs(y - yi);
        float wt = 0.30 + 0.70 * pow(abs(v), 5.0);                    // bright rims
        wt *= 0.72 + 0.28 * c;                                        // back face dimmer
        glow += wt * (eps * eps) / (d * d + eps * eps);               // soft line
        glow += wt * 0.030 * exp(-d * 45.0);                          // faint halo
    }
    // translucent sheet between the rims
    float mid  = yc + W * 0.30 * s * 0.67;
    float half_ = W * abs(c) + 0.004;
    float sheet = 1.0 - smoothstep(0.0, 0.012, abs(y - mid) - half_);
    glow += sheet * (0.45 + 0.25 * c);
    return glow;
}

vec3 xmbWave(vec2 fragCoord)
{
    float aspect = uResolution.x / uResolution.y;
    vec2  uv = fragCoord / uResolution;                  // 0..1, y up
    float T  = fract(uTime / 30.0) * TAU;
    float x  = (uv.x - 0.5) * aspect;

    // 1. gradient: dark top, saturated bottom, soft lift low-centre
    vec3 col = mix(uColorBottom, uColorTop, pow(uv.y, 0.75));
    float lift = exp(-pow(length(vec2(x * 0.7, uv.y - 0.12)) * 1.6, 2.0));
    col += uColorBottom * 0.35 * lift;
    col *= 1.0 - 0.22 * pow(length(vec2(x * 0.55, uv.y - 0.5)) * 1.25, 2.5);   // vignette

    // 2. ribbons (additive)
    float endFade = smoothstep(0.0, 0.22, uv.x) * (1.0 - smoothstep(0.78, 1.0, uv.x));
    float g = ribbon(x, uv.y, T, 0.0, 0.50, 1.00) * 0.095
            + ribbon(x, uv.y, T, 2.7, 0.43, 0.70) * 0.055;
    g = 1.0 - exp(-g * 3.2);                                   // soft clip, no blown crossings
    col += uWaveColor * g * endFade * uIntensity * 0.78;

    // 3. sparkles: drifting soft discs with a bright core
    float sp = 0.0;
    for (int i = 0; i < SPARKLES; i++) {
        float fi = float(i);
        float px = fract(fi * 0.61803399 + 0.13);
        float ph = fract(fi * 0.75487767 + 0.31);
        float rr = fract(fi * 0.56984029 + 0.07);
        float py = fract(ph + (1.0 + floor(rr * 2.0)) * uTime / 30.0 * 1.0);   // drifts up, loops
        vec2  q  = vec2(px * aspect + 0.03 * sin(T * (1.0 + floor(rr * 3.0)) + fi), py * 0.9 + 0.05);
        float r  = 0.008 + 0.012 * rr;
        vec2  dq = vec2(uv.x * aspect, uv.y) - q;
        float d2 = dot(dq, dq) / (r * r);
        float s  = max(0.0, 1.0 - d2);
        float tw = 0.5 + 0.5 * sin(T * (2.0 + floor(rr * 3.0)) + fi * 2.399);
        float edge = smoothstep(0.0, 0.12, py) * (1.0 - smoothstep(0.80, 1.0, py));
        sp += (0.10 * s * s + 0.9 * pow(s, 10.0)) * (0.25 + 0.75 * tw) * edge * (0.5 + rr);
    }
    col += uWaveColor * sp * 0.55 * uIntensity;

    // 4. dither (interleaved gradient noise) to kill banding
    float n = fract(52.9829189 * fract(dot(fragCoord, vec2(0.06711056, 0.00583715))));
    col += (n - 0.5) / 255.0;
    return clamp(col, 0.0, 1.0);
}

void main() {
    fragColor = vec4(xmbWave(gl_FragCoord.xy), 1.0);
}
