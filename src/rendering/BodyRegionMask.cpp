#include "rendering/BodyRegionMask.h"
#include <rlgl.h>
#include <algorithm>
#include <cmath>

namespace {

// Griglia voxel leggera in spazio modello (bind pose) che registra i punti
// occupati dai modelli di armatura/vestiti attualmente indossati.
struct ArmorVoxelGrid {
    static constexpr float kCell = 0.02f;       // 2 cm per voxel
    static constexpr float kMinX = -0.95f;
    static constexpr float kMaxX =  0.95f;
    static constexpr float kMinY = -0.05f;
    static constexpr float kMaxY =  2.05f;
    static constexpr float kMinZ = -0.55f;
    static constexpr float kMaxZ =  0.55f;

    int nx = 0;
    int ny = 0;
    int nz = 0;
    std::vector<std::uint8_t> occ;

    void Init() {
        nx = static_cast<int>(std::ceil((kMaxX - kMinX) / kCell)) + 1;
        ny = static_cast<int>(std::ceil((kMaxY - kMinY) / kCell)) + 1;
        nz = static_cast<int>(std::ceil((kMaxZ - kMinZ) / kCell)) + 1;
        occ.assign(static_cast<std::size_t>(nx * ny * nz), 0);
    }

    inline int ToIdx(int ix, int iy, int iz) const {
        return (iy * nz + iz) * nx + ix;
    }

    inline bool WorldToGrid(const Vector3& p, int& ix, int& iy, int& iz) const {
        ix = static_cast<int>(std::floor((p.x - kMinX) / kCell));
        iy = static_cast<int>(std::floor((p.y - kMinY) / kCell));
        iz = static_cast<int>(std::floor((p.z - kMinZ) / kCell));
        return ix >= 0 && ix < nx && iy >= 0 && iy < ny && iz >= 0 && iz < nz;
    }

    // Marca un punto dell'armatura espandendolo di un piccolo raggio solo
    // orizzontale (XZ) per coprire lo spessore del tessuto senza mangiare
    // la pelle scoperta subito sopra o sotto il bordo (es. pantaloncini/stivali).
    void MarkArmorPoint(const Vector3& p) {
        int cx = 0, cy = 0, cz = 0;
        if (!WorldToGrid(p, cx, cy, cz)) return;
        const int rXZ = 1; // ~2 cm di spessore laterale per non mangiare gomiti/polsi scoperti
        for (int dx = -rXZ; dx <= rXZ; ++dx) {
            const int ix = cx + dx;
            if (ix < 0 || ix >= nx) continue;
            for (int dz = -rXZ; dz <= rXZ; ++dz) {
                const int iz = cz + dz;
                if (iz < 0 || iz >= nz) continue;
                occ[static_cast<std::size_t>(ToIdx(ix, cy, iz))] = 1;
            }
        }
    }

