#version 330
// Post-processing vero, cablato: la scena 3D va in RenderTexture,
// poi questo shader la rimette a schermo con bloom leggero sulle
// parti luminose (torce, sole, finestre), motion blur dalla
// velocita' camera, FXAA (qualita' 2), grade e vignette.
// La UI si disegna DOPO, nitida e con coordinate schermo vere.
in vec2 fragTexCoord; in vec4 fragColor;
uniform sampler2D texture0; uniform vec4 colDiffuse;
uniform vec2 resolution;
uniform vec2 velocity;      // spostamento camera in UV per frame
uniform float blurStrength; // 0 = spento
uniform float bloomStrength;
uniform int fxaaOn;
out vec4 finalColor;
vec3 bright(vec3 c) {
    float lum = dot(c, vec3(0.299, 0.587, 0.114));
    return c * smoothstep(0.62, 0.95, lum);
}
void main() {
    vec2 uv = fragTexCoord;
    vec2 texel = 1.0 / resolution;
    // Motion blur direzionale (8 campioni lungo la velocita').
    vec3 c = vec3(0.0);
    for (int i = 0; i < 8; i++) {
        float f = (float(i) / 7.0 - 0.5) * blurStrength;
        c += texture(texture0, uv + velocity * f).rgb;
    }
    c /= 8.0;
    // Bloom leggero: alone dai pixel luminosi vicini.
    if (bloomStrength > 0.001) {
        vec3 b = vec3(0.0);
        b += bright(texture(texture0, uv + vec2( 2.0, 0.0) * texel).rgb);
        b += bright(texture(texture0, uv + vec2(-2.0, 0.0) * texel).rgb);
        b += bright(texture(texture0, uv + vec2(0.0,  2.0) * texel).rgb);
        b += bright(texture(texture0, uv + vec2(0.0, -2.0) * texel).rgb);
        b += bright(texture(texture0, uv + vec2( 4.0,  4.0) * texel).rgb);
        b += bright(texture(texture0, uv + vec2(-4.0,  4.0) * texel).rgb);
        b += bright(texture(texture0, uv + vec2( 4.0, -4.0) * texel).rgb);
        b += bright(texture(texture0, uv + vec2(-4.0, -4.0) * texel).rgb);
        c += (b / 8.0) * bloomStrength;
    }
    // FXAA semplificato sulla luminanza (solo qualita' 2).
    if (fxaaOn == 1) {
        float lC = dot(c, vec3(0.299, 0.587, 0.114));
        float lN = dot(texture(texture0, uv + vec2(0.0, -texel.y)).rgb, vec3(0.299, 0.587, 0.114));
        float lS = dot(texture(texture0, uv + vec2(0.0,  texel.y)).rgb, vec3(0.299, 0.587, 0.114));
        float lW = dot(texture(texture0, uv + vec2(-texel.x, 0.0)).rgb, vec3(0.299, 0.587, 0.114));
        float lE = dot(texture(texture0, uv + vec2( texel.x, 0.0)).rgb, vec3(0.299, 0.587, 0.114));
        float range = max(max(lN, lS), max(lW, lE)) - min(min(lN, lS), min(lW, lE));
        if (range > 0.08) {
            vec3 avg = (texture(texture0, uv + vec2(0.0, -texel.y)).rgb +
                        texture(texture0, uv + vec2(0.0,  texel.y)).rgb +
                        texture(texture0, uv + vec2(-texel.x, 0.0)).rgb +
                        texture(texture0, uv + vec2( texel.x, 0.0)).rgb) * 0.25;
            c = mix(c, avg, clamp(range * 1.6, 0.0, 0.65));
        }
    }
    // Grade leggero + vignette (il grosso lo fa lighting.fs).
    float lum = dot(c, vec3(0.299, 0.587, 0.114));
    c = mix(vec3(lum), c, 1.10);
    c *= vec3(1.03, 1.0, 0.97);
    vec2 d = uv - 0.5;
    c *= 1.0 - dot(d, d) * 0.55;
    finalColor = vec4(c, 1.0) * colDiffuse * fragColor;
}
