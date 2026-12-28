#pragma once
#include "scene_types.hpp"

namespace mesh3d {
struct SceneLight {
    float pos_or_dir_type[4]{};
    float color_range[4]{};
    float spot_dir_inner[4]{};
    float spot_outer_flags[4]{};
};
struct SceneOptions {
    float environment=0.5f, reflection=0, bounce=0, distance=12;
    unsigned samples=1;
    bool shadows=true;
};
struct SceneMaterial {
    int layer=0,part=0;
    float albedo[3]{},emission[3]{},metal=0,rough=.25f,coat=0,transmission=0,ior=1.5f;
    std::wstring paths[3];
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> textures[3];
};
struct SceneModel {
    RenderRequest request;
    int64_t object=0;
    std::shared_ptr<const CpuModelData> mesh, floor;
    std::vector<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>> maps;
    DirectX::XMFLOAT4X4 world{}, floor_world{};
    std::shared_ptr<DualQuatPalette> palette;
    std::vector<Vertex3D> deformed;
};
struct SceneBatch {
    std::vector<SceneModel> models;
    std::vector<SceneLight> lights;
    std::vector<std::shared_ptr<SceneMaterial>> materials;
    SceneOptions options;
    int layer=-1;
    bool complete=true;
    uint32_t mesh_cutoff=0;
};
} // namespace mesh3d
