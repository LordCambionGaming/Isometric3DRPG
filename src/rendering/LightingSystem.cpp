#include "rendering/LightingSystem.h"
#include <cmath>
#include <algorithm>
#include <rlgl.h>

#include <raymath.h>
#include <cstdio>
namespace {

struct Atmos { Vector3 sky; Vector3 amb; float ambI; };
struct Key   { float t; Atmos a; };

float SmoothStep(float a, float b, float x) {
    float t = (x - a) / (b - a);
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return t * t * (3.0f - 2.0f * t);
}
Vector3 LerpV(Vector3 a, Vector3 b, float f) {
    return { a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f, a.z + (b.z - a.z) * f };
}

// Cielo e ambiente nel tempo (t: 0 = mezzanotte, 0.25 = alba, 0.5 = mezzogiorno, 0.75 = tramonto).
// La notte � blu scuro ma non nera: ambiente 0.45 con tinta fredda.
// sunReturn: quanto sole e' tornato (0 = solo crepuscolo, 1 = giorno
// vero). Di giorno cielo e ambiente vengono tirati verso i colori del
// tramonto finche' le torri non cadono: il ciclo gira, ma il sole non
// sale mai davvero. Di notte non cambia niente.
Atmos EvalAtmos(float t, float sunReturn) {
    const Atmos night{ {0.07f, 0.10f, 0.24f}, {0.30f, 0.38f, 0.65f}, 0.45f };
    const Atmos dawn { {0.80f, 0.47f, 0.32f}, {0.85f, 0.65f, 0.60f}, 0.45f };
    const Atmos day  { {0.24f, 0.47f, 0.78f}, {0.60f, 0.60f, 0.60f}, 0.40f };
    const Atmos dusk { {0.86f, 0.40f, 0.24f}, {0.80f, 0.55f, 0.50f}, 0.45f };
    const Key keys[] = {
        {0.00f, night}, {0.20f, night}, {0.27f, dawn}, {0.36f, day},
        {0.64f, day},   {0.73f, dusk},  {0.82f, night}, {1.00f, night}
    };
    const int n = (int)(sizeof(keys) / sizeof(keys[0]));
    Atmos result = keys[n - 1].a;
    for (int i = 0; i < n - 1; ++i) {
        if (t <= keys[i + 1].t) {
            const float f = SmoothStep(keys[i].t, keys[i + 1].t, t);
            result = { LerpV(keys[i].a.sky, keys[i + 1].a.sky, f),
                       LerpV(keys[i].a.amb, keys[i + 1].a.amb, f),
                       keys[i].a.ambI + (keys[i + 1].a.ambI - keys[i].a.ambI) * f };
            break;
        }
    }
    // Quanto siamo nel pieno del giorno: li' il tetto del crepuscolo
    // si vede di piu'. All'alba e al tramonto la luce e' gia' quella.
    const float daylight = SmoothStep(0.27f, 0.40f, t) *
                           (1.0f - SmoothStep(0.60f, 0.73f, t));
    const float cap = (1.0f - sunReturn) * daylight;
    if (cap > 0.001f) {
        result.sky = LerpV(result.sky, dusk.sky, cap * 0.88f);
        result.amb = LerpV(result.amb, dusk.amb, cap * 0.75f);
        result.ambI += cap * 0.05f; // crepuscolo luminoso, non buio
    }
    return result;
}


struct SunInfo { Vector3 dir; Vector3 color; float shadowStrength; };

SunInfo EvalSun(float t, float sunReturn) {
    const float A = (t - 0.25f) * 2.0f * PI;
    const float s = sinf(A), c = cosf(A);
    SunInfo r;
    if (s >= 0.0f) {
        // Sole fermo all'orizzonte: finche' le torri stanno in piedi
        // l'altezza del sole e' schiacciata verso il crepuscolo, la
        // luce resta calda e le ombre lunghe. Ogni torre caduta lo
        // lascia salire un po' di piu'.
        const float lift = 0.16f + 0.84f * sunReturn;
        const float high = s * lift;
        r.dir = Vector3Normalize({ c, fmaxf(high, 0.14f), 0.3f * fabsf(c) });
        const float k    = SmoothStep(0.0f, 0.25f, s) * (0.62f + 0.38f * sunReturn);
        const float warm = 1.0f - SmoothStep(0.0f, 0.5f, high);
        r.color = { 1.0f * k, (0.92f - 0.32f * warm) * k, (0.82f - 0.52f * warm) * k };
        r.shadowStrength = (0.4f + 0.6f * SmoothStep(0.0f, 0.25f, high)) *
                           (0.55f + 0.45f * sunReturn);
    } else {
        // Luna: alta nel cielo (ombre corte), debole, ombre morbide
        const float m = -s;
        r.dir = Vector3Normalize({ -c * 0.6f, 0.55f + 0.45f * m, 0.25f });
        const float k = SmoothStep(0.0f, 0.3f, m) * 0.18f;
        r.color = { 0.45f * k, 0.55f * k, 0.90f * k };
        r.shadowStrength = 0.0f;
    }
    return r;
}

} // namespace

