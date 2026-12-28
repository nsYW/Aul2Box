#pragma once

#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <cstdio>
#include <cwchar>
#include <initializer_list>
#include <string_view>

namespace aul2::test {

// A primary Basic Render Driver can satisfy a HARDWARE request without the SOFTWARE flag.
constexpr bool is_software(D3D_DRIVER_TYPE driver, UINT flags, UINT vendor, UINT device,
                           std::wstring_view description) noexcept {
    return driver == D3D_DRIVER_TYPE_WARP || (flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0 ||
           (vendor == 0x1414 && device == 0x008c) || description == L"Microsoft Basic Render Driver";
}

static_assert(is_software(D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, L"Microsoft Basic Render Driver"));
static_assert(is_software(D3D_DRIVER_TYPE_HARDWARE, 0, 0x1414, 0x008c, L""));
static_assert(is_software(D3D_DRIVER_TYPE_HARDWARE, DXGI_ADAPTER_FLAG_SOFTWARE, 0, 0, L""));
static_assert(is_software(D3D_DRIVER_TYPE_WARP, 0, 0, 0, L""));
static_assert(!is_software(D3D_DRIVER_TYPE_HARDWARE, 0, 0x1414, 0x1234, L"GPU"));

struct D3D11TestDevice {
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    bool debug_layer = false;
    bool software = false;

    bool create(bool force_warp, bool request_debug=true) {
        constexpr D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
        for (auto driver : { D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP }) {
            if (force_warp && driver != D3D_DRIVER_TYPE_WARP) continue;
            for (bool debug : { true, false }) {
                if (debug && !request_debug) continue;
                D3D_FEATURE_LEVEL fl{};
                const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | (debug ? D3D11_CREATE_DEVICE_DEBUG : 0);
                if (FAILED(D3D11CreateDevice(nullptr, driver, nullptr, flags, levels, 2, D3D11_SDK_VERSION,
                                             device.ReleaseAndGetAddressOf(), &fl, context.ReleaseAndGetAddressOf())))
                    continue;

                Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
                Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
                Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter1;
                DXGI_ADAPTER_DESC1 desc{};
                if (FAILED(device.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) ||
                    FAILED(adapter.As(&adapter1)) || FAILED(adapter1->GetDesc1(&desc))) {
                    std::puts("  [FAIL] Cannot identify the D3D11 test adapter");
                    return false;
                }
                debug_layer = debug;
                software = is_software(driver, desc.Flags, desc.VendorId, desc.DeviceId, desc.Description);
                std::wprintf(L"  [INFO] Adapter=%ls | Requested=%ls | Renderer=%ls | FL=0x%X | DebugLayer=%ls\n",
                             desc.Description, driver == D3D_DRIVER_TYPE_WARP ? L"WARP" : L"HARDWARE",
                             software ? L"SOFTWARE" : L"HARDWARE", static_cast<unsigned>(fl), debug ? L"ON" : L"OFF");
                return true;
            }
        }
        return false;
    }
};

} // namespace aul2::test
