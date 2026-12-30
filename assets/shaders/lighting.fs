#version 330

in vec3 fragPosition;
in vec2 fragTexCoord;
in vec4 fragColor;
in vec3 fragNormal;
in vec3 fragCamPos;

uniform sampler2D texture0;
uniform vec4 colDiffuse;

uniform sampler2D shadowMap;
uniform mat4  lightVP;
uniform int   shadowsOn;
uniform float shadowTexel;
uniform float shadowStrength;

uniform vec3  ambientColor;
uniform float ambientIntensity;
uniform vec3  sunDirection;
uniform vec3  sunColor;

#define MAX_LIGHTS 8
uniform int   lightsCount;
uniform vec3  lightPositions[MAX_LIGHTS];
uniform vec3  lightColors[MAX_LIGHTS];
uniform float lightRadii[MAX_LIGHTS];

uniform vec3  fogColor;
uniform vec3  skyColor;   // stesso cielo di DrawSkyGradient
uniform float fogDensity;
uniform float fogStart;
uniform float fogEnd;
uniform float exposure;
uniform float time;
uniform int quality;      // 0 bassa 1 media 2 alta (F9)
uniform vec2 resolution;
uniform float gradeStrength;
uniform float volumetricStrength;
uniform float isArmor;    // 1.0 solo per armature metalliche (riflessi specchiati, zero rumore sporco)

out vec4 finalColor;

const float PI = 3.14159265;

// Rumore procedurale (value noise + fbm) generato in shader: niente
// texture da caricare. Serve per dettaglio materiali, normali,
// roughness e AO finta da cavita'.
float hash13(vec3 p){ p=fract(p*0.3183099+vec3(0.1,0.17,0.13)); p*=17.0; return fract(p.x*p.y*p.z*(p.x+p.y+p.z)); }
float vnoise(vec3 p){ vec3 i=floor(p), f=fract(p); f=f*f*(3.0-2.0*f);
    return mix(mix(mix(hash13(i),hash13(i+vec3(1,0,0)),f.x),mix(hash13(i+vec3(0,1,0)),hash13(i+vec3(1,1,0)),f.x),f.y),
               mix(mix(hash13(i+vec3(0,0,1)),hash13(i+vec3(1,0,1)),f.x),mix(hash13(i+vec3(0,1,1)),hash13(i+vec3(1,1,1)),f.x),f.y),f.z); }
float fbm(vec3 p){ float a=0.5,s=0.0; for(int i=0;i<4;i++){ s+=a*vnoise(p); p=p*2.03+11.7; a*=0.5; } return s; }

vec3 toLinear(vec3 c) { return pow(c, vec3(2.2)); }

vec3 aces(vec3 x)
{
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

vec3 shade(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float rough, float metal, float wrap)
{
    float ndl = dot(N, L);
    float diff = clamp((ndl + wrap) / (1.0 + wrap), 0.0, 1.0);
    vec3 H = normalize(L + V);
    float nh = max(dot(N, H), 0.0);
    float vh = max(dot(V, H), 0.0);
    float gloss = 1.0 - rough;
    float shin = mix(6.0, 220.0, gloss * gloss);
    vec3 F0 = mix(vec3(0.04), albedo, metal);
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - vh, 5.0);
    float spec = pow(nh, shin) * (shin + 8.0) / (8.0 * PI);
    vec3 kd = (1.0 - F) * (1.0 - metal);
    return (kd * albedo * diff + F * spec * max(ndl, 0.0)) * radiance;
}

float shadowFactor(vec3 N, vec3 L)
{
    if (shadowsOn == 0) return 1.0;
    vec4 lp = lightVP * vec4(fragPosition + N * 0.05, 1.0);
    vec3 p = lp.xyz / lp.w * 0.5 + 0.5;
    if (p.z > 1.0 || p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0) return 1.0;
    float bias = max(0.0030 * (1.0 - dot(N, L)), 0.0008);
    // Soft shadow PCF: raggio secondo qualita' (1=3x3, 2=5x5 morbida).
    int rad = quality >= 2 ? 2 : 1;
    float spread = quality >= 2 ? 1.6 : 1.0;
    float lit = 0.0; float cnt = 0.0;
    for (int x = -2; x <= 2; x++)
        for (int y = -2; y <= 2; y++) {
            if (abs(x) > rad || abs(y) > rad) continue;
            float d = texture(shadowMap, p.xy + vec2(x, y) * shadowTexel * spread).r;
            lit += (p.z - bias <= d) ? 1.0 : 0.0; cnt += 1.0;
        }
    return lit / cnt;
}

