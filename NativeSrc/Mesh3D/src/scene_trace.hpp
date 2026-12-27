#pragma once
#include "scene_batch.hpp"

namespace mesh3d {
struct SceneTrace {
    using View=Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>;
    View nodes,triangles;
    std::array<View,8> maps{};
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> opaque,collect;
    uint32_t node_count=0;
    uint64_t bytes=0;
    std::vector<unsigned char> signature;
    std::vector<std::weak_ptr<const CpuModelData>> sources;
    bool prepare(ID3D11Device*,const SceneBatch&);
    void bind(ID3D11DeviceContext*,const SceneOptions&) const;
};
void skin_vertex(const Vertex3D&,const DualQuatPalette&,DirectX::XMVECTOR&,DirectX::XMVECTOR&);
} // namespace mesh3d