namespace core {

LightingSystem::LightingSystem() : m_timeOfDay(0.3f), m_shaderLoaded(false) {}

LightingSystem::~LightingSystem() {
    Unload();
}

void LightingSystem::Initialize() {
    Shader sh = LoadShader("assets/shaders/lighting.vs", "assets/shaders/lighting.fs");
    if (sh.id == 0 || sh.locs == nullptr) {
        TraceLog(LOG_ERROR, "[LIGHT] lighting.vs/.fs non si compilano: uso lo shader di default di raylib");
        m_lightingShader = Shader{ rlGetShaderIdDefault(), rlGetShaderLocsDefault() };
        m_shaderLoaded = false;
        return;
    }
    m_lightingShader = sh;
    m_shaderLoaded = true;

    m_lightingShader.locs[SHADER_LOC_MATRIX_MVP]    = GetShaderLocation(m_lightingShader, "mvp");
    m_lightingShader.locs[SHADER_LOC_MATRIX_MODEL]  = GetShaderLocation(m_lightingShader, "matModel");
    m_lightingShader.locs[SHADER_LOC_MATRIX_NORMAL] = GetShaderLocation(m_lightingShader, "matNormal");
    m_locViewPos = GetShaderLocation(m_lightingShader, "viewPos");
    
    
        
        m_locAmbientColor = GetShaderLocation(m_lightingShader, "ambientColor");
        m_locAmbientIntensity = GetShaderLocation(m_lightingShader, "ambientIntensity");
        m_locLightsCount = GetShaderLocation(m_lightingShader, "lightsCount");
        m_locLightPositions = GetShaderLocation(m_lightingShader, "lightPositions");
        m_locLightColors = GetShaderLocation(m_lightingShader, "lightColors");
        m_locLightRadii = GetShaderLocation(m_lightingShader, "lightRadii");
        m_locSunDirection = GetShaderLocation(m_lightingShader, "sunDirection");
        m_locSunColor = GetShaderLocation(m_lightingShader, "sunColor");
        int units[4] = { 0, 1, 2, 3 };
        const char* names[4] = { "texture0", "texture1", "texture2", "texture3" };
        for (int i = 0; i < 4; ++i) {
         int loc = GetShaderLocation(m_lightingShader, names[i]);
            if (loc >= 0) SetShaderValue(m_lightingShader, loc, &units[i], SHADER_UNIFORM_INT);
        }
        m_locFogColor   = GetShaderLocation(m_lightingShader, "fogColor");
        m_locFogDensity = GetShaderLocation(m_lightingShader, "fogDensity");
        m_locFogStart   = GetShaderLocation(m_lightingShader, "fogStart");
        m_locFogEnd     = GetShaderLocation(m_lightingShader, "fogEnd");
        m_locExposure   = GetShaderLocation(m_lightingShader, "exposure");
        m_locTime = GetShaderLocation(m_lightingShader, "time");
        m_locQuality = GetShaderLocation(m_lightingShader, "quality");
        m_locResolution = GetShaderLocation(m_lightingShader, "resolution");
        m_locGrade = GetShaderLocation(m_lightingShader, "gradeStrength");
        m_locVolumetric = GetShaderLocation(m_lightingShader, "volumetricStrength");
        if (!m_settingsLoaded) { // graphics.cfg: quality particles volumetric grade
            m_settingsLoaded = true;
            if (FILE* f = fopen("graphics.cfg", "r")) {
                int q = m_quality, part = 1; float vol = m_volumetric, gr = m_grade;
                if (fscanf(f, "%d %d %f %f", &q, &part, &vol, &gr) >= 1) {
                    m_quality = q < 0 ? 0 : (q > 2 ? 2 : q);
                    m_particles = part != 0; m_volumetric = vol; m_grade = gr;
                }
                fclose(f);
            }
        }
    
}

void LightingSystem::Unload() {
    if (m_shaderLoaded) {
        UnloadShader(m_lightingShader);
        m_shaderLoaded = false;
    }
}

void LightingSystem::UpdateTimeOfDay(float deltaTime) {
    // 1 day = 10 minutes real time (600 seconds) -> 0.00166 per second
    m_timeOfDay += deltaTime / 600.0f;
    if (m_timeOfDay >= 1.0f) m_timeOfDay -= 1.0f;
}

Color LightingSystem::GetSkyColor() const {
    const Atmos a = EvalAtmos(m_timeOfDay, m_sunReturn);
    return Color{ (unsigned char)(a.sky.x * 255.0f), (unsigned char)(a.sky.y * 255.0f),
                  (unsigned char)(a.sky.z * 255.0f), 255 };
}

void LightingSystem::ClearLights() {
    m_lights.clear();
}

void LightingSystem::AddPointLight(Vector3 pos, Color color, float radius) {
    m_lights.push_back({pos, color, radius});   // niente limite qui
}


void LightingSystem::BeginLightingMode(Vector3 cameraPos) {
    if (!m_shaderLoaded) return;

    const Atmos a = EvalAtmos(m_timeOfDay, m_sunReturn);
    const SunInfo sun = EvalSun(m_timeOfDay, m_sunReturn);
    Vector3 sunDir = sun.dir;
    Vector3 sunColor = sun.color;
    float shadowStrength = sun.shadowStrength;

    SetShaderValue(m_lightingShader, m_locAmbientColor, &a.amb, SHADER_UNIFORM_VEC3);
    SetShaderValue(m_lightingShader, m_locAmbientIntensity, &a.ambI, SHADER_UNIFORM_FLOAT);
    SetShaderValue(m_lightingShader, m_locSunDirection, &sunDir, SHADER_UNIFORM_VEC3);
    SetShaderValue(m_lightingShader, m_locSunColor, &sunColor, SHADER_UNIFORM_VEC3);
    SetShaderValue(m_lightingShader, m_locShadowStrength, &shadowStrength, SHADER_UNIFORM_FLOAT);

    // Max 8 luci nello shader: tieni le pi� vicine
    std::sort(m_lights.begin(), m_lights.end(), [&](const PointLight& l, const PointLight& r) {
        auto d2 = [&](const PointLight& p) {
            const float dx = p.position.x - cameraPos.x, dy = p.position.y - cameraPos.y, dz = p.position.z - cameraPos.z;
            return dx * dx + dy * dy + dz * dz;
        };
        return d2(l) < d2(r);
    });
    if (m_lights.size() > 8) m_lights.resize(8);

    int lightsCount = static_cast<int>(m_lights.size());
    SetShaderValue(m_lightingShader, m_locLightsCount, &lightsCount, SHADER_UNIFORM_INT);
    if (lightsCount > 0) {
        float positions[8 * 3], colors[8 * 3], radii[8];
        for (int i = 0; i < lightsCount; ++i) {
            positions[i*3+0] = m_lights[i].position.x; positions[i*3+1] = m_lights[i].position.y; positions[i*3+2] = m_lights[i].position.z;
            colors[i*3+0] = m_lights[i].color.r / 255.0f; colors[i*3+1] = m_lights[i].color.g / 255.0f; colors[i*3+2] = m_lights[i].color.b / 255.0f;
            radii[i] = m_lights[i].radius;
        }
        SetShaderValueV(m_lightingShader, m_locLightPositions, positions, SHADER_UNIFORM_VEC3, lightsCount);
        SetShaderValueV(m_lightingShader, m_locLightColors, colors, SHADER_UNIFORM_VEC3, lightsCount);
        SetShaderValueV(m_lightingShader, m_locLightRadii, radii, SHADER_UNIFORM_FLOAT, lightsCount);
    }

    // Nebbia di distanza: copre i chunk non ancora caricati (raggio
    // di rendering 3 chunk = 48 metri dal player). Parte morbida a
    // 24 metri e a 52 e' piena, cosi' il bordo del mondo caricato
    // non si vede mai, anche con la camera libera. Colore caldo e
    // grigio da crepuscolo, mescolato al cielo del momento.
    float fogDensity = 1.0f;
    float fogStart = 24.0f;
    float fogEnd = 52.0f;
    float exposure   = 1.05f;
    const Vector3 warmGrey{ 0.62f, 0.52f, 0.46f };
    Vector3 fogColor = LerpV(a.sky, warmGrey, 0.45f);
    SetShaderValue(m_lightingShader, m_locFogColor,   &fogColor,   SHADER_UNIFORM_VEC3);
    if (m_locFogStart >= 0) SetShaderValue(m_lightingShader, m_locFogStart, &fogStart, SHADER_UNIFORM_FLOAT);
    if (m_locFogEnd >= 0) SetShaderValue(m_lightingShader, m_locFogEnd, &fogEnd, SHADER_UNIFORM_FLOAT);
    SetShaderValue(m_lightingShader, m_locFogDensity, &fogDensity, SHADER_UNIFORM_FLOAT);
    SetShaderValue(m_lightingShader, m_locExposure,   &exposure,   SHADER_UNIFORM_FLOAT);
    if (m_locViewPos >= 0) SetShaderValue(m_lightingShader, m_locViewPos, &cameraPos, SHADER_UNIFORM_VEC3);

    int on = m_shadowsThisFrame ? 1 : 0;
    SetShaderValue(m_lightingShader, m_locShadowsOn, &on, SHADER_UNIFORM_INT);
    if (on) SetShaderValueMatrix(m_lightingShader, m_locLightVP, m_lightVP);
    if (on) { rlActiveTextureSlot(10); rlEnableTexture(m_shadowRT.depth.id); rlActiveTextureSlot(0); }
    m_shadowsThisFrame = false;

    if (IsKeyPressed(KEY_F9)) m_quality = (m_quality + 1) % 3;
    if (IsKeyPressed(KEY_F10)) m_particles = !m_particles;
    float tNow = (float)GetTime();
    Vector2 res{ (float)GetScreenWidth(), (float)GetScreenHeight() };
    float vol = m_quality == 0 ? 0.0f : m_volumetric;
    if (m_locTime >= 0) SetShaderValue(m_lightingShader, m_locTime, &tNow, SHADER_UNIFORM_FLOAT);
    if (m_locQuality >= 0) SetShaderValue(m_lightingShader, m_locQuality, &m_quality, SHADER_UNIFORM_INT);
    if (m_locResolution >= 0) SetShaderValue(m_lightingShader, m_locResolution, &res, SHADER_UNIFORM_VEC2);
    if (m_locGrade >= 0) SetShaderValue(m_lightingShader, m_locGrade, &m_grade, SHADER_UNIFORM_FLOAT);
    if (m_locVolumetric >= 0) SetShaderValue(m_lightingShader, m_locVolumetric, &vol, SHADER_UNIFORM_FLOAT);
    BeginShaderMode(m_lightingShader);
}

void LightingSystem::AddTorch(Vector3 pos, float radius, float strength) {
    const float t = (float)GetTime();
    const float seed = pos.x * 12.9898f + pos.z * 78.233f;   // ogni torcia sfarfalla in modo diverso
    const float flicker = 1.0f + 0.07f * sinf(t * 9.0f + seed) + 0.04f * sinf(t * 23.0f + seed * 1.7f);
    Color c = { (unsigned char)(255 * strength), (unsigned char)(165 * strength), (unsigned char)(70 * strength), 255 };
    AddPointLight(pos, c, radius * flicker);
}

void LightingSystem::EndLightingMode() {
    if (!m_shaderLoaded) return;
    EndShaderMode();
}

void LightingSystem::InitShadows(int size) {
    if (!m_shaderLoaded) return;
    m_shadowSize = size;
    m_shadowRT.id = rlLoadFramebuffer();   // raylib 5.5: rlLoadFramebuffer() senza argomenti
    if (m_shadowRT.id == 0) return;
    rlEnableFramebuffer(m_shadowRT.id);
    m_shadowRT.depth.id = rlLoadTextureDepth(size, size, false);
    m_shadowRT.depth.width = size; m_shadowRT.depth.height = size;
    rlFramebufferAttach(m_shadowRT.id, m_shadowRT.depth.id, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    m_shadowsReady = rlFramebufferComplete(m_shadowRT.id);
    rlDisableFramebuffer();
    m_shadowRT.texture.width = size; m_shadowRT.texture.height = size;

    m_locLightVP     = GetShaderLocation(m_lightingShader, "lightVP");
    m_locShadowMap   = GetShaderLocation(m_lightingShader, "shadowMap");
    m_locShadowsOn   = GetShaderLocation(m_lightingShader, "shadowsOn");
    m_locShadowTexel = GetShaderLocation(m_lightingShader, "shadowTexel");
    m_locShadowStrength = GetShaderLocation(m_lightingShader, "shadowStrength");
    int slot = 10;
    SetShaderValue(m_lightingShader, m_locShadowMap, &slot, SHADER_UNIFORM_INT);
    float texel = 1.0f / size;
    SetShaderValue(m_lightingShader, m_locShadowTexel, &texel, SHADER_UNIFORM_FLOAT);
}

void LightingSystem::BeginShadowPass(Vector3 focus) {
    if (!m_shadowsReady) return;
       const Vector3 d = EvalSun(m_timeOfDay, m_sunReturn).dir;

    Camera3D lc{};
    lc.target = focus;
    lc.position = Vector3Add(focus, Vector3Scale(d, 90.0f));
    lc.up = { 0.0f, 1.0f, 0.0f };
    lc.fovy = 70.0f;                               // in ortografica = larghezza dell'area coperta (blocchi)
    lc.projection = CAMERA_ORTHOGRAPHIC;

    int off = 0;
    SetShaderValue(m_lightingShader, m_locShadowsOn, &off, SHADER_UNIFORM_INT);
    rlSetClipPlanes(1.0, 250.0);
    BeginTextureMode(m_shadowRT);
    ClearBackground(WHITE);
    BeginMode3D(lc);
    m_lightVP = MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection());
}

void LightingSystem::EndShadowPass() {
    if (!m_shadowsReady) return;
    EndMode3D();
    rlSetClipPlanes(RL_CULL_DISTANCE_NEAR, RL_CULL_DISTANCE_FAR);   // ripristina per la camera normale
    EndTextureMode();
    m_shadowsThisFrame = true;
}

// Cielo procedurale tipo HDRI: gradiente zenit-orizzonte dai colori
// atmosfera, alone+disco sole proiettati, stelle di notte. 2D prima
// del 3D: il terreno copre la parte bassa.
void LightingSystem::DrawSkyGradient(Camera3D camera) {
    const Atmos a = EvalAtmos(m_timeOfDay, m_sunReturn);
    const SunInfo sun = EvalSun(m_timeOfDay, m_sunReturn);
    auto col = [](Vector3 v, float mul) {
        auto cl = [](float x){ return (unsigned char)(fminf(fmaxf(x,0.0f),1.0f)*255.0f); };
        return Color{ cl(v.x*mul), cl(v.y*mul), cl(v.z*mul), 255 };
    };
    const int W = GetScreenWidth(), H = GetScreenHeight();
    DrawRectangleGradientV(0, 0, W, H, col(a.sky, 0.55f), col(a.sky, 1.25f));
    // Alone caldo all'orizzonte verso il sole.
    Vector3 farPoint = Vector3Add(camera.position, Vector3Scale(sun.dir, 400.0f));
    Vector2 sp = GetWorldToScreen(farPoint, camera);
    if (sp.x > -300 && sp.x < W + 300 && sp.y > -300 && sp.y < H + 300) {
        Color glow = col(sun.color, 1.0f);
        for (int i = 6; i >= 1; --i)
            DrawCircle((int)sp.x, (int)sp.y, 34.0f * i,
                       Color{ glow.r, glow.g, glow.b, (unsigned char)(10 + (6 - i) * 9) });
        DrawCircle((int)sp.x, (int)sp.y, 26.0f, Color{ 255, 240, 210, 235 });
    }
    // Stelle: punti deterministici, visibili di notte.
    float night = 1.0f - SmoothStep(0.18f, 0.30f, m_timeOfDay) + SmoothStep(0.72f, 0.84f, m_timeOfDay);
    if (night > 0.05f && m_quality >= 1) {
        for (int i = 0; i < 220; ++i) {
            unsigned int hsh = (unsigned int)i * 2654435761u;
            int x = (int)(hsh % (unsigned int)W);
            int y = (int)((hsh >> 11) % (unsigned int)(H * 2 / 3));
            float tw = 0.6f + 0.4f * sinf((float)GetTime() * 2.0f + i);
            DrawPixel(x, y, Color{ 255, 255, 255, (unsigned char)(170 * night * tw) });
        }
    }
}

// Particelle ambiente: polvere dorata di giorno/crepuscolo, lucciole
// di notte. Quad billboard in un unico batch rlgl, posizioni da hash
// deterministico intorno al player, deriva lenta col tempo.
void LightingSystem::DrawParticles(Camera3D camera, Vector3 focus) {
    if (!m_particles || m_quality == 0) return;
    const int count = m_quality >= 2 ? 320 : 160;
    const float t = (float)GetTime();
    Vector3 fwd = Vector3Normalize(Vector3Subtract(camera.target, camera.position));
    Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, camera.up));
    Vector3 up = Vector3CrossProduct(right, fwd);
    float night = 1.0f - SmoothStep(0.18f, 0.30f, m_timeOfDay) + SmoothStep(0.72f, 0.84f, m_timeOfDay);
    rlDisableDepthMask();
    rlBegin(RL_QUADS);
    for (int i = 0; i < count; ++i) {
        unsigned int hsh = (unsigned int)i * 2246822519u;
        auto rnd = [&](int shift){ return ((hsh >> shift) & 1023) / 1023.0f; };
        float ang = rnd(0) * 6.2831f + t * 0.02f;
        float rad = 2.0f + rnd(10) * 26.0f;
        Vector3 p{ focus.x + cosf(ang) * rad + sinf(t * 0.5f + i) * 0.6f,
                   focus.y + 0.3f + rnd(20) * 4.5f + sinf(t * 0.8f + i * 1.7f) * 0.35f,
                   focus.z + sinf(ang) * rad + cosf(t * 0.4f + i) * 0.6f };
        float pulse = night > 0.4f ? (0.35f + 0.65f * powf(0.5f + 0.5f * sinf(t * 2.2f + i * 2.3f), 3.0f)) : 0.55f;
        unsigned char alpha = (unsigned char)(150 * pulse);
        if (night > 0.4f) rlColor4ub(190, 255, 150, alpha);       // lucciole
        else rlColor4ub(255, 214, 160, (unsigned char)(alpha * 0.7f)); // polvere dorata
        float s = night > 0.4f ? 0.045f : 0.03f;
        Vector3 a = Vector3Subtract(Vector3Subtract(p, Vector3Scale(right, s)), Vector3Scale(up, s));
        Vector3 b = Vector3Subtract(Vector3Add(p, Vector3Scale(right, s)), Vector3Scale(up, s));
        Vector3 cc = Vector3Add(Vector3Add(p, Vector3Scale(right, s)), Vector3Scale(up, s));
        Vector3 d = Vector3Subtract(Vector3Add(p, Vector3Scale(right, s)), Vector3Scale(up, s));
        // ordine quad: a-b-c-d attorno al centro
        Vector3 q1 = a, q2 = b, q3 = cc;
        Vector3 q4 = Vector3Add(Vector3Subtract(p, Vector3Scale(right, s)), Vector3Scale(up, s));
        (void)d;
        rlVertex3f(q1.x, q1.y, q1.z); rlVertex3f(q2.x, q2.y, q2.z);
        rlVertex3f(q3.x, q3.y, q3.z); rlVertex3f(q4.x, q4.y, q4.z);
    }
    rlEnd();
    rlEnableDepthMask();
}

} // namespace core
