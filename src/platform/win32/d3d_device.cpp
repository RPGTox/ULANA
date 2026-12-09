#include "platform/win32/d3d_device.hpp"

namespace ulana::win32 {

D3dDevice::~D3dDevice() {
  if (context_) context_->Release();
  if (device_) device_->Release();
}

bool D3dDevice::create() {
  const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
  HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 3,
                                 D3D11_SDK_VERSION, &device_, nullptr, &context_);
  if (FAILED(hr)) {
    // Software fallback (remote desktop, broken drivers): slower but the client still runs.
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 3,
                           D3D11_SDK_VERSION, &device_, nullptr, &context_);
  }
  return SUCCEEDED(hr);
}

}  // namespace ulana::win32
