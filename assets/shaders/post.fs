#version 330
// Post: motion blur direzionale + color grade. NON cablato nel frame
// principale: shadow/inventario/dadi usano RenderTexture annidate e
// raylib non le supporta; cablare richiede riorganizzare le passate.
// Pronto per quando il renderer passa a una scena in RenderTexture.
in vec2 fragTexCoord; in vec4 fragColor;
uniform sampler2D texture0; uniform vec4 colDiffuse;
uniform vec2 velocity;      // spostamento camera in UV per frame
uniform float blurStrength; // 0 = spento
out vec4 finalColor;
void main(){
    vec3 c = vec3(0.0); float w = 0.0;
    for (int i = 0; i < 8; i++) {
        float f = (float(i) / 7.0 - 0.5) * blurStrength;
        c += texture(texture0, fragTexCoord + velocity * f).rgb; w += 1.0;
    }
    c /= w;
    float lum = dot(c, vec3(0.299,0.587,0.114));
    c = mix(vec3(lum), c, 1.18);
    finalColor = vec4(c, 1.0) * colDiffuse * fragColor;
}
