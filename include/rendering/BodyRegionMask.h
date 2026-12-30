#pragma once
#include <raylib.h>
#include <cstdint>
#include <vector>

// Analizzatore di copertura geometrica corpo-armatura.
// Invece di nascondere intere ossa alla cieca, confronta i vertici dei modelli
// di armatura realmente equipaggiati con i triangoli del corpo nella bind pose:
// nasconde SOLO i triangoli del corpo effettivamente coperti dal pezzo 3D.
class BodyRegionFilter {
public:
    void Build(const Model& model);
    // Aggiorna la maschera solo se cambia la lista di modelli equipaggiati.
    void ApplyForEquipment(Model& model, const Model* const* equipModels, std::size_t equipCount);
    // Ripristina sempre tutti i triangoli originali (protegge il modello condiviso).
    void Restore(Model& model);
    void Reset();

    bool IsBuilt() const { return !m_meshes.empty(); }

private:
    struct MeshCache {
        int meshIndex = -1;
        int originalTriangleCount = 0;
        std::vector<unsigned short> originalIndices;
        std::vector<Vector3> v0, v1, v2, centroid;
        std::vector<unsigned short> filteredIndices;
        int filteredTriangleCount = 0;
    };

    void RecomputeCoverage(const Model* const* equipModels, std::size_t equipCount);
    void UploadFiltered(Model& model);

    std::vector<MeshCache> m_meshes;
    std::vector<const Model*> m_lastEquip;
    bool m_hasActiveFilter = false;
    bool m_isCurrentlyFiltered = false;
};
