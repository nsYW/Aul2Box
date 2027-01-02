#include "vmd_loader.hpp"

namespace mesh3d {

using namespace DirectX;

namespace {

template <typename T>
bool vmd_read(const std::vector<uint8_t>& buf, size_t& off, T& out) noexcept {
    if (off > buf.size() || buf.size() - off < sizeof(T)) return false;
    std::memcpy(&out, buf.data() + off, sizeof(T));
    off += sizeof(T);
    return true;
}

} // namespace

float eval_vmd_bezier(float x, float x1, float y1, float x2, float y2) noexcept {
    x  = clamp_f(x,  0.0f, 1.0f);
    x1 = clamp_f(x1, 0.0f, 1.0f);
    y1 = clamp_f(y1, 0.0f, 1.0f);
    x2 = clamp_f(x2, 0.0f, 1.0f);
    y2 = clamp_f(y2, 0.0f, 1.0f);
    if (x <= 0.0f) return 0.0f;
    if (x >= 1.0f) return 1.0f;
    // Fast linear check
    if (std::abs(x1 - y1) < 1e-4f && std::abs(x2 - y2) < 1e-4f) return x;

    float lo = 0.0f;
    float hi = 1.0f;
    float u  = x;
    for (int i = 0; i < 8; ++i) {
        const float inv = 1.0f - u;
        const float bx  = 3.0f * inv * inv * u * x1 + 3.0f * inv * u * u * x2 + u * u * u;
        const float err = bx - x;
        if (std::abs(err) < 1e-5f) break;
        if (err < 0.0f) lo = u; else hi = u;
        const float dbx = 3.0f * inv * inv * x1 + 6.0f * inv * u * (x2 - x1) + 3.0f * u * u * (1.0f - x2);
        if (dbx > 1e-5f) {
            const float un = u - err / dbx;
            u = (un > lo && un < hi) ? un : (0.5f * (lo + hi));
        } else {
            u = 0.5f * (lo + hi);
        }
    }
    const float inv = 1.0f - u;
    return clamp_f(3.0f * inv * inv * u * y1 + 3.0f * inv * u * u * y2 + u * u * u, 0.0f, 1.0f);
}

bool load_vmd_motion(const std::wstring& path, VmdMotionData& out) {
    out = VmdMotionData{};
    std::vector<uint8_t> bytes;
    if (!read_file_bytes_w(path, bytes) || bytes.size() < 54) return false;

    size_t off = 0;
    char sig[30]{};
    std::memcpy(sig, bytes.data(), 30);
    off = 30;

    size_t name_len = 0;
    if (std::memcmp(sig, "Vocaloid Motion Data 0002", 25) == 0) {
        name_len = 20;
    } else if (std::memcmp(sig, "Vocaloid Motion Data file", 25) == 0) {
        name_len = 10;
    } else {
        return false;
    }
    if (off + name_len > bytes.size()) return false;
    out.model_name = cp932_to_wide(reinterpret_cast<const char*>(bytes.data() + off), name_len);
    off += name_len;

    // 1. Bone Keyframes (111 bytes each)
    uint32_t bone_key_count = 0;
    if (!vmd_read(bytes, off, bone_key_count)) return false;
    if (static_cast<uint64_t>(bone_key_count) * 111ULL > bytes.size() - off) return false;

    for (uint32_t i = 0; i < bone_key_count; ++i) {
        char bname[15]{};
        uint32_t frame = 0;
        float pos[3]{};
        float rot[4]{};
        uint8_t interp[64]{};
        if (off + 111u > bytes.size()) return false;
        std::memcpy(bname, bytes.data() + off, 15); off += 15;
        vmd_read(bytes, off, frame);
        vmd_read(bytes, off, pos);
        vmd_read(bytes, off, rot);
        std::memcpy(interp, bytes.data() + off, 64); off += 64;

        std::wstring wname = cp932_to_wide(bname, 15);
        if (wname.empty()) continue;

        VmdBoneKey key{};
        key.frame  = frame;
        // MMD Left-Handed -> Mesh3D Right-Handed (Z negated)
        key.pos[0] =  std::isfinite(pos[0]) ? pos[0] : 0.0f;
        key.pos[1] =  std::isfinite(pos[1]) ? pos[1] : 0.0f;
        key.pos[2] = -(std::isfinite(pos[2]) ? pos[2] : 0.0f);

        float qx = std::isfinite(rot[0]) ? -rot[0] : 0.0f;
        float qy = std::isfinite(rot[1]) ? -rot[1] : 0.0f;
        float qz = std::isfinite(rot[2]) ?  rot[2] : 0.0f;
        float qw = std::isfinite(rot[3]) ?  rot[3] : 1.0f;
        float ql = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
        if (ql > 1e-6f) {
            key.rot[0] = qx / ql; key.rot[1] = qy / ql; key.rot[2] = qz / ql; key.rot[3] = qw / ql;
        }

        // Standard VMD 64-byte interpolation table:
        // interp[0..3] = X/Y/Z/R x1, interp[4..7] = X/Y/Z/R y1, interp[8..11] = X/Y/Z/R x2, interp[12..15] = X/Y/Z/R y2
        for (int ch = 0; ch < 4; ++ch) {
            key.bez[ch][0] = clamp_f(static_cast<float>(interp[0 + ch]) / 127.0f, 0.0f, 1.0f);
            key.bez[ch][1] = clamp_f(static_cast<float>(interp[4 + ch]) / 127.0f, 0.0f, 1.0f);
            key.bez[ch][2] = clamp_f(static_cast<float>(interp[8 + ch]) / 127.0f, 0.0f, 1.0f);
            key.bez[ch][3] = clamp_f(static_cast<float>(interp[12 + ch]) / 127.0f, 0.0f, 1.0f);
        }

        out.bone_tracks[wname].push_back(key);
        if (frame > out.max_frame) out.max_frame = frame;
    }

    for (auto& kv : out.bone_tracks) {
        std::stable_sort(kv.second.begin(), kv.second.end(), [](const VmdBoneKey& a, const VmdBoneKey& b) {
            return a.frame < b.frame;
        });
    }

    // 2. Morph (Skin/Face) Keyframes (23 bytes each, optional if file ends early)
    uint32_t morph_key_count = 0;
    if (off + 4u <= bytes.size() && vmd_read(bytes, off, morph_key_count)) {
        if (static_cast<uint64_t>(morph_key_count) * 23ULL <= bytes.size() - off) {
            for (uint32_t i = 0; i < morph_key_count; ++i) {
                char mname[15]{};
                uint32_t frame = 0;
                float weight = 0.0f;
                std::memcpy(mname, bytes.data() + off, 15); off += 15;
                vmd_read(bytes, off, frame);
                vmd_read(bytes, off, weight);

                std::wstring wname = cp932_to_wide(mname, 15);
                if (wname.empty()) continue;

                VmdMorphKey mk{};
                mk.frame  = frame;
                mk.weight = clamp_f(weight, 0.0f, 2.0f);
                out.morph_tracks[wname].push_back(mk);
                if (frame > out.max_frame) out.max_frame = frame;
            }
            for (auto& kv : out.morph_tracks) {
                std::stable_sort(kv.second.begin(), kv.second.end(), [](const VmdMorphKey& a, const VmdMorphKey& b) {
                    return a.frame < b.frame;
                });
            }
        }
    }

    out.valid = !out.bone_tracks.empty() || !out.morph_tracks.empty();
    return out.valid;
}

void apply_vmd_bone_pose(const VmdMotionData& vmd, float time_sec, std::vector<SkeletonNode>& pose) {
    if (!vmd.valid || vmd.bone_tracks.empty() || pose.empty()) return;

    float frame_f = (std::isfinite(time_sec) && time_sec > 0.0f) ? (time_sec * 30.0f) : 0.0f;
    if (vmd.max_frame > 0u) {
        const float max_f = static_cast<float>(vmd.max_frame);
        frame_f = std::fmod(frame_f, max_f + 1.0f);
        if (frame_f < 0.0f) frame_f += max_f + 1.0f;
    }

    for (auto& node : pose) {
        auto it = vmd.bone_tracks.find(node.name_jp);
        if (it == vmd.bone_tracks.end() && !node.name_utf8.empty()) {
            it = vmd.bone_tracks.find(utf8_to_wide(node.name_utf8));
        }
        if (it == vmd.bone_tracks.end() || it->second.empty()) continue;

        const auto& keys = it->second;
        float pos[3]{};
        float rot[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

        if (keys.size() == 1 || frame_f <= static_cast<float>(keys.front().frame)) {
            std::memcpy(pos, keys.front().pos, sizeof(pos));
            std::memcpy(rot, keys.front().rot, sizeof(rot));
        } else if (frame_f >= static_cast<float>(keys.back().frame)) {
            std::memcpy(pos, keys.back().pos, sizeof(pos));
            std::memcpy(rot, keys.back().rot, sizeof(rot));
        } else {
            auto ub = std::upper_bound(keys.begin(), keys.end(), frame_f, [](float f, const VmdBoneKey& k) {
                return f < static_cast<float>(k.frame);
            });
            size_t i1 = static_cast<size_t>(ub - keys.begin());
            if (i1 == 0) i1 = 1;
            if (i1 >= keys.size()) i1 = keys.size() - 1u;
            const VmdBoneKey& k0 = keys[i1 - 1u];
            const VmdBoneKey& k1 = keys[i1];
            const float df = (std::max)(static_cast<float>(k1.frame - k0.frame), 1e-4f);
            const float s  = clamp_f((frame_f - static_cast<float>(k0.frame)) / df, 0.0f, 1.0f);

            const float sx = eval_vmd_bezier(s, k1.bez[0][0], k1.bez[0][1], k1.bez[0][2], k1.bez[0][3]);
            const float sy = eval_vmd_bezier(s, k1.bez[1][0], k1.bez[1][1], k1.bez[1][2], k1.bez[1][3]);
            const float sz = eval_vmd_bezier(s, k1.bez[2][0], k1.bez[2][1], k1.bez[2][2], k1.bez[2][3]);
            const float sr = eval_vmd_bezier(s, k1.bez[3][0], k1.bez[3][1], k1.bez[3][2], k1.bez[3][3]);

            pos[0] = k0.pos[0] + (k1.pos[0] - k0.pos[0]) * sx;
            pos[1] = k0.pos[1] + (k1.pos[1] - k0.pos[1]) * sy;
            pos[2] = k0.pos[2] + (k1.pos[2] - k0.pos[2]) * sz;

            XMVECTOR q0 = XMQuaternionNormalize(XMVectorSet(k0.rot[0], k0.rot[1], k0.rot[2], k0.rot[3]));
            XMVECTOR q1 = XMQuaternionNormalize(XMVectorSet(k1.rot[0], k1.rot[1], k1.rot[2], k1.rot[3]));
            XMVECTOR qr = XMQuaternionSlerp(q0, q1, sr);
            XMStoreFloat4(reinterpret_cast<XMFLOAT4*>(rot), qr);
        }

        // VMD bone position is additive relative to bone's bind-pose offset
        node.has_matrix      = false;
        node.translation[0] += pos[0];
        node.translation[1] += pos[1];
        node.translation[2] += pos[2];
        node.rotation[0]     = rot[0];
        node.rotation[1]     = rot[1];
        node.rotation[2]     = rot[2];
        node.rotation[3]     = rot[3];
    }
}

void evaluate_vmd_morph_weights(
    const VmdMotionData& vmd,
    float time_sec,
    const std::vector<MorphTarget>& targets,
    std::vector<float>& out_weights)
{
    if (!vmd.valid || vmd.morph_tracks.empty() || targets.empty()) return;
    if (out_weights.size() < targets.size()) out_weights.resize(targets.size(), 0.0f);

    float frame_f = (std::isfinite(time_sec) && time_sec > 0.0f) ? (time_sec * 30.0f) : 0.0f;
    if (vmd.max_frame > 0u) {
        const float max_f = static_cast<float>(vmd.max_frame);
        frame_f = std::fmod(frame_f, max_f + 1.0f);
        if (frame_f < 0.0f) frame_f += max_f + 1.0f;
    }

    for (size_t i = 0; i < targets.size(); ++i) {
        auto it = vmd.morph_tracks.find(targets[i].name);
        if (it == vmd.morph_tracks.end() || it->second.empty()) continue;
        const auto& keys = it->second;
        float w = 0.0f;
        if (keys.size() == 1 || frame_f <= static_cast<float>(keys.front().frame)) {
            w = keys.front().weight;
        } else if (frame_f >= static_cast<float>(keys.back().frame)) {
            w = keys.back().weight;
        } else {
            auto ub = std::upper_bound(keys.begin(), keys.end(), frame_f, [](float f, const VmdMorphKey& k) {
                return f < static_cast<float>(k.frame);
            });
            size_t i1 = static_cast<size_t>(ub - keys.begin());
            if (i1 == 0) i1 = 1;
            if (i1 >= keys.size()) i1 = keys.size() - 1u;
            const VmdMorphKey& k0 = keys[i1 - 1u];
            const VmdMorphKey& k1 = keys[i1];
            const float df = (std::max)(static_cast<float>(k1.frame - k0.frame), 1e-4f);
            const float s  = clamp_f((frame_f - static_cast<float>(k0.frame)) / df, 0.0f, 1.0f);
            w = k0.weight + (k1.weight - k0.weight) * s;
        }
        out_weights[i] = clamp_f(w, 0.0f, 2.0f);
    }
}

} // namespace mesh3d