void main()
{
    vec4 texel = texture(texture0, fragTexCoord);
    if (texel.a < 0.1) discard;

    vec3 albedo = toLinear((texel * colDiffuse * fragColor).rgb);

    // Acqua: superficie piatta blu con alpha di vertice < 1 (il pelo
    // dei chunk). Riconosciuta PRIMA del dettaglio procedurale, che
    // sull'acqua creava l'effetto strano (macchie di rumore, normali
    // fbm, rim e SSS): per lei vale solo il ramo pulito piu' sotto,
    // riflesso del cielo + onde leggere.
    float waterAlpha = texel.a * colDiffuse.a * fragColor.a;
    float water = smoothstep(0.08, 0.25, albedo.b - albedo.r)
                * smoothstep(0.75, 0.95, normalize(fragNormal).y)
                * (1.0 - smoothstep(0.93, 0.99, waterAlpha));

    vec3 N = normalize(fragNormal);
    vec3 V = normalize(fragCamPos - fragPosition);
    if (!gl_FrontFacing) N = -N;

    float rough = 0.75, metal = 0.0;
    float ao = 1.0;
    if (isArmor > 0.5) {
        // Acciaio brunito/lucido a specchio come da reference: niente macchie fbm.
        rough = 0.24;
        metal = 0.86;
        ao = 0.88 + 0.12 * clamp(N.y, 0.0, 1.0);
    } else if (quality >= 1) {
        // Dettaglio procedurale triplanare-ish sulle coordinate mondo:
        // variazione albedo + normal map procedurale (gradiente fbm)
        // + roughness map + AO da cavita' del rumore.
        float n1 = fbm(fragPosition * 2.6);
        float n2 = fbm(fragPosition * 11.0 + 7.0);
        float detail = 1.0 - water; // niente rumore sull'acqua
        albedo *= mix(1.0, 0.88 + 0.24 * n1, detail);
        albedo *= mix(1.0, 0.94 + 0.12 * n2, detail);
        float e = 0.08;
        vec3 grad = vec3(fbm(fragPosition*3.4+vec3(e,0,0))-n1,
                         fbm(fragPosition*3.4+vec3(0,e,0))-n1,
                         fbm(fragPosition*3.4+vec3(0,0,e))-n1) / e;
        grad -= N * dot(grad, N);
        N = normalize(N - grad * (quality >= 2 ? 0.10 : 0.06) * detail);
        rough = clamp(0.55 + 0.45 * n2, 0.25, 1.0);
        ao = mix(1.0, clamp(0.72 + 0.38 * n1, 0.55, 1.0)
                     * (0.82 + 0.18 * clamp(N.y,0.0,1.0)), detail);
    }
    rough = mix(rough, 0.08, water); // pelo liscio a ogni qualita'

    vec3 skyAmb    = toLinear(ambientColor) * ambientIntensity * 1.25;
    vec3 groundAmb = skyAmb * vec3(0.55, 0.48, 0.40);
    vec3 ambient   = mix(groundAmb, skyAmb, N.y * 0.5 + 0.5) * albedo * ao;

    vec3 L = normalize(sunDirection);
    vec3 sun = toLinear(sunColor) * 2.6;
    float sh = mix(1.0, shadowFactor(N, L), shadowStrength);
    vec3 color = ambient + shade(N, V, L, sun, albedo, rough, metal, 0.18) * sh;

    float rim = pow(1.0 - max(dot(N, V), 0.0), 3.0);
    float sunUp = clamp(sunDirection.y * 2.0 + 0.3, 0.0, 1.0);
    color += rim * 0.22 * (1.0 - water) * (skyAmb * 1.6 + toLinear(sunColor) * 0.35 * sunUp) * mix(vec3(1.0), albedo, 0.5);

    // SSS fake: wrap gia' in shade + retroilluminazione calda quando
    // guardi verso il sole attraverso pelle/foglie (albedo calda).
    float back = pow(clamp(dot(V, -L) * 0.5 + 0.5, 0.0, 1.0), 3.0);
    float warmAlb = clamp(albedo.r - albedo.b, 0.0, 1.0);
    color += back * warmAlb * toLinear(sunColor) * albedo * 0.35 * sh * (1.0 - water);
    // Riflessione ambiente/planare finta: fresnel * gradiente cielo
    // riflesso + glint sole. Sulle superfici piatte lisce (acqua)
    // legge come riflesso planare del cielo, senza secondo render.
    vec3 R = reflect(-V, N);
    vec3 envCol = mix(groundAmb, skyAmb * 1.8, clamp(R.y*0.5+0.5,0.0,1.0));
    float fres = pow(1.0 - max(dot(N,V),0.0), 5.0);
    float reflAmt = mix(0.04, 0.85, fres) * (1.0 - rough) * (1.0 - rough);
    color += envCol * reflAmt * mix(vec3(1.0), albedo, 0.35) * (1.0 - water);
    color += toLinear(sunColor) * pow(max(dot(R,L),0.0), 180.0) * (1.0-rough) * 1.4 * sh * (1.0 - water);

    // --- Acqua: riflesso del cielo, niente altro. ---
    // Onde leggere: tre seni direzionali lenti che inclinano appena
    // la normale (niente rumore, niente macchie). Il raggio riflesso
    // campiona un gradiente di cielo zenit/orizzonte costruito dai
    // colori gia' in scena (skyColor, lo stesso del cielo vero),
    // cosi' segue alba/crepuscolo/notte e il sole che ritorna.
    // Fresnel: quasi trasparente guardando dall'alto, specchio a
    // radenza; il sole lascia una scia stretta + alone morbido.
    float outAlpha = texel.a;
    if (water > 0.001) {
        vec2 wp = fragPosition.xz;
        float wt = time * 0.55;
        vec2 slope = vec2(0.0);
        slope += vec2( 0.80,  0.60) * cos(dot(wp, vec2( 0.80,  0.60)) * 1.9 + wt * 1.15) * 0.030;
        slope += vec2(-0.45,  0.89) * cos(dot(wp, vec2(-0.45,  0.89)) * 3.1 - wt * 0.85) * 0.020;
        slope += vec2( 0.97, -0.24) * cos(dot(wp, vec2( 0.97, -0.24)) * 5.3 + wt * 1.60) * 0.011;
        vec3 Nw = normalize(vec3(-slope.x, 1.0, -slope.y));
        vec3 Rw = reflect(-V, Nw);
        // Stesso gradiente del cielo a schermo: zenit sky*0.55,
        // orizzonte sky*1.25 (DrawSkyGradient).
        vec3 horizon = toLinear(clamp(skyColor * 1.25, 0.0, 1.0));
        vec3 zenith  = toLinear(skyColor * 0.55);
        vec3 skyRefl = mix(horizon, zenith, pow(clamp(Rw.y, 0.0, 1.0), 0.55)) * 1.35;
        float ndv = max(dot(Nw, V), 0.0);
        float fresW = 0.03 + 0.97 * pow(1.0 - ndv, 3.0); // artistico: leggibile in isometrica
        float reflW = clamp(fresW, 0.10, 0.92);
        vec3 base = albedo * (skyAmb * 0.85 + sun * max(dot(Nw, L), 0.0) * 0.22 * sh);
        vec3 waterCol = mix(base, skyRefl, reflW);
        float sunDot = max(dot(Rw, L), 0.0);
        waterCol += toLinear(sunColor) * sh
                  * (pow(sunDot, 240.0) * 2.2 + pow(sunDot, 48.0) * 0.18);
        color = mix(color, waterCol, water);
        // Alpha di vertice finalmente rispettata (bassa a riva,
        // alta al largo), piu' opaca dove riflette.
        outAlpha = mix(outAlpha, clamp(waterAlpha + reflW * 0.35, 0.0, 1.0), water);
    }

    for (int i = 0; i < lightsCount && i < MAX_LIGHTS; i++) {
        vec3 lv = lightPositions[i] - fragPosition;
        float dist = length(lv);
        float r = lightRadii[i];
        if (dist < r) {
            // Attenuazione fisica: inverso del quadrato con finestra
            // morbida che chiude a zero sul raggio della luce.
            float x = dist / r;
            float window = clamp(1.0 - x * x * x * x, 0.0, 1.0);
            float att = window * window / (1.0 + pow(dist / (r * 0.38), 2.0));
            color += shade(N, V, lv / dist, toLinear(lightColors[i]) * 3.2 * att, albedo, rough, metal, 0.0);
        }
    }

    float ex = exposure > 0.0 ? exposure : 1.0;
    color = aces(color * ex);
    color = pow(color, vec3(1.0 / 2.2));

    // Nebbia di distanza tarata sui chunk caricati: morbida da
    // fogStart, piena a fogEnd, cosi' i buchi dei chunk mancanti
    // restano coperti. fogDensity resta come interruttore.
    if (fogDensity > 0.0 && fogEnd > fogStart) {
        float dist = length(fragPosition - fragCamPos);
        float f = smoothstep(fogStart, fogEnd, dist);
        vec3 fogCol = fogColor;
        if (volumetricStrength > 0.0) {
            // Volumetrica finta: inscattering verso il sole + bande di
            // rumore animate (shafts nella nebbia del crepuscolo).
            vec3 viewDir = normalize(fragPosition - fragCamPos);
            float sunAmt = pow(clamp(dot(viewDir, L)*0.5+0.5,0.0,1.0), 6.0);
            float bands = fbm(fragPosition*0.16 + vec3(time*0.03,0.0,time*0.017));
            fogCol += toLinear(sunColor) * sunAmt * (0.35+0.65*bands) * volumetricStrength;
            f = clamp(f * (0.85 + 0.3*bands), 0.0, 1.0);
        }
        color = mix(color, fogCol, clamp(f, 0.0, 1.0));
    }
    // Color grade crepuscolo: vibrance, ombre calde, vignette.
    if (gradeStrength > 0.0) {
        float lum = dot(color, vec3(0.299,0.587,0.114));
        color = mix(vec3(lum), color, 1.0 + 0.22*gradeStrength);
        color += vec3(0.035,0.012,-0.02) * (1.0-lum) * gradeStrength;
        color = mix(color, color*vec3(1.06,0.99,0.92), gradeStrength*0.6);
        if (resolution.x > 0.0) {
            vec2 uv = gl_FragCoord.xy / resolution;
            float vig = smoothstep(0.95, 0.35, length(uv-0.5)*1.35);
            color *= mix(1.0, vig, 0.38*gradeStrength);
        }
    }

    finalColor = vec4(color, outAlpha);
}