    void MarkArmorMesh(const Mesh& mesh) {
        if (!mesh.vertices || mesh.vertexCount <= 0) return;
        if (mesh.indices && mesh.triangleCount > 0) {
            for (int t = 0; t < mesh.triangleCount; ++t) {
                const int i0 = mesh.indices[t * 3 + 0];
                const int i1 = mesh.indices[t * 3 + 1];
                const int i2 = mesh.indices[t * 3 + 2];
                if (i0 >= mesh.vertexCount || i1 >= mesh.vertexCount || i2 >= mesh.vertexCount) continue;
                const Vector3 a = { mesh.vertices[i0 * 3], mesh.vertices[i0 * 3 + 1], mesh.vertices[i0 * 3 + 2] };
                const Vector3 b = { mesh.vertices[i1 * 3], mesh.vertices[i1 * 3 + 1], mesh.vertices[i1 * 3 + 2] };
                const Vector3 c = { mesh.vertices[i2 * 3], mesh.vertices[i2 * 3 + 1], mesh.vertices[i2 * 3 + 2] };
                MarkArmorPoint(a);
                MarkArmorPoint(b);
                MarkArmorPoint(c);
                // Campiona anche i punti medi e il centroide per mesh low-poly larghe.
                MarkArmorPoint({ (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f });
                MarkArmorPoint({ (b.x + c.x) * 0.5f, (b.y + c.y) * 0.5f, (b.z + c.z) * 0.5f });
                MarkArmorPoint({ (c.x + a.x) * 0.5f, (c.y + a.y) * 0.5f, (c.z + a.z) * 0.5f });
                MarkArmorPoint({ (a.x + b.x + c.x) / 3.0f, (a.y + b.y + c.y) / 3.0f, (a.z + b.z + c.z) / 3.0f });
            }
        } else {
            for (int v = 0; v < mesh.vertexCount; ++v) {
                MarkArmorPoint({ mesh.vertices[v * 3], mesh.vertices[v * 3 + 1], mesh.vertices[v * 3 + 2] });
            }
        }
    }

    inline bool IsCovered(const Vector3& p) const {
        int ix = 0, iy = 0, iz = 0;
        if (!WorldToGrid(p, ix, iy, iz)) return false;
        return occ[static_cast<std::size_t>(ToIdx(ix, iy, iz))] != 0;
    }
};

} // namespace

void BodyRegionFilter::Reset() {
    m_meshes.clear();
    m_lastEquip.clear();
    m_hasActiveFilter = false;
    m_isCurrentlyFiltered = false;
}

void BodyRegionFilter::Build(const Model& model) {
    Reset();
    if (!model.meshes || model.meshCount <= 0) return;

    for (int m = 0; m < model.meshCount; ++m) {
        const Mesh& mesh = model.meshes[m];
        if (!mesh.indices || mesh.triangleCount <= 0 || !mesh.vertices || mesh.vertexCount <= 0) {
            continue;
        }
        if (!mesh.vboId || mesh.vboId[6] == 0) {
            continue;
        }

        MeshCache cache;
        cache.meshIndex = m;
        cache.originalTriangleCount = mesh.triangleCount;
        const std::size_t indexCount = static_cast<std::size_t>(mesh.triangleCount) * 3;
        cache.originalIndices.assign(mesh.indices, mesh.indices + indexCount);
        cache.v0.resize(static_cast<std::size_t>(mesh.triangleCount));
        cache.v1.resize(static_cast<std::size_t>(mesh.triangleCount));
        cache.v2.resize(static_cast<std::size_t>(mesh.triangleCount));
        cache.centroid.resize(static_cast<std::size_t>(mesh.triangleCount));

        for (int t = 0; t < mesh.triangleCount; ++t) {
            const int i0 = mesh.indices[t * 3 + 0];
            const int i1 = mesh.indices[t * 3 + 1];
            const int i2 = mesh.indices[t * 3 + 2];
            const Vector3 a = { mesh.vertices[i0 * 3], mesh.vertices[i0 * 3 + 1], mesh.vertices[i0 * 3 + 2] };
            const Vector3 b = { mesh.vertices[i1 * 3], mesh.vertices[i1 * 3 + 1], mesh.vertices[i1 * 3 + 2] };
            const Vector3 c = { mesh.vertices[i2 * 3], mesh.vertices[i2 * 3 + 1], mesh.vertices[i2 * 3 + 2] };
            cache.v0[static_cast<std::size_t>(t)] = a;
            cache.v1[static_cast<std::size_t>(t)] = b;
            cache.v2[static_cast<std::size_t>(t)] = c;
            cache.centroid[static_cast<std::size_t>(t)] = {
                (a.x + b.x + c.x) / 3.0f,
                (a.y + b.y + c.y) / 3.0f,
                (a.z + b.z + c.z) / 3.0f
            };
        }
        cache.filteredIndices = cache.originalIndices;
        cache.filteredTriangleCount = cache.originalTriangleCount;
        m_meshes.push_back(std::move(cache));
    }
}

void BodyRegionFilter::RecomputeCoverage(const Model* const* equipModels, std::size_t equipCount) {
    m_lastEquip.assign(equipModels, equipModels + equipCount);
    bool anyEquip = false;
    for (std::size_t i = 0; i < equipCount; ++i) {
        const Model* eq = equipModels[i];
        if (eq && eq->meshes && eq->meshCount > 0) {
            anyEquip = true;
            break;
        }
    }

    m_hasActiveFilter = anyEquip;
    if (!anyEquip) {
        for (MeshCache& cache : m_meshes) {
            cache.filteredIndices = cache.originalIndices;
            cache.filteredTriangleCount = cache.originalTriangleCount;
        }
        return;
    }

    ArmorVoxelGrid grid;
    grid.Init();
    for (std::size_t i = 0; i < equipCount; ++i) {
        const Model* eq = equipModels[i];
        if (!eq || !eq->meshes) continue;
        for (int m = 0; m < eq->meshCount; ++m) {
            grid.MarkArmorMesh(eq->meshes[m]);
        }
    }

    for (MeshCache& cache : m_meshes) {
        cache.filteredIndices.clear();
        cache.filteredIndices.reserve(cache.originalIndices.size());
        int kept = 0;
        for (int t = 0; t < cache.originalTriangleCount; ++t) {
            const std::size_t idx = static_cast<std::size_t>(t);
            // Nasconde il triangolo del corpo SOLO se tutti e 3 i vertici e il
            // centroide rientrano in una zona effettivamente coperta dall'armatura.
            const bool covered = grid.IsCovered(cache.v0[idx])
                              && grid.IsCovered(cache.v1[idx])
                              && grid.IsCovered(cache.v2[idx])
                              && grid.IsCovered(cache.centroid[idx]);
            if (covered) {
                continue;
            }
            cache.filteredIndices.push_back(cache.originalIndices[idx * 3 + 0]);
            cache.filteredIndices.push_back(cache.originalIndices[idx * 3 + 1]);
            cache.filteredIndices.push_back(cache.originalIndices[idx * 3 + 2]);
            ++kept;
        }
        cache.filteredTriangleCount = kept;
    }
}

void BodyRegionFilter::UploadFiltered(Model& model) {
    for (const MeshCache& cache : m_meshes) {
        if (cache.meshIndex < 0 || cache.meshIndex >= model.meshCount) continue;
        Mesh& mesh = model.meshes[cache.meshIndex];
        if (!mesh.vboId || mesh.vboId[6] == 0) continue;

        if (!cache.filteredIndices.empty()) {
            rlUpdateVertexBufferElements(
                mesh.vboId[6],
                cache.filteredIndices.data(),
                static_cast<int>(cache.filteredIndices.size() * sizeof(unsigned short)),
                0);
        }
        mesh.triangleCount = cache.filteredTriangleCount;
    }
    m_isCurrentlyFiltered = true;
}

void BodyRegionFilter::ApplyForEquipment(Model& model, const Model* const* equipModels, std::size_t equipCount) {
    if (m_meshes.empty()) return;

    bool changed = (m_lastEquip.size() != equipCount);
    if (!changed) {
        for (std::size_t i = 0; i < equipCount; ++i) {
            if (m_lastEquip[i] != equipModels[i]) {
                changed = true;
                break;
            }
        }
    }
    if (changed) {
        RecomputeCoverage(equipModels, equipCount);
    }

    if (!m_hasActiveFilter) {
        if (m_isCurrentlyFiltered) {
            Restore(model);
        }
        return;
    }

    UploadFiltered(model);
}

void BodyRegionFilter::Restore(Model& model) {
    if (m_meshes.empty() || !m_isCurrentlyFiltered) return;

    for (const MeshCache& cache : m_meshes) {
        if (cache.meshIndex < 0 || cache.meshIndex >= model.meshCount) continue;
        Mesh& mesh = model.meshes[cache.meshIndex];
        if (!mesh.vboId || mesh.vboId[6] == 0) continue;

        rlUpdateVertexBufferElements(
            mesh.vboId[6],
            cache.originalIndices.data(),
            static_cast<int>(cache.originalIndices.size() * sizeof(unsigned short)),
            0);
        mesh.triangleCount = cache.originalTriangleCount;
    }
    m_isCurrentlyFiltered = false;
}
