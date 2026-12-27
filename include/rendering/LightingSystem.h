#pragma once
#include <raylib.h>
#include <vector>

namespace core {

// Luce dinamica registrata per questo frame da una fonte vera del
// mondo (torcia, lanterna, forgia, player di notte). Ogni frame le
// fonti si registrano, BeginLightingMode sceglie le 8 piu' vicine
// alla camera e le manda allo shader con flicker per-luce.
struct DynamicLight {
    Vector3 position;
    Color color;
    float radius = 7.0f;     // metri di portata
    float intensity = 1.0f;  // moltiplicatore sul colore
    float flicker = 0.0f;    // 0 = fissa, 1 = torcia viva
    bool flame = false;      // disegna anche la fiamma emissiva
};

class LightingSystem {
public:
    LightingSystem();
    ~LightingSystem();

    void Initialize();
    void Unload();

    void UpdateTimeOfDay(float deltaTime);
    // Storia di Dusk: il sole non sorge piu' del tutto. sunReturn va
    // da 0 (nessuna torre conquistata, solo crepuscolo) a 1 (tutte le
    // torri cadute, giorno vero). Lo imposta Game contando le torri.
    void SetSunReturn(float value) {
        m_sunReturn = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
    }
    float GetSunReturn() const { return m_sunReturn; }
    float GetTimeOfDay() const { return m_timeOfDay; }
    void SetTimeOfDay(float time) { m_timeOfDay = time; }
    Color GetSkyColor() const;

    // Registro luci del frame: Game lo svuota, le fonti vere si
    // registrano, poi BeginLightingMode sceglie le piu' vicine.
    void ClearLights();
    void RegisterLight(const DynamicLight& light);
    void RegisterTorch(Vector3 pos, float radius = 8.0f, float intensity = 1.0f);
    void RegisterLantern(Vector3 pos, float radius = 9.0f, float intensity = 0.9f);
    // Buio di scena: 0 mondo aperto, ~0.75 dungeon (contano le torce).
    void SetSceneDarkness(float value) {
        m_sceneDarkness = value < 0.0f ? 0.0f : (value > 0.9f ? 0.9f : value);
    }
    // Quanto e' buio fuori (0 giorno pieno, 1 notte): per la
    // lanterna del player e le lanterne dei villaggi.
    float Darkness() const;

    void BeginLightingMode(Vector3 cameraPos);
    void EndLightingMode();
    // Fiamme emissive animate delle luci con flame=true, disegnate
    // dopo EndLightingMode (niente particelle: billboard a strati).
    void DrawFlames(Camera3D camera);

    Shader GetShader() const { return m_lightingShader; }

    // Grafica: qualita' 0 bassa 1 media 2 alta, F9 cicla in gioco.
    // graphics.cfg (quality volumetric grade) se presente.
    int GetQuality() const { return m_quality; }
    void DrawSkyGradient(Camera3D camera);   // cielo HDRI procedurale 2D

    // Post-processing vero: scena 3D in RenderTexture, poi bloom,
    // motion blur, FXAA (qualita' 2), grade/vignette a schermo.
    // Qualita' 0 = spento, disegno diretto. UI sempre dopo, nitida.
    // BeginPost va dopo la shadow pass e prima del cielo/3D;
    // EndPost subito dopo EndMode3D. Resize finestra gestito.
    bool BeginPost(Color clearColor, Vector3 cameraTarget);
    void EndPost();
    bool PostActive() const { return m_postActive; }

    void InitShadows(int size = 2048);
void BeginShadowPass(Vector3 focus);
void EndShadowPass();
private:

    RenderTexture2D m_shadowRT{};
    RenderTexture2D m_sceneRT{};
    Shader m_postShader{};
    bool m_postLoaded = false, m_postActive = false;
    Vector3 m_prevCamTarget{}; bool m_hasPrevCam = false;
    int m_locPostRes = -1, m_locPostVel = -1, m_locPostBlur = -1;
    int m_locPostBloom = -1, m_locPostFxaa = -1;
Matrix m_lightVP{};
bool m_shadowsReady = false, m_shadowsThisFrame = false;
int m_shadowSize = 2048;
int m_locLightVP = -1, m_locShadowMap = -1, m_locShadowsOn = -1, m_locShadowTexel = -1;
    float m_timeOfDay; // 0.0 to 1.0 (0.0 = midnight, 0.5 = noon)
    float m_sunReturn = 0.0f; // 0 = crepuscolo eterno, 1 = sole tornato
    Shader m_lightingShader;
    bool m_shaderLoaded;

    std::vector<DynamicLight> m_lights;
    float m_sceneDarkness = 0.0f;

    // Uniform locations
    int m_locAmbientColor;
    int m_locAmbientIntensity;
    int m_locLightsCount;
    int m_locLightPositions;
    int m_locLightColors;
    int m_locLightRadii;
    int m_locSunDirection;
    int m_locSunColor;
    int m_locFogColor = -1;
    int m_locSkyColor = -1;
    int m_locFogDensity = -1;
    int m_locFogStart = -1;
    int m_locFogEnd = -1;
    int m_locExposure = -1;
    int m_locViewPos = -1;
    int m_locShadowStrength = -1;
    int m_locTime = -1, m_locQuality = -1, m_locResolution = -1;
    int m_locGrade = -1, m_locVolumetric = -1;
    int m_quality = 1;
    float m_volumetric = 0.7f;
    float m_grade = 0.8f;
    bool m_settingsLoaded = false;

};

} // namespace core
